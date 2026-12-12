// 自動更新（見 Update.h）。
// 安全性：只接受 GitHub 上 liowoir/RuoRuoIME 的 Release 檔案，下載後比對 GitHub 提供的 SHA256，
// 安裝前一定先問使用者，安裝程式本身還會跳 UAC。
#include "Update.h"

#include <bcrypt.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <windowsx.h>

#include <atomic>
#include <filesystem>
#include <vector>

#include "../Version.h"
#include "../engine/Settings.h"
#include "../engine/UserFiles.h"

namespace fs = std::filesystem;

namespace rr::upd {
namespace {

const wchar_t kApiUrl[] = L"https://api.github.com/repos/liowoir/RuoRuoIME/releases/latest";
const wchar_t kDownloadPrefix[] = L"https://github.com/liowoir/RuoRuoIME/releases/download/";
const wchar_t kAppTitle[] = L"若若輸入法更新";

// ------------------------------------------------------------------ 小型 JSON 解析（只夠讀 GitHub API）

struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    std::wstring str;
    double num = 0;
    std::vector<Json> arr;
    std::vector<std::pair<std::wstring, Json>> obj;

    const Json* Get(const wchar_t* key) const {
        for (auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    std::wstring Text(const wchar_t* key) const {
        const Json* j = Get(key);
        return j && j->type == Str ? j->str : std::wstring();
    }
};

struct JsonParser {
    const std::wstring& s;
    size_t p = 0;
    int depth = 0;

    void Ws() {
        while (p < s.size() && (s[p] == L' ' || s[p] == L'\t' || s[p] == L'\r' || s[p] == L'\n')) ++p;
    }
    bool Lit(const wchar_t* t) {
        size_t n = wcslen(t);
        if (s.compare(p, n, t) != 0) return false;
        p += n;
        return true;
    }
    static int Hex(wchar_t c) {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return c - L'a' + 10;
        if (c >= L'A' && c <= L'F') return c - L'A' + 10;
        return -1;
    }
    bool String(std::wstring& out) {
        if (p >= s.size() || s[p] != L'"') return false;
        ++p;
        while (p < s.size()) {
            wchar_t c = s[p++];
            if (c == L'"') return true;
            if (c != L'\\') {
                out += c;
                continue;
            }
            if (p >= s.size()) return false;
            wchar_t e = s[p++];
            switch (e) {
                case L'"': out += L'"'; break;
                case L'\\': out += L'\\'; break;
                case L'/': out += L'/'; break;
                case L'b': out += L'\b'; break;
                case L'f': out += L'\f'; break;
                case L'n': out += L'\n'; break;
                case L'r': out += L'\r'; break;
                case L't': out += L'\t'; break;
                case L'u': {
                    // \uXXXX 是 UTF-16 碼元，代理對（中文以外的字、emoji）兩個接起來剛好就是 wchar_t 字串
                    if (p + 4 > s.size()) return false;
                    int v = 0;
                    for (int i = 0; i < 4; ++i) {
                        int h = Hex(s[p + i]);
                        if (h < 0) return false;
                        v = v * 16 + h;
                    }
                    p += 4;
                    out += (wchar_t)v;
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool Value(Json& v) {
        if (++depth > 64) return false;
        Ws();
        if (p >= s.size()) return false;
        bool ok = true;
        wchar_t c = s[p];
        if (c == L'{') {
            v.type = Json::Obj;
            ++p;
            Ws();
            if (p < s.size() && s[p] == L'}') {
                ++p;
            } else {
                for (;;) {
                    Ws();
                    std::wstring k;
                    if (!String(k)) { ok = false; break; }
                    Ws();
                    if (p >= s.size() || s[p] != L':') { ok = false; break; }
                    ++p;
                    Json child;
                    if (!Value(child)) { ok = false; break; }
                    v.obj.emplace_back(std::move(k), std::move(child));
                    Ws();
                    if (p < s.size() && s[p] == L',') { ++p; continue; }
                    if (p < s.size() && s[p] == L'}') { ++p; break; }
                    ok = false;
                    break;
                }
            }
        } else if (c == L'[') {
            v.type = Json::Arr;
            ++p;
            Ws();
            if (p < s.size() && s[p] == L']') {
                ++p;
            } else {
                for (;;) {
                    Json child;
                    if (!Value(child)) { ok = false; break; }
                    v.arr.push_back(std::move(child));
                    Ws();
                    if (p < s.size() && s[p] == L',') { ++p; continue; }
                    if (p < s.size() && s[p] == L']') { ++p; break; }
                    ok = false;
                    break;
                }
            }
        } else if (c == L'"') {
            v.type = Json::Str;
            ok = String(v.str);
        } else if (Lit(L"true")) {
            v.type = Json::Bool;
            v.num = 1;
        } else if (Lit(L"false")) {
            v.type = Json::Bool;
        } else if (Lit(L"null")) {
            v.type = Json::Null;
        } else {
            size_t start = p;
            while (p < s.size() && wcschr(L"+-0123456789.eE", s[p])) ++p;
            if (p == start) ok = false;
            v.type = Json::Num;
            v.num = _wtof(s.substr(start, p - start).c_str());
        }
        --depth;
        return ok;
    }
};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// ------------------------------------------------------------------ 網路

bool HttpGet(const std::wstring& url, const wchar_t* accept, std::string& body, std::wstring& err,
             Progress progress = nullptr, void* ctx = nullptr) {
    body.clear();
    URL_COMPONENTS uc{sizeof(uc)};
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        err = L"網址不正確：" + url;
        return false;
    }
    const std::wstring agent = L"RuoRuoIME/" RUORUO_VERSION;
    HINTERNET ses = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!ses) ses = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!ses) {
        err = L"無法使用網路功能。";
        return false;
    }
    WinHttpSetTimeouts(ses, 15000, 15000, 20000, 30000);
    bool ok = false;
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                        : nullptr;
    if (req) {
        std::wstring hdr = std::wstring(L"Accept: ") + accept;
        if (WinHttpSendRequest(req, hdr.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, len = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &status, &len, WINHTTP_NO_HEADER_INDEX);
            long long total = 0;
            wchar_t cl[32] = {};
            DWORD clLen = sizeof(cl);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl, &clLen,
                                    WINHTTP_NO_HEADER_INDEX))
                total = _wtoi64(cl);
            if (status != 200) {
                err = L"伺服器回應 " + std::to_wstring(status) + L"（" + std::wstring(host) + L"）";
            } else {
                ok = true;
                char buf[65536];
                for (;;) {
                    DWORD got = 0;
                    if (!WinHttpReadData(req, buf, sizeof(buf), &got)) {
                        err = L"下載中斷，錯誤 " + std::to_wstring(GetLastError());
                        ok = false;
                        break;
                    }
                    if (got == 0) break;
                    body.append(buf, got);
                    if (body.size() > 200u * 1024 * 1024) {
                        err = L"檔案太大，不像是若若輸入法的安裝檔。";
                        ok = false;
                        break;
                    }
                    if (progress && !progress(ctx, (long long)body.size(), total)) {
                        err = L"已取消下載。";
                        ok = false;
                        break;
                    }
                }
            }
        } else {
            err = L"連不上 " + std::wstring(host) + L"（錯誤 " + std::to_wstring(GetLastError()) + L"），請確認網路。";
        }
    } else {
        err = L"連不上 " + std::wstring(host) + L"。";
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

std::wstring Sha256Hex(const std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    std::wstring hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return hex;
    BCRYPT_HASH_HANDLE h = nullptr;
    unsigned char digest[32];
    if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        if (BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 &&
            BCryptFinishHash(h, digest, sizeof(digest), 0) == 0) {
            const wchar_t* d = L"0123456789abcdef";
            for (unsigned char b : digest) {
                hex += d[b >> 4];
                hex += d[b & 15];
            }
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

bool WriteBinary(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &w, nullptr) && w == data.size();
    CloseHandle(h);
    return ok;
}

// 用 Windows 內建的 PowerShell 解壓縮（zip 裡有中文檔名，內建工具處理最穩）
bool ExtractZip(const std::wstring& zip, const std::wstring& dest, std::wstring& err) {
    auto quote = [](const std::wstring& s) {
        std::wstring q = L"'";
        for (wchar_t c : s) {
            if (c == L'\'') q += L'\'';
            q += c;
        }
        return q + L"'";
    };
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"$ErrorActionPreference='Stop'; "
                       L"Expand-Archive -LiteralPath " + quote(zip) + L" -DestinationPath " + quote(dest) + L" -Force\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        err = L"無法啟動解壓縮（PowerShell）。";
        return false;
    }
    DWORD wait = WaitForSingleObject(pi.hProcess, 180000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (wait == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (wait != WAIT_OBJECT_0 || code != 0) {
        err = L"解壓縮失敗（代碼 " + std::to_wstring(code) + L"）。";
        return false;
    }
    return true;
}

std::wstring WorkDir() {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p)
        dir = std::wstring(p) + L"\\RuoRuoIME\\update";
    CoTaskMemFree(p);
    return dir;
}

std::wstring SkipFile(const std::wstring& userDir) { return userDir + L"\\update_skip.txt"; }

std::wstring Trim(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && iswspace(s[i])) ++i;
    return s.substr(i);
}

bool LaunchInstaller(const std::wstring& script, HWND owner, std::wstring& err) {
    // 已經在語言清單裡了，不用再改（-NoLanguageList），避免每次更新都重寫使用者的輸入法清單
    std::wstring params = L"-NoProfile -ExecutionPolicy Bypass -File \"" + script + L"\" -NoLanguageList";
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = L"powershell.exe";
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) return true;
    err = GetLastError() == ERROR_CANCELLED ? L"已取消安裝（沒有允許系統管理員權限）。"
                                            : L"無法啟動安裝程式，錯誤 " + std::to_wstring(GetLastError());
    return false;
}

// ------------------------------------------------------------------ 下載進度視窗

struct Job {
    ReleaseInfo rel;
    std::wstring workDir, script, err;
    std::atomic<bool> done{false}, ok{false}, cancel{false};
    std::atomic<long long> got{0}, total{0};
    HANDLE thread = nullptr;
};

bool JobProgress(void* ctx, long long done, long long total) {
    auto* j = static_cast<Job*>(ctx);
    j->got = done;
    j->total = total;
    return !j->cancel;
}

DWORD WINAPI JobThread(void* p) {
    auto* j = static_cast<Job*>(p);
    j->ok = DownloadAndExtract(j->rel, j->workDir, j->script, j->err, JobProgress, j);
    j->done = true;
    return 0;
}

HRESULT CALLBACK ProgressCallback(HWND w, UINT n, WPARAM wp, LPARAM, LONG_PTR ref) {
    auto* j = reinterpret_cast<Job*>(ref);
    if (n == TDN_CREATED) {
        SendMessageW(w, TDM_SET_PROGRESS_BAR_RANGE, 0, MAKELPARAM(0, 1000));
        j->thread = CreateThread(nullptr, 0, JobThread, j, 0, nullptr);
        if (!j->thread) {
            j->err = L"無法開始下載。";
            j->done = true;
        }
    } else if (n == TDN_TIMER) {
        long long got = j->got.load(), total = j->total.load() > 0 ? j->total.load() : j->rel.size;
        if (total > 0) SendMessageW(w, TDM_SET_PROGRESS_BAR_POS, (WPARAM)std::min<long long>(1000, got * 1000 / total), 0);
        std::wstring text = total > 0 && got >= total
                                ? std::wstring(L"下載完成，檢查檔案並解壓縮中…")
                                : L"下載中… " + std::to_wstring(got / 1024) + L" KB" +
                                      (total > 0 ? L" / " + std::to_wstring(total / 1024) + L" KB" : L"");
        SendMessageW(w, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)text.c_str());
        if (j->done) PostMessageW(w, TDM_CLICK_BUTTON, IDCANCEL, 0);
    } else if (n == TDN_BUTTON_CLICKED && wp == IDCANCEL && !j->done) {
        j->cancel = true;  // 等下載執行緒停下來再關
        return S_FALSE;
    }
    return S_OK;
}

HRESULT CALLBACK LinkCallback(HWND, UINT n, WPARAM, LPARAM lp, LONG_PTR) {
    if (n == TDN_HYPERLINK_CLICKED) ShellExecuteW(nullptr, L"open", reinterpret_cast<const wchar_t*>(lp), nullptr, nullptr, SW_SHOWNORMAL);
    return S_OK;
}

}  // namespace

// ================================================================== 公開函式

int CompareVersions(const std::wstring& a, const std::wstring& b) {
    auto parts = [](std::wstring s) {
        s = Trim(s);
        if (!s.empty() && (s[0] == L'v' || s[0] == L'V')) s.erase(0, 1);
        std::vector<long> v;
        size_t p = 0;
        while (p <= s.size()) {
            size_t e = s.find(L'.', p);
            if (e == std::wstring::npos) e = s.size();
            v.push_back(wcstol(s.substr(p, e - p).c_str(), nullptr, 10));
            p = e + 1;
        }
        while (!v.empty() && v.back() == 0) v.pop_back();
        return v;
    };
    auto x = parts(a), y = parts(b);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        long p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    return 0;
}

bool FetchLatest(ReleaseInfo& out, std::wstring& err) {
    out = {};
    std::string raw;
    if (!HttpGet(kApiUrl, L"application/vnd.github+json", raw, err)) return false;
    std::wstring text = Utf8ToWide(raw);
    Json root;
    JsonParser parser{text};
    if (!parser.Value(root) || root.type != Json::Obj) {
        err = L"GitHub 回傳的資料看不懂。";
        return false;
    }
    std::wstring tag = root.Text(L"tag_name");
    out.version = (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) ? tag.substr(1) : tag;
    out.title = root.Text(L"name");
    out.notes = root.Text(L"body");
    out.pageUrl = root.Text(L"html_url");
    if (const Json* assets = root.Get(L"assets"); assets && assets->type == Json::Arr) {
        for (const Json& a : assets->arr) {
            std::wstring name = a.Text(L"name");
            if (name.rfind(L"RuoRuoIME-", 0) != 0 || name.size() < 4 || Lower(name.substr(name.size() - 4)) != L".zip")
                continue;
            out.assetName = name;
            out.assetUrl = a.Text(L"browser_download_url");
            std::wstring digest = a.Text(L"digest");
            if (digest.rfind(L"sha256:", 0) == 0) out.sha256 = Lower(digest.substr(7));
            if (const Json* sz = a.Get(L"size"); sz && sz->type == Json::Num) out.size = (long long)sz->num;
            break;
        }
    }
    if (out.version.empty()) {
        err = L"GitHub 上還沒有發布任何版本。";
        return false;
    }
    if (out.assetUrl.empty()) {
        err = L"最新版 " + out.version + L" 沒有附安裝檔（RuoRuoIME-*.zip）。";
        return false;
    }
    return true;
}

bool DownloadAndExtract(const ReleaseInfo& r, const std::wstring& workDir, std::wstring& installScript,
                        std::wstring& err, Progress progress, void* ctx) {
    installScript.clear();
    if (r.assetUrl.rfind(kDownloadPrefix, 0) != 0) {
        err = L"安裝檔不是從若若輸入法的 GitHub 專案下載的，為了安全不使用：\n" + r.assetUrl;
        return false;
    }
    if (r.sha256.size() != 64) {
        err = L"GitHub 沒有提供這個安裝檔的檢查碼（SHA256），為了安全不自動安裝。";
        return false;
    }
    if (r.assetName.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos || r.assetName.find(L"..") != std::wstring::npos) {
        err = L"安裝檔名稱不正確。";
        return false;
    }
    std::error_code ec;
    fs::remove_all(workDir, ec);  // 清掉上次的下載
    fs::create_directories(workDir, ec);
    if (!fs::is_directory(workDir)) {
        err = L"無法建立暫存資料夾：" + workDir;
        return false;
    }
    std::string data;
    if (!HttpGet(r.assetUrl, L"application/octet-stream", data, err, progress, ctx)) return false;
    if (r.size > 0 && (long long)data.size() != r.size) {
        err = L"下載的檔案大小不對（" + std::to_wstring(data.size()) + L" / " + std::to_wstring(r.size) + L"），請稍後再試。";
        return false;
    }
    std::wstring hash = Sha256Hex(data);
    if (hash != r.sha256) {
        err = L"下載的檔案檢查碼不符，可能下載不完整或被竄改，已停止安裝。";
        return false;
    }
    std::wstring zip = workDir + L"\\" + r.assetName;
    if (!WriteBinary(zip, data)) {
        err = L"無法寫入 " + zip;
        return false;
    }
    std::wstring dest = workDir + L"\\files";
    if (!ExtractZip(zip, dest, err)) return false;
    // zip 裡有一層 RuoRuoIME-<版本> 資料夾
    if (fs::exists(dest + L"\\install.ps1")) installScript = dest + L"\\install.ps1";
    for (auto& e : fs::directory_iterator(dest, ec)) {
        if (!installScript.empty()) break;
        if (e.is_directory() && fs::exists(e.path() / L"install.ps1")) installScript = (e.path() / L"install.ps1").wstring();
    }
    if (installScript.empty()) {
        err = L"安裝檔裡找不到 install.ps1。";
        return false;
    }
    return true;
}

bool ShowUpdateDialog(HWND owner, const ReleaseInfo& r, const std::wstring& userDir, bool allowSkip) {
    enum { kUpdate = 1001, kLater = 1002, kSkip = 1003 };
    std::wstring main = L"若若輸入法有新版 " + r.version + L"（目前 " RUORUO_VERSION L"）";
    std::wstring content = L"按「立即更新」會從 GitHub 下載安裝檔，接著 Windows 會詢問是否允許安裝。\n"
                           L"更新時正在打字的程式不用關，裝好後新開的程式就會用新版。";
    std::wstring notes = Trim(r.notes);
    std::wstring footer = L"<a href=\"" + r.pageUrl + L"\">在 GitHub 查看這個版本</a>";
    std::wstring updateText = L"立即更新\n下載並安裝 " + r.version;
    std::wstring skipText = L"略過這個版本\n不再提醒 " + r.version + L"，有更新的版本時才通知";
    TASKDIALOG_BUTTON buttons[] = {
        {kUpdate, updateText.c_str()},
        {kLater, L"稍後再說"},
        {kSkip, skipText.c_str()},
    };

    TASKDIALOGCONFIG tc{sizeof(tc)};
    tc.hwndParent = owner;
    tc.hInstance = GetModuleHandleW(nullptr);
    tc.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ENABLE_HYPERLINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW |
                 (notes.empty() ? 0 : TDF_EXPANDED_BY_DEFAULT);
    tc.pszWindowTitle = kAppTitle;
    tc.pszMainIcon = TD_INFORMATION_ICON;
    tc.pszMainInstruction = main.c_str();
    tc.pszContent = content.c_str();
    tc.cButtons = allowSkip ? 3 : 2;
    tc.pButtons = buttons;
    tc.nDefaultButton = kUpdate;
    if (!notes.empty()) {
        tc.pszExpandedInformation = notes.c_str();
        tc.pszExpandedControlText = L"隱藏更新內容";
        tc.pszCollapsedControlText = L"顯示更新內容";
    }
    if (!r.pageUrl.empty()) tc.pszFooter = footer.c_str();
    tc.pfCallback = LinkCallback;
    int pressed = 0;
    if (FAILED(TaskDialogIndirect(&tc, &pressed, nullptr, nullptr))) return false;
    if (pressed == kSkip) {
        rr::WriteAll(SkipFile(userDir), r.version, false);
        return false;
    }
    if (pressed != kUpdate) return false;

    Job job;
    job.rel = r;
    job.workDir = WorkDir();
    TASKDIALOGCONFIG pc{sizeof(pc)};
    pc.hwndParent = owner;
    pc.hInstance = GetModuleHandleW(nullptr);
    pc.dwFlags = TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_POSITION_RELATIVE_TO_WINDOW;
    pc.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    pc.pszWindowTitle = kAppTitle;
    std::wstring pm = L"正在下載若若輸入法 " + r.version;
    pc.pszMainInstruction = pm.c_str();
    pc.pszContent = L"下載中…";
    pc.pfCallback = ProgressCallback;
    pc.lpCallbackData = reinterpret_cast<LONG_PTR>(&job);
    TaskDialogIndirect(&pc, nullptr, nullptr, nullptr);
    job.cancel = true;
    if (job.thread) {
        WaitForSingleObject(job.thread, INFINITE);
        CloseHandle(job.thread);
    }
    std::wstring err = job.err;
    if (job.ok && LaunchInstaller(job.script, owner, err)) return true;
    if (err.empty()) err = L"更新沒有完成。";
    std::wstring msg = err + L"\n\n也可以到 GitHub 手動下載安裝檔：\n" + r.pageUrl;
    MessageBoxW(owner, msg.c_str(), kAppTitle, MB_ICONWARNING);
    return false;
}

// ================================================================== 背景檢查（排程工作）

namespace {

constexpr UINT WM_TRAY = WM_APP + 10;
constexpr UINT kTrayId = 1;
constexpr UINT_PTR kQuitTimer = 1;
constexpr UINT kMenuOpen = 1, kMenuSkip = 2, kMenuClose = 3;

struct Notifier {
    ReleaseInfo rel;
    std::wstring userDir;
    HWND wnd = nullptr;
    UINT taskbarCreated = 0;
    bool busy = false;
};
Notifier* g_n = nullptr;

void AddTrayIcon(bool balloon) {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = g_n->wnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | (balloon ? NIF_INFO : 0);
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
    if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, IDI_INFORMATION);
    std::wstring tip = L"若若輸入法有新版 " + g_n->rel.version + L"（點一下查看）";
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    if (balloon) {
        std::wstring title = L"若若輸入法有新版 " + g_n->rel.version;
        wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
        wcsncpy_s(nid.szInfo, L"點這裡查看更新內容並安裝（目前 " RUORUO_VERSION L"）", _TRUNCATE);
        nid.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
        nid.hBalloonIcon = nid.hIcon;
    }
    Shell_NotifyIconW(NIM_ADD, &nid);
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

void RemoveTrayIcon() {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = g_n->wnd;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void OpenDialog() {
    if (g_n->busy) return;
    g_n->busy = true;
    RemoveTrayIcon();
    ShowUpdateDialog(nullptr, g_n->rel, g_n->userDir, true);
    DestroyWindow(g_n->wnd);  // 不管選什麼都結束；明天的排程會再檢查
}

LRESULT CALLBACK NotifierProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_n && msg == g_n->taskbarCreated && g_n->taskbarCreated) {
        if (!g_n->busy) AddTrayIcon(false);  // 檔案總管重開後把圖示放回去
        return 0;
    }
    switch (msg) {
        case WM_TRAY:
            switch (LOWORD(lp)) {
                case NIN_BALLOONUSERCLICK:
                case NIN_SELECT:
                case NIN_KEYSELECT:
                    OpenDialog();
                    break;
                case WM_CONTEXTMENU: {
                    HMENU m = CreatePopupMenu();
                    AppendMenuW(m, MF_STRING, kMenuOpen, L"查看並更新…");
                    AppendMenuW(m, MF_STRING, kMenuSkip, L"略過這個版本");
                    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(m, MF_STRING, kMenuClose, L"先不要（明天再提醒）");
                    SetForegroundWindow(w);
                    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, GET_X_LPARAM(wp),
                                              GET_Y_LPARAM(wp), 0, w, nullptr);
                    DestroyMenu(m);
                    if (cmd == kMenuOpen) {
                        OpenDialog();
                    } else if (cmd == kMenuSkip) {
                        rr::WriteAll(SkipFile(g_n->userDir), g_n->rel.version, false);
                        DestroyWindow(w);
                    } else if (cmd == kMenuClose) {
                        DestroyWindow(w);
                    }
                    break;
                }
            }
            return 0;
        case WM_TIMER:
            if (wp == kQuitTimer && !g_n->busy) DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            RemoveTrayIcon();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

// 全螢幕遊戲、簡報、勿擾模式時先不要通知，等使用者有空
bool UserIsAvailable() {
    QUERY_USER_NOTIFICATION_STATE st;
    if (FAILED(SHQueryUserNotificationState(&st))) return true;
    return st == QUNS_ACCEPTS_NOTIFICATIONS || st == QUNS_APP;
}

}  // namespace

int RunBackgroundCheck(HINSTANCE inst, const std::wstring& userDir) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"RuoRuoIME.UpdateCheck");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    rr::Settings cfg;
    cfg.Load(userDir + L"\\settings.ini");
    if (!cfg.autoUpdate) return 0;

    // 開機登入時網路可能還沒好，失敗就隔幾分鐘再試
    ReleaseInfo rel;
    std::wstring err;
    bool ok = false;
    for (int i = 0; i < 4 && !(ok = FetchLatest(rel, err)); ++i) Sleep(3 * 60 * 1000);
    if (!ok || !IsNewer(rel, RUORUO_VERSION)) {
        if (ok) {
            std::error_code ec;
            fs::remove_all(WorkDir(), ec);  // 已經是最新版，上次更新留下的暫存檔可以清掉
        }
        return 0;
    }
    if (Trim(rr::ReadUtf8(SkipFile(userDir))) == rel.version) return 0;

    for (int waited = 0; !UserIsAvailable(); waited += 5) {
        if (waited >= 12 * 60) return 0;  // 等了半天都在忙，明天再說
        Sleep(5 * 60 * 1000);
    }
    cfg = rr::Settings{};
    cfg.Load(userDir + L"\\settings.ini");  // 等待期間可能被關掉了
    if (!cfg.autoUpdate) return 0;

    Notifier n;
    n.rel = rel;
    n.userDir = userDir;
    g_n = &n;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = NotifierProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"RuoRuoUpdateNotifier";  // 不能叫 RuoRuoSettings，輸入法的「開啟設定」會找那個名字
    RegisterClassExW(&wc);
    n.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    n.wnd = CreateWindowExW(0, wc.lpszClassName, kAppTitle, 0, 0, 0, 0, 0, nullptr,
                            nullptr, inst, nullptr);
    if (!n.wnd) return 0;
    ChangeWindowMessageFilterEx(n.wnd, n.taskbarCreated, MSGFLT_ALLOW, nullptr);
    AddTrayIcon(true);
    SetTimer(n.wnd, kQuitTimer, 12 * 60 * 60 * 1000, nullptr);  // 一直沒理它就自己結束
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    g_n = nullptr;
    if (mutex) CloseHandle(mutex);
    return 0;
}

