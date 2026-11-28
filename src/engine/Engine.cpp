#include "Engine.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <limits>
#include <mutex>

#include "NumberFormat.h"

namespace rr {

namespace {

const int kMaxSpan = 8;
const float kNegInf = -std::numeric_limits<float>::infinity();
const float kUnknownScore = -20.0f;
const float kLearnedBonus = 0.5f;
const float kContextBonus = 1.5f;  // 每對上一邊上下文加的分數
// 個人用詞頻率的權重（以自然輸入法 10 萬句打字紀錄實測，0.8 時需要改字的次數最少）；
// 資料還很少時按比例降低，避免打過一次的詞就壓過所有其他選擇
const double kLambda = 0.8;
const double kLambdaHalfAt = 2000;  // 累積這麼多個詞時權重到一半
const float kNewPhraseScore = -3.0f;
const size_t kMaxQuickResults = 120;

// 成對的括號（同一個位置一一對應）
const wchar_t kOpeners[] = L"「『【《〈（［｛〔〖〘“‘﹁﹃([{";
const wchar_t kClosers[] = L"」』】》〉）］｝〕〗〙”’﹂﹄)]}";

bool IsOpener(const std::wstring& s) { return s.size() == 1 && s[0] && wcschr(kOpeners, s[0]) != nullptr; }

bool IsModifier(unsigned vk) {
    switch (vk) {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_CAPITAL:
        case VK_NUMLOCK: case VK_SCROLL:
            return true;
    }
    return false;
}

bool IsLetter(unsigned vk) { return vk >= 'A' && vk <= 'Z'; }

bool IsArrowLike(unsigned vk) { return vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME || vk == VK_END; }

std::vector<std::wstring> CodePoints(const std::wstring& s) {
    std::vector<std::wstring> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (IS_HIGH_SURROGATE(s[i]) && i + 1 < s.size() && IS_LOW_SURROGATE(s[i + 1])) {
            out.push_back(s.substr(i, 2));
            ++i;
        } else {
            out.push_back(s.substr(i, 1));
        }
    }
    return out;
}

wchar_t ToFullWidth(wchar_t c) {
    if (c == L' ') return 0x3000;
    if (c >= 0x21 && c <= 0x7E) return wchar_t(c + 0xFEE0);
    return c;
}

std::wstring CloserOf(const std::wstring& s) {
    if (s.size() != 1) return {};
    const wchar_t* p = wcschr(kOpeners, s[0]);
    return p ? std::wstring(1, kClosers[p - kOpeners]) : std::wstring();
}

bool IsCloser(const std::wstring& s) { return s.size() == 1 && s[0] && wcschr(kClosers, s[0]) != nullptr; }

std::wstring OpenerOf(const std::wstring& s) {
    if (s.size() != 1 || !s[0]) return {};
    const wchar_t* p = wcschr(kClosers, s[0]);
    return p ? std::wstring(1, kOpeners[p - kClosers]) : std::wstring();
}

unsigned long long FileTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return 0;
    return (unsigned long long)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
}

// 每個音節的第一個注音符號：「ㄔㄜ-ㄕㄨㄟˇ」→「ㄔㄕ」
std::wstring Initials(const std::wstring& key) {
    std::wstring out;
    bool start = true;
    for (wchar_t c : key) {
        if (c == L'-') { start = true; continue; }
        if (start) { out += c; start = false; }
    }
    return out;
}

struct QuickEntry { std::wstring initials, key, text; float score; };

// 詞庫快打用的四字詞索引，第一次用到才建立，整個行程共用
const std::vector<QuickEntry>& IdiomIndex(const Dictionary* d) {
    static std::vector<QuickEntry> idx;
    static std::once_flag once;
    std::call_once(once, [d] {
        if (!d || !d->IsOpen()) return;
        d->ForEach([](const wchar_t* key, size_t kl, const wchar_t* text, size_t tl, float score) {
            if (std::count(key, key + kl, L'-') != 3) return;
            std::wstring t(text, tl);
            if (CodePoints(t).size() != 4) return;
            std::wstring k(key, kl);
            idx.push_back({Initials(k), k, t, score});
        });
        std::stable_sort(idx.begin(), idx.end(), [](const QuickEntry& a, const QuickEntry& b) { return a.score > b.score; });
    });
    return idx;
}

// ---- 近音字
struct Syl { wchar_t ini = 0, med = 0, fin = 0, tone = 0; };

Syl ParseSyl(const std::wstring& k) {
    Syl s;
    for (wchar_t c : k) {
        if (c >= L'ㄅ' && c <= L'ㄙ') s.ini = c;
        else if (c == L'ㄧ' || c == L'ㄨ' || c == L'ㄩ') s.med = c;
        else if (c >= L'ㄚ' && c <= L'ㄦ') s.fin = c;
        else if (c == L'ˊ' || c == L'ˇ' || c == L'ˋ' || c == L'˙') s.tone = c;
    }
    return s;
}

std::wstring JoinSyl(const Syl& s) {
    std::wstring k;
    if (s.ini) k += s.ini;
    if (s.med) k += s.med;
    if (s.fin) k += s.fin;
    if (s.tone) k += s.tone;
    return k;
}

std::vector<std::wstring> NearKeys(const std::wstring& key) {
    static const wchar_t iniPairs[][2] = {{L'ㄓ', L'ㄗ'}, {L'ㄔ', L'ㄘ'}, {L'ㄕ', L'ㄙ'}, {L'ㄋ', L'ㄌ'},
                                          {L'ㄈ', L'ㄏ'}, {L'ㄖ', L'ㄌ'}};
    static const wchar_t finPairs[][2] = {{L'ㄣ', L'ㄥ'}, {L'ㄢ', L'ㄤ'}, {L'ㄛ', L'ㄜ'}};
    static const wchar_t tones[] = {0, L'ˊ', L'ˇ', L'ˋ', L'˙'};
    Syl s = ParseSyl(key);
    std::vector<Syl> bases{s};
    for (auto& p : iniPairs)
        for (int i = 0; i < 2; ++i)
            if (s.ini == p[i]) { Syl v = s; v.ini = p[1 - i]; bases.push_back(v); }
    for (auto& p : finPairs)
        for (int i = 0; i < 2; ++i)
            if (s.fin == p[i]) { Syl v = s; v.fin = p[1 - i]; bases.push_back(v); }
    std::vector<std::wstring> out;
    for (const Syl& b : bases) {
        Syl v = b;
        std::vector<wchar_t> order{b.tone};
        for (wchar_t t : tones)
            if (t != b.tone) order.push_back(t);
        for (wchar_t t : order) {
            v.tone = t;
            std::wstring k = JoinSyl(v);
            if (k != key && std::find(out.begin(), out.end(), k) == out.end()) out.push_back(k);
        }
    }
    return out;
}

}  // namespace

// ================================================================== 初始化與設定

void Engine::Init(const Dictionary* dict, const std::wstring& userDir, const std::wstring& dataDir) {
    dict_ = dict;
    dataDir_ = dataDir;
    if (!userDir.empty()) {
        user_.Init(userDir);
        settingsPath_ = userDir + L"\\settings.ini";
        cfg_.Load(settingsPath_);
        settingsTime_ = FileTime(settingsPath_);
    }
}

void Engine::ReloadIfChanged() {
    if (user_.ReloadIfChanged()) bestCache_.clear();
    unsigned long long t = FileTime(settingsPath_);
    if (t != settingsTime_) {
        cfg_ = Settings();
        cfg_.Load(settingsPath_);
        settingsTime_ = t;
    }
}

void Engine::ForceReload() {
    Reset();
    commit_.clear();
    notice_.clear();
    user_.Reload();
    bestCache_.clear();
    settingsTime_ = 0;
    ReloadIfChanged();
}

