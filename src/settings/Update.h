#pragma once
// 自動更新：從 GitHub 專案 liowoir/RuoRuoIME 的最新 Release 檢查新版、下載安裝檔、啟動安裝程式。
// 只在設定程式（RuoRuoSettings.exe）裡執行；輸入法 DLL 不碰網路。
#include <windows.h>

#include <string>

namespace rr::upd {

struct ReleaseInfo {
    std::wstring version;    // "1.8"（去掉 tag 前面的 v）
    std::wstring title;      // Release 名稱
    std::wstring notes;      // 更新說明
    std::wstring pageUrl;    // Release 網頁
    std::wstring assetName;  // RuoRuoIME-1.8.zip
    std::wstring assetUrl;
    std::wstring sha256;     // 小寫 hex
    long long size = 0;
};

// 比版本：a<b 回傳負數，相等 0，a>b 正數（"v1.10" > "1.9"）
int CompareVersions(const std::wstring& a, const std::wstring& b);

bool FetchLatest(ReleaseInfo& out, std::wstring& err);

// 有沒有比 current 新
inline bool IsNewer(const ReleaseInfo& r, const std::wstring& current) { return CompareVersions(r.version, current) > 0; }

// 下載安裝檔 → 檢查 SHA256 → 解壓縮，回傳解壓後的 install.ps1 路徑
// progress(已下載, 總數) 回傳 false 代表取消
using Progress = bool (*)(void* ctx, long long done, long long total);
bool DownloadAndExtract(const ReleaseInfo& r, const std::wstring& workDir, std::wstring& installScript,
                        std::wstring& err, Progress progress = nullptr, void* ctx = nullptr);

// 跳出「有新版」對話框；使用者選更新就下載並啟動安裝程式（會跳 UAC）。回傳 true = 安裝程式已啟動
bool ShowUpdateDialog(HWND owner, const ReleaseInfo& r, const std::wstring& userDir, bool allowSkip);

// RuoRuoSettings.exe --check-update：排程工作每天叫一次，有新版就在右下角通知
int RunBackgroundCheck(HINSTANCE inst, const std::wstring& userDir);

// RuoRuoSettings.exe --update-selftest <假裝的目前版本> <報告檔>：不跳任何視窗，跑完整個下載流程（不安裝）
int RunSelfTest(const std::wstring& pretendVersion, const std::wstring& reportPath);

}  // namespace rr::upd