// ================================================================== 自我測試

int RunSelfTest(const std::wstring& pretendVersion, const std::wstring& reportPath) {
    std::wstring log = L"若若輸入法 自動更新自我測試（假裝目前版本 " + pretendVersion + L"）\n";
    int pass = 0, fail = 0;
    auto check = [&](bool cond, const std::wstring& what) {
        log += (cond ? L"  [通過] " : L"  [失敗] ") + what + L"\n";
        (cond ? pass : fail)++;
    };
    check(CompareVersions(L"1.10", L"1.9") > 0, L"1.10 > 1.9");
    check(CompareVersions(L"v1.8", L"1.8") == 0, L"v1.8 == 1.8");
    check(CompareVersions(L"1.8", L"1.8.0") == 0, L"1.8 == 1.8.0");
    check(CompareVersions(L"1.7", L"v1.8") < 0, L"1.7 < v1.8");
    check(CompareVersions(L"2.0", L"1.99") > 0, L"2.0 > 1.99");
    {
        std::wstring j = L"{\"a\":\"\\u82e5\\ud83d\\ude00\\n\",\"b\":[1,2,{\"c\":true}],\"d\":null}";
        Json v;
        JsonParser jp{j};
        bool ok = jp.Value(v);
        check(ok && v.Text(L"a") == std::wstring(L"若\xD83D\xDE00\n") && v.Get(L"b") && v.Get(L"b")->arr.size() == 3,
              L"JSON 解析（\\u 跳脫、代理對、陣列）");
    }
    ReleaseInfo rel;
    std::wstring err;
    bool fetched = FetchLatest(rel, err);
    check(fetched, L"讀取 GitHub 最新版" + (fetched ? L"：" + rel.version + L"，" + rel.assetName : L"：" + err));
    if (fetched) {
        log += L"    頁面 " + rel.pageUrl + L"\n    下載 " + rel.assetUrl + L"\n    SHA256 " + rel.sha256 + L"，" +
               std::to_wstring(rel.size) + L" bytes\n";
        check(rel.sha256.size() == 64, L"GitHub 有提供 SHA256");
        check(IsNewer(rel, pretendVersion), L"最新版比 " + pretendVersion + L" 新");
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring dir = std::wstring(tmp) + L"RuoRuoIME-update-selftest";
        std::wstring script;
        bool dl = DownloadAndExtract(rel, dir, script, err);
        check(dl, L"下載＋檢查碼＋解壓縮" + (dl ? L"：" + script : L"：" + err));
        if (dl) {
            fs::path base = fs::path(script).parent_path();
            check(fs::exists(base / L"out\\x64\\RuoRuoIME.dll") && fs::exists(base / L"out\\x86\\RuoRuoIME.dll") &&
                      fs::exists(base / L"out\\x64\\RuoRuoSettings.exe") && fs::exists(base / L"data\\ruoruo.dict"),
                  L"安裝檔內容完整（DLL、設定程式、詞庫）");
        }
        ReleaseInfo bad = rel;
        bad.sha256 = std::wstring(64, L'0');
        std::wstring s2, e2;
        check(!DownloadAndExtract(bad, dir, s2, e2) && e2.find(L"檢查碼") != std::wstring::npos, L"檢查碼不符時拒絕：" + e2);
        bad = rel;
        bad.assetUrl = L"https://example.com/RuoRuoIME-9.9.zip";
        check(!DownloadAndExtract(bad, dir, s2, e2), L"不是本專案的網址時拒絕");
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    log += L"\n" + std::to_wstring(pass) + L" 通過，" + std::to_wstring(fail) + L" 失敗\n";
    rr::WriteAll(reportPath, log, true);
    return fail == 0 ? 0 : 1;
}

}  // namespace rr::upd
