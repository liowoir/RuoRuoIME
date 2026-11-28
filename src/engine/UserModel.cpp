#include "UserModel.h"

#include "UserFiles.h"

#include <algorithm>

namespace rr {

namespace {

const size_t kCompactLines = 20000;
const size_t kMaxPerKey = 8;
const size_t kMaxContextsPerKey = 16;
const size_t kMaxHistory = 300;
const size_t kMaxLongPhrases = 2000;
const size_t kMaxRecentSymbols = 24;

}  // namespace

// ------------------------------------------------------------------ 載入

void UserModel::Init(const std::wstring& dir) {
    dir_ = dir;
    CreateDirectoryW(dir_.c_str(), nullptr);
    learnedPath_ = dir_ + L"\\learned.txt";
    customPath_ = dir_ + L"\\user_phrases.txt";
    historyPath_ = dir_ + L"\\history.txt";
    longPath_ = dir_ + L"\\longphrases.txt";
    templatePath_ = dir_ + L"\\templates.txt";
    symbolPath_ = dir_ + L"\\symbols.txt";
    recentPath_ = dir_ + L"\\recent_symbols.txt";
    lmPath_ = dir_ + L"\\personal_lm.txt";
    if (GetFileAttributesW(customPath_.c_str()) == INVALID_FILE_ATTRIBUTES)
        WriteAll(customPath_,
                 L"# 若若輸入法自訂詞：每行「詞 注音 注音 …」，一聲不用標，存檔後立即生效\n"
                 L"# 例如：\n# 若若 ㄖㄨㄛˋ ㄖㄨㄛˋ\n",
                 true);
    if (GetFileAttributesW(templatePath_.c_str()) == INVALID_FILE_ATTRIBUTES)
        WriteAll(templatePath_,
                 L"# 若若輸入法文字範本：每行「代碼<Tab>標題<Tab>內容」，內容裡的 \\n 代表換行\n"
                 L"# 打字時按 ` 開啟，輸入代碼篩選，數字鍵選擇\n"
                 L"hi\t問候\t您好，\n",
                 true);
    Load();
}

bool UserModel::ReloadIfChanged() {
    if (dir_.empty()) return false;
    if (SameTime(LastWrite(learnedPath_), learnedTime_) && SameTime(LastWrite(customPath_), customTime_) &&
        SameTime(LastWrite(templatePath_), templateTime_) && SameTime(LastWrite(symbolPath_), symbolTime_) &&
        SameTime(LastWrite(historyPath_), historyTime_) && SameTime(LastWrite(longPath_), longTime_) &&
        SameTime(LastWrite(lmPath_), lmTime_))
        return false;
    Load();
    return true;
}

void UserModel::Load() {
    map_.clear();
    ctx_.clear();
    seq_ = 0;
    learnedTime_ = LastWrite(learnedPath_);
    customTime_ = LastWrite(customPath_);

    for (const auto& raw : Lines(ReadUtf8(customPath_))) {
        std::wstring text, key;
        if (ParseCustomLine(raw, text, key)) Apply(key, text, false, true);
    }

    learnedLines_ = 0;
    for (const auto& line : Lines(ReadUtf8(learnedPath_))) {
        if (line.empty()) continue;
        ++learnedLines_;
        auto f = Split(line, L'\t');
        if (f.size() == 2) {
            Apply(f[0], f[1], false, false);
        } else if (f.size() == 5 && f[0] == L"@") {
            ApplyContext(f[1], f[2], f[3], f[4]);
        } else if (f.size() == 3 && f[0] == L"-") {
            Apply(f[1], f[2], true, false);
        } else if (f.size() == 3 && f[0] == L"-@") {
            auto it = ctx_.find(f[1]);
            if (it != ctx_.end()) {
                auto& v = it->second;
                v.erase(std::remove_if(v.begin(), v.end(), [&](const Context& c) { return c.text == f[2]; }), v.end());
            }
        }
    }
    if (learnedLines_ > kCompactLines) Compact();
    LoadExtras();
}

void UserModel::LoadExtras() {
    // 打過的句子：檔案越後面越新
    historyTime_ = LastWrite(historyPath_);
    longTime_ = LastWrite(longPath_);
    lmTime_ = LastWrite(lmPath_);
    history_.clear();
    historyLines_ = 0;
    for (const auto& line : Lines(ReadUtf8(historyPath_))) {
        auto f = Split(line, L'\t');
        if (f.size() != 2 || f[1].empty()) continue;
        ++historyLines_;
        history_.push_back({f[0], f[1]});
    }
    std::reverse(history_.begin(), history_.end());
    if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);