void Engine::SetChineseMode(bool on) {
    if (!on) {
        if (mode_ != Mode::Normal) ExitMode();
        if (IsComposing()) CommitAll();
    }
    chinese_ = on;
    hint_.clear();
}

// ================================================================== 按鍵分類

wchar_t Engine::Punctuation(const KeyEvent& k) const {
    if (!k.shift) {
        if (IsBpmfKey(k)) return 0;  // 倚天排列的 ' = 是注音
        switch (k.vk) {
            case VK_OEM_4: return L'「';
            case VK_OEM_6: return L'」';
            case VK_OEM_7: return L'、';
            case VK_OEM_PLUS: return L'＝';
            case VK_OEM_5: return L'＼';
        }
        return 0;
    }
    switch (k.vk) {
        case '1': return L'！'; case '2': return L'＠'; case '3': return L'＃'; case '4': return L'＄';
        case '5': return L'％'; case '6': return L'︿'; case '7': return L'＆'; case '8': return L'＊';
        case '9': return L'（'; case '0': return L'）';
        case VK_OEM_MINUS: return L'＿'; case VK_OEM_PLUS: return L'＋';
        case VK_OEM_4: return L'『'; case VK_OEM_6: return L'』'; case VK_OEM_5: return L'｜';
        case VK_OEM_1: return L'：'; case VK_OEM_7: return L'；';
        case VK_OEM_COMMA: return L'，'; case VK_OEM_PERIOD: return L'。'; case VK_OEM_2: return L'？';
        case VK_OEM_3: return L'～';
    }
    return 0;
}

bool Engine::IsBpmfKey(const KeyEvent& k) const {
    return !k.shift && MapLayout(cfg_.layout, k.vk).kind != BpmfKind::None;
}

bool Engine::IsNumpadLiteral(unsigned vk, wchar_t& out) {
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { out = wchar_t(L'0' + (vk - VK_NUMPAD0)); return true; }
    switch (vk) {
        case VK_DECIMAL: out = L'.'; return true;
        case VK_ADD: out = L'+'; return true;
        case VK_SUBTRACT: out = L'-'; return true;
        case VK_MULTIPLY: out = L'*'; return true;
        case VK_DIVIDE: out = L'/'; return true;
    }
    return false;
}

bool Engine::TestKey(const KeyEvent& k) const {
    if (IsModifier(k.vk)) return false;
    if (mode_ != Mode::Normal || candOpen_) return true;
    if (k.ctrl && k.alt) return k.vk == 'G' && !k.shift;  // 繁簡切換
    if (k.alt) return false;
    if (k.shift && !k.ctrl && k.vk == VK_SPACE) return true;  // 全半形切換
    const bool composing = IsComposing();
    if (!chinese_) return fullWidth_ && !k.ctrl && k.ch >= 0x20;
    if (k.ctrl) return !k.shift && k.vk >= '2' && k.vk <= '9' && !readings_.empty() && syl_.Empty();
    if (k.capsLock && IsLetter(k.vk)) return composing || fullWidth_;
    if (IsBpmfKey(k)) return k.vk == VK_SPACE ? (composing || fullWidth_) : true;
    if (!k.shift && k.vk == VK_OEM_3) return true;  // 文字範本
    if (Punctuation(k)) return true;
    wchar_t c;
    if (!composing) return fullWidth_ && (k.ch > 0x20 || IsNumpadLiteral(k.vk, c));
    switch (k.vk) {
        case VK_RETURN: case VK_ESCAPE: case VK_BACK: case VK_DELETE: case VK_LEFT: case VK_RIGHT:
        case VK_HOME: case VK_END: case VK_UP: case VK_DOWN: case VK_TAB: case VK_PRIOR: case VK_NEXT:
            return true;
    }
    if (IsNumpadLiteral(k.vk, c)) return true;
    if (k.shift && IsLetter(k.vk)) return true;
    return k.ch >= 0x20;
}

// ================================================================== 按鍵處理

bool Engine::ProcessKey(const KeyEvent& k) {
    if (!TestKey(k)) return false;
    ProcessKeyImpl(k);
    lastVk_ = k.vk;
    UpdateHint();
    return true;
}

bool Engine::ProcessKeyImpl(const KeyEvent& k) {
    if (!IsComposing()) ReloadIfChanged();

    if (k.ctrl && k.alt && k.vk == 'G') {
        simplified_ = !simplified_;
        if (simplified_ && !conv_.Loaded() && !dataDir_.empty()) conv_.Load(dataDir_ + L"\\ts.txt");
        notice_ = simplified_ ? L"简体输出" : L"繁體輸出";
        return true;
    }
    if (k.shift && !k.ctrl && !k.alt && k.vk == VK_SPACE && mode_ == Mode::Normal && !candOpen_) {
        fullWidth_ = !fullWidth_;
        notice_ = fullWidth_ ? L"全形" : L"半形";
        return true;
    }
    if (mode_ != Mode::Normal) {
        HandleModeKey(k);
        return true;
    }
    if (candOpen_ && HandleCandidateKey(k)) return true;
    if (!chinese_) {
        commit_ += ToFullWidth(k.ch);
        return true;
    }
    const bool composing = IsComposing();
    const int n = (int)readings_.size();

    if (k.ctrl) {  // Ctrl+數字：把游標前 N 個字加入或移出詞庫
        int len = int(k.vk - '0');
        TogglePhrase(cursor_ - len, len);
        return true;
    }
    if (selAnchor_ >= 0 && HandleSelectionKey(k)) return true;
    if (k.shift && IsArrowLike(k.vk) && syl_.Empty() && n > 0) {
        selAnchor_ = cursor_;
        HandleSelectionKey(k);
        return true;
    }
    if (k.capsLock && IsLetter(k.vk)) {
        wchar_t c = k.ch ? k.ch : wchar_t(k.vk);
        CommitAll();
        commit_ += fullWidth_ ? ToFullWidth(c) : c;
        return true;
    }
    // 快打：連按兩次「,」→ 詞庫快打，「,.」→ 記憶快打
    if (!k.shift && (k.vk == VK_OEM_COMMA || k.vk == VK_OEM_PERIOD) && lastVk_ == VK_OEM_COMMA && syl_.Single() &&
        syl_.Single() == MapLayout(cfg_.layout, VK_OEM_COMMA).symbol) {
        syl_.Clear();
        EnterMode(k.vk == VK_OEM_COMMA ? Mode::Idiom : Mode::Memory);
        return true;
    }
    // ` → 文字範本
    if (!k.shift && k.vk == VK_OEM_3 && !IsBpmfKey(k)) {
        if (syl_.Empty()) EnterMode(Mode::Template);
        return true;
    }
    // ～～ → 數字快打
    if (k.shift && k.vk == VK_OEM_3 && syl_.Empty() && cursor_ > 0 && readings_[cursor_ - 1].literal &&
        readings_[cursor_ - 1].text == L"～") {
        DeleteReading(cursor_ - 1);
        EnterMode(Mode::Number);
        return true;
    }
    if (IsBpmfKey(k)) {
        BpmfKey b = MapLayout(cfg_.layout, k.vk);
        if (b.kind == BpmfKind::Tone) {
            if (syl_.Empty()) {
                if (k.vk == VK_SPACE) {
                    if (!composing) commit_ += fullWidth_ ? L"\x3000" : L" ";
                    else if (cfg_.spaceOpensCandidates) OpenCandidates();
                    else InsertLiteral(fullWidth_ ? L"\x3000" : L" ");
                }
                return true;
            }
            std::wstring key = syl_.KeyWithTone(b.symbol);
            // 不存在的拼音就留著讓使用者修正
            if (!dict_ || !dict_->IsOpen() || dict_->Has(key) || user_.Get(key)) {
                syl_.Clear();
                InsertReading({key, false, L""});
            }
            return true;
        }
        syl_.Put(b);
        return true;
    }
    if (wchar_t p = Punctuation(k)) {
        InsertPunctuation(std::wstring(1, p));
        return true;
    }
    wchar_t c;
    if (!composing) {  // 只有全形模式會走到這裡
        commit_ += ToFullWidth(IsNumpadLiteral(k.vk, c) ? c : k.ch);
        return true;
    }
    switch (k.vk) {
        case VK_RETURN:
            CommitAll();
            return true;
        case VK_ESCAPE:
            if (!syl_.Empty()) syl_.Clear();
            else Reset();
            return true;
        case VK_BACK:
            if (!syl_.Empty()) {
                syl_.Backspace();
            } else if (cursor_ > 0) {
                // 空括號「（|）」裡按倒退：左右括號一起刪
                const bool emptyPair = cursor_ < n && readings_[cursor_ - 1].literal && readings_[cursor_].literal &&
                                       IsOpener(readings_[cursor_ - 1].text) &&
                                       CloserOf(readings_[cursor_ - 1].text) == readings_[cursor_].text;
                if (emptyPair) DeleteReading(cursor_);
                DeleteReading(cursor_ - 1);
            }
            return true;
        case VK_DELETE:
            if (syl_.Empty() && cursor_ < n) DeleteReading(cursor_);
            return true;
        case VK_LEFT:
            if (syl_.Empty() && cursor_ > 0) --cursor_;
            return true;
        case VK_RIGHT:
            if (syl_.Empty() && cursor_ == n && !hint_.empty()) EnterMode(Mode::LongPhrase);
            else if (syl_.Empty() && cursor_ < n) ++cursor_;
            return true;
        case VK_HOME:
            if (syl_.Empty()) cursor_ = 0;
            return true;
        case VK_END:
            if (syl_.Empty()) cursor_ = n;
            return true;
        case VK_DOWN:
            OpenCandidates();
            return true;
        case VK_UP:
            if (syl_.Empty() && n > 0) {
                int p = cursor_ < n ? cursor_ : n - 1;
                if (readings_[p].literal) OpenSymbolTable();
                else OpenNearSound();
            }
            return true;
        case VK_TAB: case VK_PRIOR: case VK_NEXT:
            return true;
    }
    if (IsNumpadLiteral(k.vk, c)) {
        InsertLiteral(std::wstring(1, fullWidth_ ? ToFullWidth(c) : c));
        return true;
    }
    if (k.shift && IsLetter(k.vk)) {
        wchar_t ch = k.ch ? k.ch : wchar_t(k.vk);
        InsertLiteral(std::wstring(1, fullWidth_ ? ToFullWidth(ch) : ch));
        return true;
    }
    // 其他可見字元：先送出組字再送出這個字，避免組字卡在畫面上
    CommitAll();
    if (k.ch >= 0x20) commit_ += fullWidth_ ? ToFullWidth(k.ch) : k.ch;
    return true;
}

