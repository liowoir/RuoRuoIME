#pragma once
// 使用者設定：%APPDATA%\RuoRuoIME\settings.ini（UTF-8，key=value）。
// 輸入法 DLL 與設定程式共用這份程式碼。
#include <string>

namespace rr {

enum class Layout { Standard = 0, Eten = 1 };

struct Settings {
    Layout layout = Layout::Standard;
    int maxReadings = 24;          // 超過就自動送出最前面的詞
    int pageSize = 9;
    int candFontSize = 20;         // 候選字字級（pt，96 DPI 時的像素）
    bool candVertical = true;      // 直式候選窗
    bool darkTheme = true;
    bool spaceOpensCandidates = true;  // 組字中按空白：開候選（false：輸入空白）
    bool autoBracket = true;       // 自動補右括弧
    bool rememberHistory = true;   // 記錄打過的句子（記憶快打、長句聯想）
    bool longPhraseHint = true;    // 長句聯想提示
    bool moveCursorAfterSelect = true;
    bool learn = true;
    std::wstring repairHotkey = L"Ctrl+Alt+R";  // 修復快捷鍵（重新整理輸入法狀態）
    std::wstring settingsHotkey = L"Ctrl+Alt+S";  // 開啟設定程式
    bool autoUpdate = true;        // 每天到 GitHub 檢查新版（設定程式的排程工作在用）

    bool Load(const std::wstring& path);
    bool Save(const std::wstring& path) const;
};

// 快捷鍵字串（例如 "Ctrl+Alt+R"）與虛擬鍵碼互轉；mods 用 MOD_CONTROL / MOD_ALT / MOD_SHIFT
bool ParseHotkey(const std::wstring& text, unsigned& vk, unsigned& mods);
std::wstring FormatHotkey(unsigned vk, unsigned mods);

}  // namespace rr