    longPhrases_.clear();
    std::unordered_map<std::wstring, size_t> idx;
    for (const auto& line : Lines(ReadUtf8(longPath_))) {
        auto f = Split(line, L'\t');
        if (f.empty() || f[0].empty()) continue;
        int freq = f.size() > 1 ? std::max(1, _wtoi(f[1].c_str())) : 1;
        auto it = idx.find(f[0]);
        if (it == idx.end()) {
            idx[f[0]] = longPhrases_.size();
            longPhrases_.push_back({f[0], freq});
        } else {
            longPhrases_[it->second].freq = std::max(longPhrases_[it->second].freq, freq);
        }
    }

    templateTime_ = LastWrite(templatePath_);
    templates_ = ParseTemplates(ReadUtf8(templatePath_));

    symbolTime_ = LastWrite(symbolPath_);
    symbols_ = ParseSymbols(ReadUtf8(symbolPath_));
    if (symbols_.empty()) symbols_ = DefaultSymbols();

    counts_.clear();
    countTotal_ = 0;
    countLines_ = 0;
    for (const auto& line : Lines(ReadUtf8(lmPath_))) {
        if (line.empty() || line[0] == L'#') continue;
        auto f = Split(line, L'\t');
        if (f.size() != 3 || f[0].empty() || f[1].empty()) continue;
        long long c = _wtoi64(f[2].c_str());
        if (c <= 0) continue;
        ++countLines_;
        auto& v = counts_[f[0]];
        auto it = std::find_if(v.begin(), v.end(), [&](const WordCount& w) { return w.text == f[1]; });
        if (it == v.end()) v.push_back({f[1], c});
        else it->count += c;
        countTotal_ += c;
    }

    recentSymbols_.clear();
    for (const auto& s : Split(Trim(ReadUtf8(recentPath_)), L'\t'))
        if (!s.empty()) recentSymbols_.push_back(s);
}

// ------------------------------------------------------------------ 學習

void UserModel::Apply(const std::wstring& key, const std::wstring& phrase, bool forget, bool custom) {
    if (key.empty() || phrase.empty()) return;
    auto& v = map_[key];
    auto it = std::find_if(v.begin(), v.end(), [&](const Entry& e) { return e.text == phrase; });
    bool wasCustom = it != v.end() && it->custom;
    if (it != v.end()) v.erase(it);
    if (forget) {
        if (v.empty()) map_.erase(key);
        return;
    }
    v.insert(v.begin(), Entry{phrase, ++seq_, custom || wasCustom});
    if (v.size() > kMaxPerKey) v.resize(kMaxPerKey);
}

void UserModel::ApplyContext(const std::wstring& key, const std::wstring& prev, const std::wstring& next,
                             const std::wstring& text) {
    if (key.empty() || text.empty() || (prev.empty() && next.empty())) return;
    auto& v = ctx_[key];
    // 同樣的上下文只留最新的選擇
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Context& c) { return c.prev == prev && c.next == next; }),
            v.end());
    v.insert(v.begin(), Context{prev, next, text, ++seq_});
    if (v.size() > kMaxContextsPerKey) v.resize(kMaxContextsPerKey);
}

bool UserModel::Append(const std::wstring& line) {
    if (dir_.empty()) return false;
    bool ok = AppendLine(learnedPath_, line);
    learnedTime_ = LastWrite(learnedPath_);
    ++learnedLines_;
    return ok;
}