bool Engine::HandleSelectionKey(const KeyEvent& k) {
    const int n = (int)readings_.size();
    if (k.shift && IsArrowLike(k.vk)) {
        switch (k.vk) {
            case VK_LEFT: if (cursor_ > 0) --cursor_; break;
            case VK_RIGHT: if (cursor_ < n) ++cursor_; break;
            case VK_HOME: cursor_ = 0; break;
            case VK_END: cursor_ = n; break;
        }
        int len = std::abs(cursor_ - selAnchor_);
        if (len > 0) notice_ = L"選取「" + SpanText(std::min(cursor_, selAnchor_), len) + L"」 Enter 加詞　Del 刪詞　Esc 取消";
        return true;
    }
    switch (k.vk) {
        case VK_RETURN: AddSelectedPhrase(false); selAnchor_ = -1; return true;
        case VK_DELETE: AddSelectedPhrase(true); selAnchor_ = -1; return true;
        case VK_ESCAPE: selAnchor_ = -1; return true;
    }
    selAnchor_ = -1;  // 其他鍵：取消選取，照常處理
    return false;
}

bool Engine::Navigate(const KeyEvent& k) {
    const int n = (int)cand_.size();
    const int page = cfg_.pageSize;
    if (n == 0) return k.vk == VK_UP || k.vk == VK_DOWN || k.vk == VK_PRIOR || k.vk == VK_NEXT;
    switch (k.vk) {
        case VK_UP: candSel_ = std::max(0, candSel_ - 1); return true;
        case VK_DOWN: candSel_ = std::min(n - 1, candSel_ + 1); return true;
        case VK_LEFT: case VK_PRIOR: candSel_ = std::max(0, CandidatePageStart() - page); return true;
        case VK_RIGHT: case VK_NEXT: {
            int next = CandidatePageStart() + page;
            if (next < n) candSel_ = next;
            return true;
        }
        case VK_HOME: candSel_ = 0; return true;
        case VK_END: candSel_ = n - 1; return true;
    }
    return false;
}

bool Engine::HandleCandidateKey(const KeyEvent& k) {
    const int n = (int)cand_.size();
    const int page = cfg_.pageSize;
    int digit = -1;
    if (!k.shift && !k.ctrl && k.vk >= '1' && k.vk <= '9') digit = int(k.vk - '1');
    if (k.vk >= VK_NUMPAD1 && k.vk <= VK_NUMPAD9) digit = int(k.vk - VK_NUMPAD1);
    if (digit >= 0) {
        if (digit < page && CandidatePageStart() + digit < n) Choose(cand_[CandidatePageStart() + digit]);
        return true;
    }
    if (k.vk == VK_SPACE) {
        int next = CandidatePageStart() + page;
        candSel_ = next < n ? next : 0;
        return true;
    }
    if (Navigate(k)) return true;
    switch (k.vk) {
        case VK_RETURN: Choose(cand_[candSel_]); return true;
        case VK_ESCAPE: case VK_BACK: CloseCandidates(); return true;
        case VK_DELETE: {
            // 刪掉學錯的詞（自訂詞、全域學習、上下文學習一起刪）
            const Cand c = cand_[candSel_];
            if (c.kind != Kind::Phrase) return true;
            std::wstring key = SpanKey(c.start, c.len);
            if (!user_.HasAny(key, c.text)) {
                notice_ = L"「" + c.text + L"」是內建詞，無法刪除";
                return true;
            }
            user_.ForgetAll(key, c.text);
            for (auto it = fixed_.begin(); it != fixed_.end();)
                it = (it->start == c.start && it->len == c.len && it->text == c.text) ? fixed_.erase(it) : it + 1;
            bestCache_.clear();
            notice_ = L"已刪除「" + c.text + L"」的學習紀錄";
            int sel = candSel_;
            Walk();
            if (OpenCandidates()) candSel_ = std::min(sel, (int)cand_.size() - 1);
            return true;
        }
    }
    if (IsBpmfKey(k) || Punctuation(k)) {
        Choose(cand_[candSel_]);
        return false;  // 讓 ProcessKey 接著把這個鍵打進去
    }
    return true;
}

// ================================================================== 特殊模式（符號表、範本、快打、數字、長句）

void Engine::EnterMode(Mode m) {
    CloseCandidates();
    selAnchor_ = -1;
    mode_ = m;
    filter_.clear();
    symbolCat_ = -1;
    gridSel_ = gridCatSel_ = 0;
    RefreshModeCandidates();
    if (m == Mode::LongPhrase && cand_.empty()) ExitMode();
}

void Engine::ExitMode() {
    mode_ = Mode::Normal;
    filter_.clear();
    symbolCat_ = -1;
    CloseCandidates();
}

void Engine::OpenSymbolTable() {
    if (mode_ != Mode::Normal) ExitMode();
    CloseCandidates();
    syl_.Clear();
    EnterMode(Mode::Symbol);
}

void Engine::ShowCandidates(std::vector<Cand> c) {
    cand_ = std::move(c);
    candText_.clear();
    for (auto& x : cand_) candText_.push_back(x.label);
    candSel_ = 0;
    candOpen_ = true;
}

