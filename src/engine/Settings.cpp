#include "Settings.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <string>

namespace rr {

namespace {

std::wstring ReadAll(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    char buf[8192];
    DWORD got = 0;
    std::string s;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0 && s.size() < 65536) s.append(buf, got);
    CloseHandle(h);
    if (s.size() >= 3 && s.compare(0, 3, "\xEF\xBB\xBF") == 0) s.erase(0, 3);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

}  // namespace

bool Settings::Load(const std::wstring& path) {
    std::wstring all = ReadAll(path);
    if (all.empty()) return false;
    size_t p = 0;
    while (p < all.size()) {
        size_t e = all.find(L'\n', p);
        std::wstring line = all.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p);
        p = e == std::wstring::npos ? all.size() : e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        size_t eq = line.find(L'=');
        if (line.empty() || line[0] == L'#' || eq == std::wstring::npos) continue;
        std::wstring k = line.substr(0, eq), v = line.substr(eq + 1);
        int n = _wtoi(v.c_str());
        bool b = n != 0;
        if (k == L"layout") layout = n == 1 ? Layout::Eten : Layout::Standard;
        else if (k == L"pageSize") pageSize = std::clamp(n, 3, 9);
        else if (k == L"candFontSize") candFontSize = std::clamp(n, 12, 40);
        else if (k == L"candVertical") candVertical = b;
        else if (k == L"darkTheme") darkTheme = b;
        else if (k == L"spaceOpensCandidates") spaceOpensCandidates = b;
        else if (k == L"autoBracket") autoBracket = b;
        else if (k == L"rememberHistory") rememberHistory = b;
        else if (k == L"longPhraseHint") longPhraseHint = b;
        else if (k == L"autoUpdate") autoUpdate = b;
        else if (k == L"maxReadings") maxReadings = std::clamp(n, 8, 60);
        else if (k == L"repairHotkey") {
            unsigned vk, mods;
            if (ParseHotkey(v, vk, mods)) repairHotkey = v;
        } else if (k == L"settingsHotkey") {
            unsigned vk, mods;
            if (ParseHotkey(v, vk, mods)) settingsHotkey = v;
        }
    }
    return true;
}

bool Settings::Save(const std::wstring& path) const {
    std::wstring s = L"# 若若輸入法設定（可用設定程式修改）\n";
    s += L"layout=" + std::to_wstring((int)layout) + L"\n";
    s += L"pageSize=" + std::to_wstring(pageSize) + L"\n";
    s += L"candFontSize=" + std::to_wstring(candFontSize) + L"\n";
    s += L"candVertical=" + std::to_wstring(candVertical ? 1 : 0) + L"\n";
    s += L"darkTheme=" + std::to_wstring(darkTheme ? 1 : 0) + L"\n";
    s += L"spaceOpensCandidates=" + std::to_wstring(spaceOpensCandidates ? 1 : 0) + L"\n";
    s += L"autoBracket=" + std::to_wstring(autoBracket ? 1 : 0) + L"\n";
    s += L"rememberHistory=" + std::to_wstring(rememberHistory ? 1 : 0) + L"\n";
    s += L"longPhraseHint=" + std::to_wstring(longPhraseHint ? 1 : 0) + L"\n";
    s += L"maxReadings=" + std::to_wstring(maxReadings) + L"\n";
    s += L"repairHotkey=" + repairHotkey + L"\n";
    s += L"settingsHotkey=" + settingsHotkey + L"\n";
    s += L"autoUpdate=" + std::to_wstring(autoUpdate ? 1 : 0) + L"\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), u.data(), n, nullptr, nullptr);
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(h);
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

namespace {

struct KeyName { unsigned vk; const wchar_t* name; };
const KeyName kKeyNames[] = {
    {VK_F1, L"F1"}, {VK_F2, L"F2"}, {VK_F3, L"F3"}, {VK_F4, L"F4"}, {VK_F5, L"F5"}, {VK_F6, L"F6"},
    {VK_F7, L"F7"}, {VK_F8, L"F8"}, {VK_F9, L"F9"}, {VK_F10, L"F10"}, {VK_F11, L"F11"}, {VK_F12, L"F12"},
    {VK_PAUSE, L"Pause"}, {VK_INSERT, L"Insert"}, {VK_HOME, L"Home"}, {VK_END, L"End"}, {VK_OEM_3, L"`"},
};

}  // namespace

bool ParseHotkey(const std::wstring& text, unsigned& vk, unsigned& mods) {
    vk = 0;
    mods = 0;
    size_t p = 0;
    while (p <= text.size()) {
        size_t q = text.find(L'+', p);
        if (q == p && q != std::wstring::npos) q = text.find(L'+', p + 1);  // 「+」本身當按鍵
        std::wstring part = text.substr(p, q == std::wstring::npos ? std::wstring::npos : q - p);
        p = q == std::wstring::npos ? text.size() + 1 : q + 1;
        if (part.empty()) continue;
        std::wstring up;
        for (wchar_t c : part) up += (wchar_t)towupper(c);
        if (up == L"CTRL" || up == L"CONTROL") mods |= MOD_CONTROL;
        else if (up == L"ALT") mods |= MOD_ALT;
        else if (up == L"SHIFT") mods |= MOD_SHIFT;
        else if (up.size() == 1 && ((up[0] >= L'A' && up[0] <= L'Z') || (up[0] >= L'0' && up[0] <= L'9'))) vk = up[0];
        else {
            for (const auto& k : kKeyNames) {
                std::wstring n;
                for (const wchar_t* c = k.name; *c; ++c) n += (wchar_t)towupper(*c);
                if (n == up) vk = k.vk;
            }
            if (!vk) return false;
        }
    }
    // 至少要 Ctrl 或 Alt，免得一般打字被吃掉；Ctrl+Shift 會切換鍵盤，不要單用
    return vk != 0 && (mods & (MOD_CONTROL | MOD_ALT)) && mods != (MOD_CONTROL | MOD_SHIFT);
}

std::wstring FormatHotkey(unsigned vk, unsigned mods) {
    std::wstring s;
    if (mods & MOD_CONTROL) s += L"Ctrl+";
    if (mods & MOD_ALT) s += L"Alt+";
    if (mods & MOD_SHIFT) s += L"Shift+";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return s + wchar_t(vk);
    for (const auto& k : kKeyNames)
        if (k.vk == vk) return s + k.name;
    return L"";
}

}  // namespace rr