// 寫入前先確認檔案沒被別人動過（例如設定程式清除學習紀錄）；動過就先重新載入，
// 不然會用記憶體裡的舊資料把檔案寫回去，清除等於白做
void UserModel::Learn(const std::wstring& key, const std::wstring& phrase) {
    ReloadIfChanged();
    Apply(key, phrase, false, false);
    Append(key + L"\t" + phrase);
}

void UserModel::Forget(const std::wstring& key, const std::wstring& phrase) {
    ReloadIfChanged();
    Apply(key, phrase, true, false);
    Append(L"-\t" + key + L"\t" + phrase);
}

void UserModel::LearnContext(const std::wstring& key, const std::wstring& prev, const std::wstring& next,
                             const std::wstring& text) {
    if (prev.empty() && next.empty()) return;
    ReloadIfChanged();
    ApplyContext(key, prev, next, text);
    Append(L"@\t" + key + L"\t" + prev + L"\t" + next + L"\t" + text);
}

const std::vector<UserModel::Entry>* UserModel::Get(const std::wstring& key) const {
    auto it = map_.find(key);
    return it == map_.end() ? nullptr : &it->second;
}

const std::vector<UserModel::Context>* UserModel::GetContexts(const std::wstring& key) const {
    auto it = ctx_.find(key);
    return it == ctx_.end() ? nullptr : &it->second;
}

bool UserModel::IsCustom(const std::wstring& key, const std::wstring& text) const {
    if (const auto* v = Get(key))
        for (auto& e : *v)
            if (e.text == text && e.custom) return true;
    return false;
}

bool UserModel::HasAny(const std::wstring& key, const std::wstring& text) const {
    if (const auto* v = Get(key))
        for (auto& e : *v)
            if (e.text == text) return true;
    if (const auto* c = GetContexts(key))
        for (auto& e : *c)
            if (e.text == text) return true;
    return false;
}

bool UserModel::AddCustom(const std::wstring& key, const std::wstring& text) {
    if (key.empty() || text.empty() || dir_.empty()) return false;
    ReloadIfChanged();
    std::wstring readings = key;
    std::replace(readings.begin(), readings.end(), L'-', L' ');
    bool ok = AppendLine(customPath_, text + L" " + readings);
    customTime_ = LastWrite(customPath_);
    Apply(key, text, false, true);
    return ok;
}

void UserModel::ForgetAll(const std::wstring& key, const std::wstring& text) {
    ReloadIfChanged();
    // 自訂詞檔：拿掉相符的行，其餘原封不動
    std::wstring all = ReadUtf8(customPath_), out;
    bool changed = false;
    for (const auto& line : Lines(all)) {
        std::wstring t, k;
        if (ParseCustomLine(line, t, k) && t == text && k == key) {
            changed = true;
            continue;
        }
        out += line + L"\n";
    }
    while (out.size() >= 2 && out.compare(out.size() - 2, 2, L"\n\n") == 0) out.pop_back();
    if (changed) {
        WriteAll(customPath_, out, true);
        customTime_ = LastWrite(customPath_);
    }
    Apply(key, text, true, false);
    Append(L"-\t" + key + L"\t" + text);
    auto it = ctx_.find(key);
    if (it != ctx_.end()) {
        auto& v = it->second;
        v.erase(std::remove_if(v.begin(), v.end(), [&](const Context& c) { return c.text == text; }), v.end());
    }
    Append(L"-@\t" + key + L"\t" + text);
}

// ------------------------------------------------------------------ 句子

void UserModel::AddHistory(const std::wstring& key, const std::wstring& text) {
    if (dir_.empty() || key.empty() || text.empty()) return;
    ReloadIfChanged();
    if (!history_.empty() && history_.front().text == text) return;
    history_.erase(std::remove_if(history_.begin(), history_.end(), [&](const Sentence& s) { return s.text == text; }),
                   history_.end());
    history_.insert(history_.begin(), {key, text});
    if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
    AppendLine(historyPath_, key + L"\t" + text);
    historyTime_ = LastWrite(historyPath_);  // 自己寫的不用觸發重新載入
    if (++historyLines_ > kMaxHistory * 3) {
        std::wstring out;
        for (auto it = history_.rbegin(); it != history_.rend(); ++it) out += it->key + L"\t" + it->text + L"\n";
        if (WriteAll(historyPath_, out)) historyLines_ = history_.size();
        historyTime_ = LastWrite(historyPath_);
    }
}