void Engine::RefreshModeCandidates() {
    std::vector<Cand> c;
    switch (mode_) {
        case Mode::Symbol:
            BuildGrid();  // 符號表用表格顯示，候選清單留空
            break;
        case Mode::Template: {
            std::wstring f = filter_;
            auto lower = [](std::wstring s) {
                for (auto& ch : s) ch = (wchar_t)towlower(ch);
                return s;
            };
            std::vector<Cand> exact, prefix;
            for (const auto& t : user_.Templates()) {
                std::wstring code = lower(t.code);
                if (!f.empty() && code.compare(0, f.size(), f) != 0) continue;
                std::wstring preview = t.text.substr(0, 18);
                std::replace(preview.begin(), preview.end(), L'\r', L' ');
                std::replace(preview.begin(), preview.end(), L'\n', L' ');
                Cand x{Kind::Template, t.code + L"　" + (t.title.empty() || t.title == t.code ? preview : t.title), t.text};
                (code == f ? exact : prefix).push_back(x);
            }
            c = exact;
            c.insert(c.end(), prefix.begin(), prefix.end());
            break;
        }
        case Mode::Idiom: {
            if (filter_.empty()) break;
            for (const auto& e : IdiomIndex(dict_)) {
                if (e.initials.compare(0, filter_.size(), filter_) != 0) continue;
                if (std::any_of(c.begin(), c.end(), [&](const Cand& x) { return x.text == e.text; })) continue;
                c.push_back({Kind::Readings, e.text, e.text, -1, 0, e.key});
                if (c.size() >= kMaxQuickResults) break;
            }
            break;
        }
        case Mode::Memory: {
            for (const auto& s : user_.History()) {
                if (Initials(s.key).compare(0, filter_.size(), filter_) != 0) continue;
                c.push_back({Kind::Readings, s.text, s.text, -1, 0, s.key});
                if (c.size() >= kMaxQuickResults) break;
            }
            break;
        }
        case Mode::Number:
            for (auto& s : NumberCandidates(filter_)) c.push_back({Kind::Insert, s, s});
            break;
        case Mode::LongPhrase: {
            std::wstring typed = ConvertedText();
            std::vector<UserModel::LongPhrase> hits;
            for (const auto& l : user_.LongPhrases())
                if (l.text.size() > typed.size() && l.text.compare(0, typed.size(), typed) == 0) hits.push_back(l);
            std::stable_sort(hits.begin(), hits.end(),
                             [](const UserModel::LongPhrase& a, const UserModel::LongPhrase& b) { return a.freq > b.freq; });
            for (auto& h : hits) {
                c.push_back({Kind::Long, h.text, h.text});
                if (c.size() >= kMaxQuickResults) break;
            }
            break;
        }
        case Mode::Normal:
            break;
    }
    ShowCandidates(std::move(c));
}

void Engine::HandleModeKey(const KeyEvent& k) {
    const int n = (int)cand_.size();
    auto chooseSelected = [&] {
        if (n > 0) Choose(cand_[candSel_]);
    };
    if (mode_ == Mode::Symbol) {
        HandleGridKey(k);
        return;
    }
    if (k.vk == VK_ESCAPE) {
        ExitMode();
        return;
    }
    switch (mode_) {
        case Mode::Symbol:
        case Mode::LongPhrase: {
            int digit = -1;
            if (!k.shift && k.vk >= '1' && k.vk <= '9') digit = int(k.vk - '1');
            if (k.vk >= VK_NUMPAD1 && k.vk <= VK_NUMPAD9) digit = int(k.vk - VK_NUMPAD1);
            if (digit >= 0) {
                if (digit < cfg_.pageSize && CandidatePageStart() + digit < n) Choose(cand_[CandidatePageStart() + digit]);
                return;
            }
            if (k.vk == VK_SPACE && n > 0) {
                int next = CandidatePageStart() + cfg_.pageSize;
                candSel_ = next < n ? next : 0;
                return;
            }
            if (Navigate(k)) return;
            if (k.vk == VK_RETURN) chooseSelected();
            else if (k.vk == VK_BACK) ExitMode();
            return;
        }
        case Mode::Template: {
            if (k.vk == VK_RETURN || k.vk == VK_SPACE) { chooseSelected(); return; }
            if (k.vk == VK_BACK) {
                if (filter_.empty()) ExitMode();
                else { filter_.pop_back(); RefreshModeCandidates(); }
                return;
            }
            if (!k.shift && k.vk == VK_OEM_3 && filter_.empty()) {  // 連按兩次 ` 打出 ` 本身
                ExitMode();
                InsertText(L"`");
                return;
            }
            if (Navigate(k)) return;
            if (!k.ctrl && k.ch > 0x20 && k.ch < 0x7F && filter_.size() < 32) {
                filter_ += (wchar_t)towlower(k.ch);
                RefreshModeCandidates();
            }
            return;
        }
        case Mode::Idiom:
        case Mode::Memory: {
            if (k.vk == VK_RETURN || k.vk == VK_SPACE) { chooseSelected(); return; }
            if (k.vk == VK_BACK) {
                if (filter_.empty()) ExitMode();
                else { filter_.pop_back(); RefreshModeCandidates(); }
                return;
            }
            if (Navigate(k)) return;
            BpmfKey b = MapLayout(cfg_.layout, k.vk);
            if (!k.shift && b.kind != BpmfKind::None && b.kind != BpmfKind::Tone && filter_.size() < 8) {
                filter_ += b.symbol;
                RefreshModeCandidates();
            }
            return;
        }
        case Mode::Number: {
            if (k.vk == VK_RETURN || k.vk == VK_SPACE) { chooseSelected(); return; }
            if (k.vk == VK_BACK) {
                if (filter_.empty()) ExitMode();
                else { filter_.pop_back(); RefreshModeCandidates(); }
                return;
            }
            if (k.vk == VK_UP || k.vk == VK_DOWN || k.vk == VK_PRIOR || k.vk == VK_NEXT) {
                Navigate(k);
                return;
            }
            wchar_t c = 0;
            if (!k.shift && k.vk >= '0' && k.vk <= '9') c = wchar_t(k.vk);
            else if (k.vk >= VK_NUMPAD0 && k.vk <= VK_NUMPAD9) c = wchar_t(L'0' + (k.vk - VK_NUMPAD0));
            else if (k.vk == VK_DECIMAL || (!k.shift && k.vk == VK_OEM_PERIOD)) c = L'.';
            else if (k.vk == VK_ADD || (k.shift && k.vk == VK_OEM_PLUS)) c = L'+';
            else if (k.vk == VK_SUBTRACT || (!k.shift && k.vk == VK_OEM_MINUS)) c = L'-';
            else if (k.vk == VK_MULTIPLY || (k.shift && k.vk == '8')) c = L'*';
            else if (k.vk == VK_DIVIDE || (!k.shift && k.vk == VK_OEM_2)) c = L'/';
            else if (k.shift && k.vk == '9') c = L'(';
            else if (k.shift && k.vk == '0') c = L')';
            if (c && filter_.size() < 40) {
                filter_ += c;
                RefreshModeCandidates();
            }
            return;
        }
        case Mode::Normal:
            return;
    }
}

void Engine::BuildGrid() {
    grid_.clear();
    const auto& cats = user_.Symbols();
    auto head = [](const std::vector<std::wstring>& v) {
        return std::vector<std::wstring>(v.begin(), v.begin() + std::min<size_t>(kGridCols, v.size()));
    };
    if (symbolCat_ == -1) {
        if (!user_.RecentSymbols().empty()) grid_.push_back({L"最近使用", head(user_.RecentSymbols()), -2});
        for (int i = 0; i < (int)cats.size(); ++i) grid_.push_back({cats[i].name, head(cats[i].symbols), i});
    } else {
        const auto& syms = symbolCat_ == -2 ? user_.RecentSymbols() : cats[symbolCat_].symbols;
        for (size_t i = 0; i < syms.size(); i += kGridCols)
            grid_.push_back({L"", std::vector<std::wstring>(syms.begin() + i, syms.begin() + std::min(syms.size(), i + kGridCols)),
                             symbolCat_});
    }
    gridSel_ = grid_.empty() ? 0 : std::clamp(gridSel_, 0, (int)grid_.size() - 1);
}

