#include "UserFiles.h"

namespace rr {

// ------------------------------------------------------------------ 檔案

std::wstring ReadUtf8(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER sz{};
    std::string bytes;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 64 * 1024 * 1024) {
        bytes.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        if (!ReadFile(h, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(h);
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB &&
        (unsigned char)bytes[2] == 0xBF)
        bytes.erase(0, 3);
    if (bytes.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), w.data(), n);
    return w;
}

static std::string ToUtf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

bool WriteAll(const std::wstring& path, const std::wstring& text, bool bom) {
    std::string bytes = (bom ? std::string("\xEF\xBB\xBF") : std::string()) + ToUtf8(text);
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &w, nullptr);
    CloseHandle(h);
    if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

bool AppendLine(const std::wstring& path, const std::wstring& line) {
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string s = ToUtf8(line + L"\n");
    DWORD w = 0;
    BOOL ok = WriteFile(h, s.data(), (DWORD)s.size(), &w, nullptr);
    CloseHandle(h);
    return ok != FALSE;
}

FILETIME LastWrite(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return {};
    return d.ftLastWriteTime;
}

bool SameTime(const FILETIME& a, const FILETIME& b) {
    return a.dwLowDateTime == b.dwLowDateTime && a.dwHighDateTime == b.dwHighDateTime;
}

// ------------------------------------------------------------------ 字串

std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t p = 0;
    while (true) {
        size_t q = s.find(sep, p);
        out.push_back(s.substr(p, q == std::wstring::npos ? std::wstring::npos : q - p));
        if (q == std::wstring::npos) break;
        p = q + 1;
    }
    return out;
}

std::vector<std::wstring> Lines(const std::wstring& all) {
    std::vector<std::wstring> out = Split(all, L'\n');
    for (auto& l : out)
        if (!l.empty() && l.back() == L'\r') l.pop_back();
    return out;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n\x3000"), b = s.find_last_not_of(L" \t\r\n\x3000");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

std::vector<std::wstring> CodePointList(const std::wstring& s) {
    std::vector<std::wstring> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (IS_HIGH_SURROGATE(s[i]) && i + 1 < s.size()) {
            out.push_back(s.substr(i, 2));
            ++i;
        } else {
            out.push_back(s.substr(i, 1));
        }
    }
    return out;
}

std::wstring Escape(const std::wstring& s) {
    // 先處理反斜線，Unescape 才能還原
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L'\\') out += L"\\\\";
        else if (c == L'\r') { out += L"\\n"; if (i + 1 < s.size() && s[i + 1] == L'\n') ++i; }
        else if (c == L'\n') out += L"\\n";
        else if (c == L'\t') out += L"\\t";
        else out += c;
    }
    return out;
}

std::wstring Unescape(const std::wstring& s) {
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            wchar_t c = s[i + 1];
            if (c == L'n') { out += L"\r\n"; ++i; continue; }
            if (c == L't') { out += L'\t'; ++i; continue; }
            if (c == L'\\') { out += L'\\'; ++i; continue; }
        }
        out += s[i];
    }
    return out;
}

// ------------------------------------------------------------------ 自訂詞

bool ParseCustomLine(const std::wstring& raw, std::wstring& text, std::wstring& key) {
    std::wstring line = Trim(raw);
    if (line.empty() || line[0] == L'#') return false;
    std::vector<std::wstring> tok;
    for (auto& p : Split(line, L' '))
        if (!Trim(p).empty()) tok.push_back(Trim(p));
    if (tok.size() < 2) return false;
    text = tok[0];
    key.clear();
    for (size_t i = 1; i < tok.size(); ++i) key += (i > 1 ? L"-" : L"") + tok[i];
    return true;
}

std::vector<PhraseItem> ParseCustomPhrases(const std::wstring& all) {
    std::vector<PhraseItem> out;
    for (const auto& line : Lines(all)) {
        PhraseItem p;
        if (ParseCustomLine(line, p.text, p.key)) out.push_back(std::move(p));
    }
    return out;
}

std::wstring FormatCustomPhrases(const std::vector<PhraseItem>& items) {
    std::wstring s = L"# 若若輸入法自訂詞：每行「詞 注音 注音 …」，一聲不用標，存檔後立即生效\n";
    for (const auto& p : items) {
        std::wstring readings = p.key;
        for (auto& c : readings)
            if (c == L'-') c = L' ';
        s += p.text + L" " + readings + L"\n";
    }
    return s;
}

// ------------------------------------------------------------------ 文字範本