void UserModel::AddLongPhrase(const std::wstring& text) {
    if (dir_.empty() || text.empty()) return;
    ReloadIfChanged();
    auto it = std::find_if(longPhrases_.begin(), longPhrases_.end(), [&](const LongPhrase& l) { return l.text == text; });
    int freq = 1;
    if (it != longPhrases_.end()) {
        freq = ++it->freq;
    } else {
        longPhrases_.push_back({text, 1});
        if (longPhrases_.size() > kMaxLongPhrases) {
            // 次數最少、最舊的先丟
            auto victim = std::min_element(longPhrases_.begin(), longPhrases_.end(),
                                           [](const LongPhrase& a, const LongPhrase& b) { return a.freq < b.freq; });
            longPhrases_.erase(victim);
        }
    }
    AppendLine(longPath_, text + L"\t" + std::to_wstring(freq));
    longTime_ = LastWrite(longPath_);
}

const std::vector<UserModel::WordCount>* UserModel::Counts(const std::wstring& key) const {
    auto it = counts_.find(key);
    return it == counts_.end() ? nullptr : &it->second;
}

void UserModel::AddCounts(const std::vector<std::pair<std::wstring, std::wstring>>& words) {
    if (dir_.empty() || words.empty()) return;
    ReloadIfChanged();
    std::wstring lines;
    for (const auto& [key, text] : words) {
        auto& v = counts_[key];
        auto it = std::find_if(v.begin(), v.end(), [&](const WordCount& w) { return w.text == text; });
        if (it == v.end()) v.push_back({text, 1});
        else ++it->count;
        ++countTotal_;
        if (!lines.empty()) lines += L"\n";
        lines += key + L"\t" + text + L"\t1";
    }
    AppendLine(lmPath_, lines);
    lmTime_ = LastWrite(lmPath_);
    countLines_ += words.size();
    // 逐筆追加的行太多就合併重寫
    size_t unique = 0;
    for (auto& kv : counts_) unique += kv.second.size();
    if (countLines_ > unique * 2 + 5000) {
        std::wstring out = L"# 若若輸入法個人用詞頻率：讀音\t詞\t次數\n";
        for (auto& kv : counts_)
            for (auto& w : kv.second) out += kv.first + L"\t" + w.text + L"\t" + std::to_wstring(w.count) + L"\n";
        if (WriteAll(lmPath_, out)) countLines_ = unique;
        lmTime_ = LastWrite(lmPath_);
    }
}

void UserModel::UseSymbol(const std::wstring& s) {
    if (s.empty()) return;
    recentSymbols_.erase(std::remove(recentSymbols_.begin(), recentSymbols_.end(), s), recentSymbols_.end());
    recentSymbols_.insert(recentSymbols_.begin(), s);
    if (recentSymbols_.size() > kMaxRecentSymbols) recentSymbols_.resize(kMaxRecentSymbols);
    if (dir_.empty()) return;
    std::wstring out;
    for (size_t i = 0; i < recentSymbols_.size(); ++i) out += (i ? L"\t" : L"") + recentSymbols_[i];
    WriteAll(recentPath_, out);
}

void UserModel::Compact() {
    // 依學習先後重寫，只保留目前還有效的學習紀錄
    std::vector<std::pair<long long, std::wstring>> lines;
    for (auto& kv : map_)
        for (auto& e : kv.second)
            if (!e.custom) lines.push_back({e.seq, kv.first + L"\t" + e.text});
    for (auto& kv : ctx_)
        for (auto& c : kv.second)
            lines.push_back({c.seq, L"@\t" + kv.first + L"\t" + c.prev + L"\t" + c.next + L"\t" + c.text});
    std::sort(lines.begin(), lines.end());
    std::wstring all;
    for (auto& l : lines) all += l.second + L"\n";
    if (WriteAll(learnedPath_, all)) {
        learnedLines_ = lines.size();
        learnedTime_ = LastWrite(learnedPath_);
    }
}

}  // namespace rr