void Engine::PickGridCell(int row, int col) {
    if (mode_ != Mode::Symbol || row < 0 || row >= (int)grid_.size()) return;
    if (col < 0) {  // 展開分類
        if (symbolCat_ != -1) return;
        gridCatSel_ = row;
        symbolCat_ = grid_[row].category;
        gridSel_ = 0;
        BuildGrid();
        return;
    }
    if (col < (int)grid_[row].cells.size()) InsertSymbol(grid_[row].cells[col]);
}

void Engine::InsertSymbol(const std::wstring& s) {
    user_.UseSymbol(s);
    ExitMode();
    InsertPunctuation(s);  // 符號一樣放進組字區，可以再按 ↓ 換
}

void Engine::HandleGridKey(const KeyEvent& k) {
    const int rows = (int)grid_.size();
    auto back = [&] {
        symbolCat_ = -1;
        gridSel_ = gridCatSel_;
        BuildGrid();
    };
    int digit = -1;
    if (!k.shift && k.vk >= '1' && k.vk < '1' + kGridCols) digit = int(k.vk - '1');
    if (k.vk >= VK_NUMPAD1 && k.vk < VK_NUMPAD1 + kGridCols) digit = int(k.vk - VK_NUMPAD1);
    if (digit >= 0) {
        PickGridCell(gridSel_, digit);
        return;
    }
    switch (k.vk) {
        case VK_ESCAPE:
            if (symbolCat_ != -1) back();
            else ExitMode();
            return;
        case VK_BACK: case VK_LEFT:
            if (symbolCat_ != -1) back();
            else if (k.vk == VK_BACK) ExitMode();
            return;
        case VK_RIGHT: case VK_RETURN:
            if (symbolCat_ == -1) PickGridCell(gridSel_, -1);
            return;
        case VK_UP: gridSel_ = std::max(0, gridSel_ - 1); return;
        case VK_DOWN: gridSel_ = std::min(rows - 1, gridSel_ + 1); return;
        case VK_PRIOR: gridSel_ = std::max(0, GridPageStart() - kGridRows); return;
        case VK_NEXT: case VK_SPACE: {
            int next = GridPageStart() + kGridRows;
            if (next < rows) gridSel_ = next;
            else if (k.vk == VK_SPACE) gridSel_ = 0;
            return;
        }
        case VK_HOME: gridSel_ = 0; return;
        case VK_END: gridSel_ = std::max(0, rows - 1); return;
    }
}

std::wstring Engine::CandidateTitle() const {
    switch (mode_) {
        case Mode::Normal:
            if (nearSound_) return L"近音字";
            if (!cand_.empty() && cand_[0].kind == Kind::ReplaceLiteral) return L"相似符號（↑ 符號表）";
            return L"";
        case Mode::Symbol:
            if (symbolCat_ == -1) return L"符號表";
            if (symbolCat_ == -2) return L"符號：最近使用";
            return L"符號：" + user_.Symbols()[symbolCat_].name;
        case Mode::Template: return L"文字範本：" + (filter_.empty() ? L"輸入代碼" : filter_);
        case Mode::Idiom: return L"詞庫快打：" + (filter_.empty() ? L"輸入每個字的第一個注音" : filter_);
        case Mode::Memory: return L"記憶快打：" + (filter_.empty() ? L"最近打過的句子" : filter_);
        case Mode::Number: return L"數字快打：" + (filter_.empty() ? L"輸入數字或算式" : filter_);
        case Mode::LongPhrase: return L"長句聯想";
    }
    return L"";
}

bool Engine::CandidateNumbered() const {
    return mode_ == Mode::Normal || mode_ == Mode::Symbol || mode_ == Mode::LongPhrase;
}

std::wstring Engine::ModePrompt() const {
    switch (mode_) {
        case Mode::Template: return L"`" + filter_;
        case Mode::Idiom: return L"〔詞庫〕" + filter_;
        case Mode::Memory: return L"〔記憶〕" + filter_;
        case Mode::Number: return L"〔數字〕" + filter_;
        default: return L"";
    }
}

// ================================================================== 組字區

void Engine::SelectCandidate(int index) {
    if (candOpen_ && index >= 0 && index < (int)cand_.size()) {
        Choose(cand_[index]);
        UpdateHint();
    }
}

std::wstring Engine::SpanKey(int start, int len) const {
    std::wstring key;
    for (int i = start; i < start + len; ++i) {
        if (i > start) key += L'-';
        key += readings_[i].key;
    }
    return key;
}

std::wstring Engine::SpanText(int start, int len) const {
    std::wstring s;
    for (int i = start; i < start + len && i < (int)perReading_.size(); ++i) s += perReading_[i];
    return s;
}

bool Engine::SpanHasLiteral(int start, int len) const {
    for (int i = start; i < start + len; ++i)
        if (readings_[i].literal) return true;
    return false;
}

bool Engine::BestFor(int start, int len, std::wstring& text, float& score) {
    std::wstring key = SpanKey(start, len);
    auto it = bestCache_.find(key);
    if (it == bestCache_.end()) {
        Best b{L"", kNegInf, false};
        std::vector<Candidate> v;
        if (dict_ && dict_->IsOpen()) dict_->Lookup(key, v, 1);
        if (!v.empty()) b = {v[0].text, v[0].score, true};
        // 個人用詞頻率：P = (1-λ)·P詞庫 + λ·P個人
        if (const long long total = user_.CountTotal()) {
            const double lam = kLambda * (double)total / ((double)total + kLambdaHalfAt);
            if (b.found) b.score += (float)std::log10(1 - lam);
            if (const auto* counts = user_.Counts(key)) {
                std::vector<Candidate> all;
                if (dict_ && dict_->IsOpen()) dict_->Lookup(key, all, 200);
                for (const auto& w : *counts) {
                    double pd = 0;
                    for (const auto& a : all)
                        if (a.text == w.text) { pd = std::pow(10.0, a.score); break; }
                    float s = (float)std::log10((1 - lam) * pd + lam * (double)w.count / (double)total);
                    if (!b.found || s > b.score) b = {w.text, s, true};
                }
            }
        }
        const float learnedScore = b.found ? b.score + kLearnedBonus : kNewPhraseScore;
        if (const auto* u = user_.Get(key)) {
            if (!u->empty()) b = {u->front().text, learnedScore, true};
        } else if (const auto* cs = len > 1 ? user_.GetContexts(key) : nullptr) {
            // 多字詞在兩個以上不同上下文被選過 → 當成全域偏好（單字不升級，避免「的/得」互蓋）
            for (const auto& c : *cs) {  // 新的在前
                int uses = (int)std::count_if(cs->begin(), cs->end(),
                                              [&](const UserModel::Context& o) { return o.text == c.text; });
                if (uses >= 2) {
                    b = {c.text, learnedScore, true};
                    break;
                }
            }
        }
        it = bestCache_.emplace(key, b).first;
    }
    if (!it->second.found) return false;
    text = it->second.text;
    score = it->second.score;
    return true;
}

// 上下文學習：比對讀音序列，prev 要剛好接在 i 前面、next 要剛好接在 end 後面
bool Engine::MatchBefore(int i, const std::wstring& prev) const {
    if (prev.empty()) return false;
    int m = int(std::count(prev.begin(), prev.end(), L'-')) + 1;
    return i - m >= 0 && !SpanHasLiteral(i - m, m) && SpanKey(i - m, m) == prev;
}