std::vector<TemplateItem> ParseTemplates(const std::wstring& all) {
    std::vector<TemplateItem> out;
    for (const auto& line : Lines(all)) {
        if (line.empty() || line[0] == L'#') continue;
        auto f = Split(line, L'\t');
        if (f.size() >= 3 && !f[0].empty()) out.push_back({f[0], f[1], Unescape(f[2])});
        else if (f.size() == 2 && !f[0].empty()) out.push_back({f[0], f[0], Unescape(f[1])});
    }
    return out;
}

std::wstring FormatTemplates(const std::vector<TemplateItem>& items) {
    std::wstring s =
        L"# 若若輸入法文字範本：每行「代碼<Tab>標題<Tab>內容」，內容裡的 \\n 代表換行\n"
        L"# 打字時按 ` 開啟，輸入代碼篩選\n";
    auto clean = [](std::wstring t) {  // 代碼與標題不能有 Tab 或換行
        for (auto& c : t)
            if (c == L'\t' || c == L'\r' || c == L'\n') c = L' ';
        return t;
    };
    for (const auto& t : items) s += clean(t.code) + L"\t" + clean(t.title) + L"\t" + Escape(t.text) + L"\n";
    return s;
}

// ------------------------------------------------------------------ 符號表

std::vector<SymbolCategory> ParseSymbols(const std::wstring& all) {
    std::vector<SymbolCategory> out;
    for (const auto& line : Lines(all)) {
        if (line.empty() || line[0] == L'#') continue;
        auto f = Split(line, L'\t');
        if (f.size() < 2) continue;
        SymbolCategory cat{f[0], {}};
        for (size_t i = 1; i < f.size(); ++i)
            if (!f[i].empty()) cat.symbols.push_back(f[i]);
        if (!cat.symbols.empty()) out.push_back(std::move(cat));
    }
    return out;
}

std::wstring FormatSymbols(const std::vector<SymbolCategory>& cats) {
    std::wstring s = L"# 若若輸入法符號表：每行「分類<Tab>符號<Tab>符號…」，存檔後立即生效\n";
    for (const auto& c : cats) {
        if (c.symbols.empty()) continue;
        s += c.name;
        for (const auto& x : c.symbols) s += L"\t" + x;
        s += L"\n";
    }
    return s;
}

std::vector<SymbolCategory> DefaultSymbols() {
    auto chars = [](const wchar_t* s) { return CodePointList(s); };
    return {
        {L"標點", chars(L"，、。．‧；：？！︰…‥﹐﹒˙·‘’“”〝〞‵′〃～＄％＠＆＃＊＿－／＼｜")},
        {L"括號", chars(L"（）「」『』【】《》〈〉［］｛｝〔〕︵︶︷︸︹︺︻︼︽︾︿﹀﹁﹂﹃﹄")},
        {L"箭頭", chars(L"←↑→↓↖↗↘↙↔↕⇐⇒⇔⇑⇓➔➜➤")},
        {L"數學", chars(L"＋－×÷±＝≠≒≡≦≧＜＞∞√∵∴∫∮∑∏∩∪⊥∠∟⊿㏒㏑‰")},
        {L"單位", chars(L"℃℉°㎎㎏㎜㎝㎞㎡㏄㎖㎘￠￡￥€＄")},
        {L"圖形", chars(L"★☆●○◎◇◆□■△▲▽▼♀♂♠♥♣♦♤♡♧♢※〒♪♫☀☁☂☺☻✓✔✗✘")},
        {L"編號", chars(L"①②③④⑤⑥⑦⑧⑨⑩⑪⑫⑬⑭⑮ⅠⅡⅢⅣⅤⅥⅦⅧⅨⅩ⑴⑵⑶⑷⑸⑹⑺⑻⑼⑽㈠㈡㈢㈣㈤㈥㈦㈧㈨㈩")},
        {L"希臘", chars(L"ΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩαβγδεζηθικλμνξοπρστυφχψω")},
        {L"注音", chars(L"ㄅㄆㄇㄈㄉㄊㄋㄌㄍㄎㄏㄐㄑㄒㄓㄔㄕㄖㄗㄘㄙㄧㄨㄩㄚㄛㄜㄝㄞㄟㄠㄡㄢㄣㄤㄥㄦ˙ˊˇˋ")},
        {L"日文", chars(L"あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわをんー")},
        {L"表情", {L"^_^", L"^^", L"XD", L"Orz", L"QQ", L"(´・ω・`)", L"(｀・ω・´)", L"(*´∀`)~♥", L"(ﾟ∀ﾟ)",
                   L"Σ(ﾟдﾟ)", L"╮(╯▽╰)╭", L"(╯°□°）╯︵ ┻━┻", L"ヽ(✿ﾟ▽ﾟ)ノ", L"(｡ŏ_ŏ)", L"(/≧▽≦)/", L"( ˘•ω•˘ )"}},
    };
}

}  // namespace rr