bool Engine::MatchAfter(int end, const std::wstring& next) const {
    if (next.empty()) return false;
    int m = int(std::count(next.begin(), next.end(), L'-')) + 1;
    return end + m <= (int)readings_.size() && !SpanHasLiteral(end, m) && SpanKey(end, m) == next;
}

bool Engine::ApplyContext(int i, int len, Node& node) const {
    const auto* v = user_.GetContexts(SpanKey(i, len));
    if (!v) return false;
    const UserModel::Context* hit = nullptr;
    int bestHits = 0;
    for (const auto& c : *v) {  // 新的在前，同分時保留最新的選擇
        int hits = (MatchBefore(i, c.prev) ? 1 : 0) + (MatchAfter(i + len, c.next) ? 1 : 0);
        if (hits > bestHits) {
            bestHits = hits;
            hit = &c;
        }
    }
    if (!hit) return false;
    node.text = hit->text;
    node.score += kContextBonus * bestHits;
    return true;
}

// 選字當下，前一個詞與後一個詞的讀音（以目前的斷詞為準）
void Engine::NeighborKeys(int start, int len, std::wstring& prev, std::wstring& next) const {
    const int n = (int)readings_.size();
    prev.clear();
    next.clear();
    if (start > 0 && !readings_[start - 1].literal) {
        int plen = 1;
        for (const auto& nd : path_)
            if (nd.start + nd.len == start) plen = nd.len;
        if (SpanHasLiteral(start - plen, plen)) plen = 1;
        prev = SpanKey(start - plen, plen);
    }
    const int end = start + len;
    if (end < n && !readings_[end].literal) {
        int nlen = 1;
        for (const auto& nd : path_)
            if (nd.start == end && end + nd.len <= n) nlen = nd.len;
        if (SpanHasLiteral(end, nlen)) nlen = 1;
        next = SpanKey(end, nlen);
    }
}

void Engine::CandidatesFor(const std::wstring& key, std::vector<std::wstring>& out) {
    if (const auto* u = user_.Get(key))
        for (auto& e : *u) out.push_back(e.text);
    if (const auto* cs = user_.GetContexts(key))
        for (auto& c : *cs)
            if (std::find(out.begin(), out.end(), c.text) == out.end()) out.push_back(c.text);
    if (const auto* counts = user_.Counts(key)) {  // 常用的詞排前面
        std::vector<UserModel::WordCount> sorted(*counts);
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const UserModel::WordCount& a, const UserModel::WordCount& b) { return a.count > b.count; });
        for (auto& w : sorted)
            if (w.count >= 2 && std::find(out.begin(), out.end(), w.text) == out.end()) out.push_back(w.text);
    }
    std::vector<Candidate> v;
    if (dict_ && dict_->IsOpen()) dict_->Lookup(key, v, 200);
    for (auto& c : v)
        if (std::find(out.begin(), out.end(), c.text) == out.end()) out.push_back(c.text);
}

void Engine::Walk() {
    const int n = (int)readings_.size();
    std::vector<float> best(n + 1, kNegInf);
    std::vector<Node> back(n + 1);
    best[0] = 0;
    auto allowed = [&](int s, int l) {
        for (auto& f : fixed_) {
            bool overlap = s < f.start + f.len && f.start < s + l;
            if (overlap && !(f.start == s && f.len == l)) return false;
        }
        return true;
    };
    auto fixedAt = [&](int s, int l) -> const Fixed* {
        for (auto& f : fixed_)
            if (f.start == s && f.len == l) return &f;
        return nullptr;
    };
    for (int i = 0; i < n; ++i) {
        if (best[i] == kNegInf) continue;
        for (int len = 1; len <= kMaxSpan && i + len <= n; ++len) {
            if (len > 1 && SpanHasLiteral(i, len)) break;
            if (!allowed(i, len)) continue;
            Node node{i, len, L"", 0.0f};
            if (const Fixed* f = fixedAt(i, len)) {
                node.text = f->text;
            } else if (readings_[i].literal) {
                node.text = readings_[i].text;
            } else {
                bool found = BestFor(i, len, node.text, node.score);
                if (!found) node.score = len > 1 ? kNewPhraseScore : kUnknownScore;
                if (!ApplyContext(i, len, node) && !found) {
                    if (len > 1) continue;
                    node.text = readings_[i].key;  // 詞庫裡沒有：直接顯示注音
                }
            }
            float s = best[i] + node.score;
            if (s > best[i + len]) {
                best[i + len] = s;
                back[i + len] = node;
            }
        }
    }
    path_.clear();
    for (int p = n; p > 0;) {
        if (best[p] == kNegInf) break;  // 理論上不會發生
        path_.push_back(back[p]);
        p = back[p].start;
    }
    std::reverse(path_.begin(), path_.end());

    perReading_.assign(n, L"");
    for (auto& node : path_) {
        auto cps = CodePoints(node.text);
        if ((int)cps.size() == node.len) {
            for (int j = 0; j < node.len; ++j) perReading_[node.start + j] = cps[j];
        } else {
            perReading_[node.start] = node.text;
        }
    }
}

void Engine::InsertReading(const Reading& r) {
    readings_.insert(readings_.begin() + cursor_, r);
    for (auto it = fixed_.begin(); it != fixed_.end();) {
        if (it->start >= cursor_) { ++it->start; ++it; }
        else if (cursor_ < it->start + it->len) it = fixed_.erase(it);
        else ++it;
    }
    ++cursor_;
    Walk();
    AutoCommit();
}

void Engine::InsertLiteral(const std::wstring& text) {
    InsertReading({std::wstring(1, L'\x01') + text, true, text});
}

void Engine::InsertText(const std::wstring& text) {
    if (!readings_.empty()) InsertLiteral(text);
    else commit_ += text;
}

void Engine::InsertPunctuation(const std::wstring& p) {
    const int n = (int)readings_.size();
    // 打右括弧時，游標後面剛好是自動補上的同一個右括弧：直接跳過去
    if (IsCloser(p) && cursor_ < n && readings_[cursor_].literal && readings_[cursor_].text == p) {
        ++cursor_;
        return;
    }
    std::wstring closer = cfg_.autoBracket ? CloserOf(p) : L"";
    if (!closer.empty()) {
        InsertLiteral(p);
        InsertLiteral(closer);
        if (cursor_ > 0) --cursor_;
        return;
    }
    // 符號也當成文字放進組字區（有底線，可以按 ↓ 換其他符號）
    InsertLiteral(p);
}

void Engine::InsertReadingsFixed(const std::wstring& key, const std::wstring& text) {
    std::vector<std::wstring> syls;
    size_t p = 0;
    while (p <= key.size()) {
        size_t q = key.find(L'-', p);
        if (q == std::wstring::npos) q = key.size();
        syls.push_back(key.substr(p, q - p));
        p = q + 1;
    }
    auto cps = CodePoints(text);
    if (cps.size() != syls.size()) {
        InsertText(text);
        return;
    }
    for (size_t i = 0; i < syls.size(); ++i) {
        int at = cursor_;
        readings_.insert(readings_.begin() + at, {syls[i], false, L""});
        for (auto it = fixed_.begin(); it != fixed_.end();) {
            if (it->start >= at) { ++it->start; ++it; }
            else if (at < it->start + it->len) it = fixed_.erase(it);
            else ++it;
        }
        fixed_.push_back({at, 1, cps[i]});
        ++cursor_;
    }
    Walk();
    AutoCommit();
}

void Engine::DeleteReading(int index) {
    readings_.erase(readings_.begin() + index);
    for (auto it = fixed_.begin(); it != fixed_.end();) {
        if (index >= it->start && index < it->start + it->len) it = fixed_.erase(it);
        else { if (it->start > index) --it->start; ++it; }
    }
    if (index < cursor_) --cursor_;
    Walk();
}

void Engine::AutoCommit() {
    while ((int)readings_.size() > cfg_.maxReadings && !path_.empty()) {
        const Node first = path_.front();
        commit_ += first.text;
        readings_.erase(readings_.begin(), readings_.begin() + first.len);
        for (auto it = fixed_.begin(); it != fixed_.end();) {
            if (it->start < first.len) it = fixed_.erase(it);
            else { it->start -= first.len; ++it; }
        }
        cursor_ = std::max(0, cursor_ - first.len);
        Walk();
    }
}

void Engine::CloseCandidates() {
    candOpen_ = false;
    candText_.clear();
    cand_.clear();
    candSel_ = 0;
    nearSound_ = false;
}

bool Engine::OpenCandidates() {
    if (!syl_.Empty() || readings_.empty()) return false;
    const int n = (int)readings_.size();
    const int at = cursor_ < n ? cursor_ : n - 1;
    if (readings_[at].literal) return OpenSimilarSymbols(at);
    std::vector<Cand> c;
    for (int len = std::min(kMaxSpan, n); len >= 1; --len) {
        int start = cursor_ < n ? cursor_ : n - len;
        if (start + len > n || SpanHasLiteral(start, len)) continue;
        std::vector<std::wstring> texts;
        CandidatesFor(SpanKey(start, len), texts);
        for (auto& t : texts) c.push_back({Kind::Phrase, t, t, start, len});
    }
    if (c.empty()) return false;
    ShowCandidates(std::move(c));
    return true;
}

// 游標上的符號：列出同一類的其他符號；英數字則提供全形／半形
bool Engine::OpenSimilarSymbols(int p) {
    const std::wstring cur = readings_[p].text;
    std::vector<Cand> c;
    auto add = [&](const std::wstring& s) {
        for (auto& x : c)
            if (x.text == s) return;
        c.push_back({Kind::ReplaceLiteral, s, s, p, 1});
    };
    add(cur);
    if (IsOpener(cur) || IsCloser(cur)) {  // 括號：列出其他括號（左括號列左括號、右括號列右括號）
        const wchar_t* list = IsOpener(cur) ? kOpeners : kClosers;
        for (const wchar_t* q = list; *q; ++q) add(std::wstring(1, *q));
        ShowCandidates(std::move(c));
        return true;
    }
    if (cur.size() == 1) {
        wchar_t ch = cur[0];
        if (ch >= 0x21 && ch <= 0x7E) add(std::wstring(1, ToFullWidth(ch)));
        if (ch >= 0xFF01 && ch <= 0xFF5E) add(std::wstring(1, wchar_t(ch - 0xFEE0)));
    }
    for (const auto& cat : user_.Symbols())
        if (std::find(cat.symbols.begin(), cat.symbols.end(), cur) != cat.symbols.end())
            for (const auto& s : cat.symbols) add(s);
    if (c.size() <= 1) {
        notice_ = L"沒有其他相似符號（按 ↑ 開符號表）";
        return false;
    }
    ShowCandidates(std::move(c));
    return true;
}

bool Engine::OpenNearSound() {
    const int n = (int)readings_.size();
    if (!syl_.Empty() || n == 0) return false;
    const int p = cursor_ < n ? cursor_ : n - 1;
    std::vector<Cand> c;
    std::vector<std::wstring> seen;
    for (const auto& k : NearKeys(readings_[p].key)) {
        if (!(dict_ && dict_->Has(k)) && !user_.Get(k)) continue;
        std::vector<std::wstring> texts;
        CandidatesFor(k, texts);
        int taken = 0;
        for (auto& t : texts) {
            if (taken >= 12 || c.size() >= kMaxQuickResults) break;
            if (std::find(seen.begin(), seen.end(), t) != seen.end() || CodePoints(t).size() != 1) continue;
            seen.push_back(t);
            c.push_back({Kind::NearSound, t, t, p, 1, k});
            ++taken;
        }
    }
    if (c.empty()) {
        notice_ = L"沒有近音字";
        return false;
    }
    ShowCandidates(std::move(c));
    nearSound_ = true;
    return true;
}

void Engine::LearnSelection(int start, int len, const std::wstring& text) {
    if (!cfg_.learn) return;
    // 第一次改就記下「前一個詞 + 這個詞 + 後一個詞」，之後上下文對得上就直接用
    std::wstring prev, next;
    NeighborKeys(start, len, prev, next);
    user_.LearnContext(SpanKey(start, len), prev, next, text);
    // 沒有上下文可記（單獨打一個詞）才直接全域學習；
    // 其他情況要在兩個不同上下文都選過同一個詞才會升級成全域（見 BestFor）
    if (prev.empty() && next.empty()) user_.Learn(SpanKey(start, len), text);
    bestCache_.clear();
}

void Engine::Choose(const Cand& c) {
    const Cand pick = c;  // c 可能指向 cand_，下面會清掉
    auto fix = [&](int start, int len, const std::wstring& text) {
        for (auto it = fixed_.begin(); it != fixed_.end();) {
            bool overlap = start < it->start + it->len && it->start < start + len;
            it = overlap ? fixed_.erase(it) : it + 1;
        }
        fixed_.push_back({start, len, text});
    };
    switch (pick.kind) {
        case Kind::Phrase: {
            const int n = (int)readings_.size();
            LearnSelection(pick.start, pick.len, pick.text);
            fix(pick.start, pick.len, pick.text);
            if (cfg_.moveCursorAfterSelect || cursor_ == n) cursor_ = pick.start + pick.len;
            CloseCandidates();
            Walk();
            return;
        }
        case Kind::NearSound:
            readings_[pick.start].key = pick.key;
            fix(pick.start, 1, pick.text);
            CloseCandidates();
            bestCache_.clear();
            Walk();
            return;
        case Kind::Category:
            symbolCat_ = pick.start;
            RefreshModeCandidates();
            return;
        case Kind::Symbol:
            user_.UseSymbol(pick.text);
            ExitMode();
            InsertPunctuation(pick.text);  // 符號一樣放進組字區，可以再按 ↓ 換
            return;
        case Kind::Template:
            ExitMode();
            CommitAll();
            commit_ += pick.text;
            return;
        case Kind::Insert:
            ExitMode();
            InsertText(pick.text);
            return;
        case Kind::Readings:
            ExitMode();
            InsertReadingsFixed(pick.key, pick.text);
            return;
        case Kind::ReplaceLiteral: {
            const std::wstring old = readings_[pick.start].text;
            auto setLiteral = [&](int at, const std::wstring& t) {
                readings_[at] = {std::wstring(1, L'\x01') + t, true, t};
            };
            setLiteral(pick.start, pick.text);
            // 換括號時，配對的另一半也一起換（「…」→【…】）
            const int n = (int)readings_.size();
            if (IsOpener(old) && IsOpener(pick.text)) {
                const std::wstring oldClose = CloserOf(old);
                for (int i = pick.start + 1, depth = 0; i < n; ++i) {
                    if (!readings_[i].literal) continue;
                    if (readings_[i].text == old) ++depth;
                    else if (readings_[i].text == oldClose && depth-- == 0) { setLiteral(i, CloserOf(pick.text)); break; }
                }
            } else if (IsCloser(old) && IsCloser(pick.text)) {
                const std::wstring oldOpen = OpenerOf(old);
                for (int i = pick.start - 1, depth = 0; i >= 0; --i) {
                    if (!readings_[i].literal) continue;
                    if (readings_[i].text == old) ++depth;
                    else if (readings_[i].text == oldOpen && depth-- == 0) { setLiteral(i, OpenerOf(pick.text)); break; }
                }
            }
            user_.UseSymbol(pick.text);
            cursor_ = pick.start + 1;
            CloseCandidates();
            Walk();
            return;
        }
        case Kind::Long:
            ExitMode();
            user_.AddLongPhrase(pick.text);
            Reset();
            commit_ += pick.text;
            return;
    }
}

void Engine::TogglePhrase(int start, int len) {
    if (start < 0) {
        notice_ = L"游標前不足 " + std::to_wstring(len) + L" 個字";
        return;
    }
    if (SpanHasLiteral(start, len)) {
        notice_ = L"包含符號，無法加詞";
        return;
    }
    const std::wstring key = SpanKey(start, len), text = SpanText(start, len);
    if (user_.HasAny(key, text)) {
        user_.ForgetAll(key, text);
        notice_ = L"已刪除詞：" + text;
    } else {
        user_.AddCustom(key, text);
        notice_ = L"已加入詞庫：" + text;
    }
    bestCache_.clear();
    Walk();
}

void Engine::AddSelectedPhrase(bool remove) {
    const int a = std::min(selAnchor_, cursor_), len = std::abs(cursor_ - selAnchor_);
    if (len < 1) return;
    if (SpanHasLiteral(a, len)) {
        notice_ = L"選取範圍包含符號，無法加詞";
        return;
    }
    const std::wstring key = SpanKey(a, len), text = SpanText(a, len);
    if (remove) {
        if (user_.HasAny(key, text)) {
            user_.ForgetAll(key, text);
            notice_ = L"已刪除詞：" + text;
        } else {
            notice_ = L"「" + text + L"」不在個人詞庫";
        }
    } else if (len < 2) {
        notice_ = L"請選兩個字以上";
        return;
    } else if (user_.IsCustom(key, text)) {
        notice_ = L"「" + text + L"」已經在詞庫裡";
    } else {
        user_.AddCustom(key, text);
        notice_ = L"已加入詞庫：" + text;
        for (auto it = fixed_.begin(); it != fixed_.end();) {
            bool overlap = a < it->start + it->len && it->start < a + len;
            it = overlap ? fixed_.erase(it) : it + 1;
        }
        fixed_.push_back({a, len, text});
    }
    bestCache_.clear();
    Walk();
}

void Engine::RecordHistory() {
    if (cfg_.learn) {  // 送出的每個詞都計入個人用詞頻率
        std::vector<std::pair<std::wstring, std::wstring>> words;
        for (const auto& nd : path_)
            if (!SpanHasLiteral(nd.start, nd.len) && (int)CodePoints(nd.text).size() == nd.len)
                words.push_back({SpanKey(nd.start, nd.len), nd.text});
        user_.AddCounts(words);
        if (!words.empty()) bestCache_.clear();
    }
    if (!cfg_.rememberHistory) return;
    const int n = (int)readings_.size();
    int i = 0;
    while (i < n) {
        if (readings_[i].literal) { ++i; continue; }
        int j = i;
        while (j < n && !readings_[j].literal) ++j;
        const int len = j - i;
        const std::wstring text = SpanText(i, len);
        if ((int)CodePoints(text).size() == len) {  // 有詞庫找不到的注音就不記
            if (len >= 3) user_.AddHistory(SpanKey(i, len), text);
            if (len >= 7) user_.AddLongPhrase(text);
        }
        i = j;
    }
}

void Engine::UpdateHint() {
    hint_.clear();
    const int n = (int)readings_.size();
    if (!cfg_.longPhraseHint || !chinese_ || mode_ != Mode::Normal || candOpen_ || !syl_.Empty() || cursor_ != n || n < 2)
        return;
    const std::wstring typed = ConvertedText();
    int bestFreq = 0;
    for (const auto& l : user_.LongPhrases()) {
        if (l.freq > bestFreq && l.text.size() > typed.size() && l.text.compare(0, typed.size(), typed) == 0) {
            hint_ = l.text;
            bestFreq = l.freq;
        }
    }
}

std::wstring Engine::ConvertedText() const {
    std::wstring s;
    for (auto& t : perReading_) s += t;
    return s;
}

std::wstring Engine::Composition() const {
    std::wstring s;
    for (int i = 0; i < cursor_ && i < (int)perReading_.size(); ++i) s += perReading_[i];
    s += mode_ != Mode::Normal ? ModePrompt() : syl_.Display();
    for (int i = cursor_; i < (int)perReading_.size(); ++i) s += perReading_[i];
    return s;
}

int Engine::Caret() const {
    size_t c = 0;
    for (int i = 0; i < cursor_ && i < (int)perReading_.size(); ++i) c += perReading_[i].size();
    return int(c + (mode_ != Mode::Normal ? ModePrompt() : syl_.Display()).size());
}

bool Engine::Selection(int& start, int& end) const {
    if (selAnchor_ < 0 || selAnchor_ == cursor_) return false;
    const int a = std::min(selAnchor_, cursor_), b = std::max(selAnchor_, cursor_);
    start = end = 0;
    for (int i = 0; i < b && i < (int)perReading_.size(); ++i) {
        if (i < a) start += (int)perReading_[i].size();
        end += (int)perReading_[i].size();
    }
    return true;
}

std::wstring Engine::TakeCommit() {
    std::wstring s;
    s.swap(commit_);
    if (simplified_ && conv_.Loaded()) s = conv_.ToSimplified(s);
    return s;
}

void Engine::TypeThrough(wchar_t ch) { commit_ += fullWidth_ ? ToFullWidth(ch) : ch; }

std::wstring Engine::TakeNotice() {
    std::wstring s;
    s.swap(notice_);
    return s;
}

void Engine::CommitAll() {
    RecordHistory();
    commit_ += ConvertedText();
    Reset();
}

void Engine::Reset() {
    syl_.Clear();
    readings_.clear();
    fixed_.clear();
    path_.clear();
    perReading_.clear();
    cursor_ = 0;
    selAnchor_ = -1;
    mode_ = Mode::Normal;
    filter_.clear();
    symbolCat_ = -1;
    CloseCandidates();
    hint_.clear();
    if (bestCache_.size() > 20000) bestCache_.clear();
}

// ================================================================== 匯入：重播打字紀錄

int Engine::Replay(const std::vector<std::wstring>& syllables, const std::wstring& text) {
    Reset();
    for (const auto& s : syllables) readings_.push_back({s, false, L""});
    const int n = (int)readings_.size();
    cursor_ = n;
    Walk();
    const auto target = CodePoints(text);
    int learned = 0;
    if ((int)target.size() == n) {
        for (int guard = 0; guard < n; ++guard) {
            int p = -1;
            for (int i = 0; i < n; ++i)
                if (perReading_[i] != target[i]) { p = i; break; }
            if (p < 0) break;
            bool done = false;
            for (int len = std::min(4, n); len >= 1 && !done; --len) {
                for (int s = std::max(0, p - len + 1); s <= p && s + len <= n; ++s) {
                    std::wstring want;
                    for (int j = s; j < s + len; ++j) want += target[j];
                    std::vector<std::wstring> c;
                    CandidatesFor(SpanKey(s, len), c);
                    if (std::find(c.begin(), c.end(), want) == c.end()) continue;
                    LearnSelection(s, len, want);
                    for (auto it = fixed_.begin(); it != fixed_.end();) {
                        bool overlap = s < it->start + it->len && it->start < s + len;
                        it = overlap ? fixed_.erase(it) : it + 1;
                    }
                    fixed_.push_back({s, len, want});
                    Walk();
                    ++learned;
                    done = true;
                    break;
                }
            }
            if (!done) {  // 詞庫沒有這個字的這個讀音：直接固定，繼續比對後面
                for (auto it = fixed_.begin(); it != fixed_.end();) {
                    bool overlap = p < it->start + it->len && it->start < p + 1;
                    it = overlap ? fixed_.erase(it) : it + 1;
                }
                fixed_.push_back({p, 1, target[p]});
                Walk();
            }
        }
    }
    Reset();
    return learned;
}

}  // namespace rr
