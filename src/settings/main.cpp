// 若若輸入法設定程式：一般設定、文字範本、符號表、自訂詞、學習紀錄。
// 檔案格式都透過 engine/UserFiles 讀寫，跟輸入法本體一致；存檔後輸入法下次打字時自動套用。
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <string>
#include <vector>

#include "../Version.h"
#include "../engine/Settings.h"
#include "../engine/UserFiles.h"
#include "../engine/UserModel.h"
#include "Update.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

enum Id {
    kTab = 100,
    // 一般
    kLayout = 110, kFontSize, kVertical, kTheme, kPageSize, kSpace, kAutoBracket, kHistory, kLongHint, kRepairKey, kSettingsKey, kAutoUpdate, kCheckUpdate,
    // 文字範本
    kTplList = 200, kTplCode, kTplTitle, kTplText, kTplAdd, kTplUpdate, kTplDelete, kTplUp, kTplDown, kTplNew,
    // 符號表
    kSymCats = 300, kSymName, kSymItems, kSymAddCat, kSymDelCat, kSymUp, kSymDown, kSymApply, kSymDefault,
    kSymClearRecent,
    // 自訂詞
    kPhrSearch = 400, kPhrList, kPhrText, kPhrKey, kPhrAdd, kPhrUpdate, kPhrDelete, kPhrCount,
    // 學習紀錄
    kLrnStats = 500, kLrnClearLearned, kLrnClearLm, kLrnClearHistory, kLrnFolder, kLrnRefresh,
    // 說明
    kAboutFolder = 600,
    kSave = 900, kClose,
};

const int kFontSizes[] = {14, 16, 18, 20, 22, 24, 28, 32};
const wchar_t* kTabNames[] = {L"一般設定", L"文字範本", L"符號表", L"自訂詞", L"學習紀錄", L"說明"};
constexpr int kPages = 6;

HWND g_main = nullptr;
std::wstring g_dir;
rr::Settings g_cfg;
HFONT g_font = nullptr, g_bold = nullptr;
int g_dpi = 96;
std::vector<HWND> g_page[kPages];
int g_curPage = 0;

// 編輯中的資料與載入時的檔案時間（存檔前用來檢查有沒有被輸入法或記事本改過）
std::vector<rr::TemplateItem> g_tpl;
std::vector<rr::SymbolCategory> g_sym;
std::vector<rr::PhraseItem> g_phr;
FILETIME g_tplTime{}, g_symTime{}, g_phrTime{};
bool g_tplDirty = false, g_symDirty = false, g_phrDirty = false;
int g_symSel = -1;          // 正在編輯的分類
bool g_symEditDirty = false;  // 右邊編輯區有沒有改過
std::vector<int> g_phrView;  // 自訂詞清單目前顯示的索引（搜尋過濾後）

int S(int v) { return MulDiv(v, g_dpi, 96); }
std::wstring PathOf(const wchar_t* name) { return g_dir + L"\\" + name; }

std::wstring UserDir() {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p) dir = std::wstring(p) + L"\\RuoRuoIME";
    CoTaskMemFree(p);
    return dir;
}

// 跟分頁內容區同色，文字標籤和核取方塊才不會有白底
HBRUSH PanelBrush() {
    static HBRUSH b = CreateSolidBrush(RGB(249, 249, 249));
    return b;
}

// ------------------------------------------------------------------ 控制項小工具

HWND Make(int page, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id = 0,
          DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | style, S(x), S(y), S(w), S(h), g_main, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    if (page >= 0) g_page[page].push_back(c);
    else ShowWindow(c, SW_SHOW);
    return c;
}

HWND Label(int page, const wchar_t* text, int x, int y, int w, int h = 22) {
    return Make(page, WC_STATICW, text, SS_LEFT, x, y, w, h);
}

HWND Button(int page, const wchar_t* text, int x, int y, int w, int id, int h = 30) {
    return Make(page, WC_BUTTONW, text, BS_PUSHBUTTON | WS_TABSTOP, x, y, w, h, id);
}

HWND Edit(int page, int id, int x, int y, int w, int h, DWORD extra = 0) {
    return Make(page, WC_EDITW, L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | extra, x, y, w, h, id);
}

HWND Combo(int page, int id, int x, int y, int w, std::initializer_list<const wchar_t*> items, int sel) {
    HWND c = Make(page, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, x, y, w, 220, id);
    for (auto* s : items) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(c, CB_SETCURSEL, sel, 0);
    return c;
}

void Check(int page, int id, int x, int y, int w, const wchar_t* text, bool on) {
    HWND c = Make(page, WC_BUTTONW, text, BS_AUTOCHECKBOX | WS_TABSTOP, x, y, w, 24, id);
    SendMessageW(c, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

HWND ListView(int page, int id, int x, int y, int w, int h, std::initializer_list<std::pair<const wchar_t*, int>> cols) {
    HWND lv = Make(page, WC_LISTVIEWW, L"", WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                   x, y, w, h, id);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
    int i = 0;
    for (auto& c : cols) {
        LVCOLUMNW col{LVCF_TEXT | LVCF_WIDTH};
        col.pszText = const_cast<wchar_t*>(c.first);
        col.cx = S(c.second);
        ListView_InsertColumn(lv, i++, &col);
    }
    return lv;
}

HWND Item(int id) { return GetDlgItem(g_main, id); }
int Sel(int id) { return (int)SendMessageW(Item(id), CB_GETCURSEL, 0, 0); }
bool Checked(int id) { return SendMessageW(Item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }

std::wstring GetText(int id) {
    HWND h = Item(id);
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, s.data(), n + 1);
    s.resize(n);
    return s;
}

void SetText(int id, const std::wstring& s) { SetWindowTextW(Item(id), s.c_str()); }

void LvSet(HWND lv, int row, int col, const std::wstring& text) {
    std::wstring t = text;
    std::replace(t.begin(), t.end(), L'\r', L' ');
    std::replace(t.begin(), t.end(), L'\n', L' ');
    if (col == 0) {
        LVITEMW it{LVIF_TEXT};
        it.iItem = row;
        it.pszText = t.data();
        ListView_InsertItem(lv, &it);
    } else {
        ListView_SetItemText(lv, row, col, t.data());
    }
}

int LvSelected(int id) { return ListView_GetNextItem(Item(id), -1, LVNI_SELECTED); }

// 改既有那一列的文字（LvSet 的第 0 欄是插入新列）
void LvReplace(HWND lv, int row, int col, const std::wstring& text) {
    std::wstring t = text;
    std::replace(t.begin(), t.end(), L'\r', L' ');
    std::replace(t.begin(), t.end(), L'\n', L' ');
    ListView_SetItemText(lv, row, col, t.data());
}

void LvSelect(int id, int row) {
    HWND lv = Item(id);
    ListView_SetItemState(lv, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (row >= 0) {
        ListView_SetItemState(lv, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(lv, row, FALSE);
    }
}

bool Ask(const wchar_t* text, UINT flags = MB_YESNO | MB_ICONQUESTION) {
    return MessageBoxW(g_main, text, L"若若輸入法設定", flags) == IDYES;
}

// 清單切換選取的通知裡不能直接跳對話框（滑鼠還在清單上），先記下來，稍後再顯示
bool g_deferWarn = false;
std::wstring g_deferredWarn;
constexpr UINT WM_APP_WARN = WM_APP + 1;
constexpr UINT WM_APP_RESTORE = WM_APP + 2;  // wParam = 清單 id
bool g_tplHold = false, g_phrHold = false;   // 修改套用失敗，等著把選取放回去

std::wstring* g_testWarnings = nullptr;  // --selftest：警告記下來，不跳對話框

void Warn(const std::wstring& text) {
    if (g_testWarnings) {
        *g_testWarnings += L"    警告：" + text + L"\n";
        return;
    }
    if (g_deferWarn) {
        g_deferredWarn = text;
        return;
    }
    MessageBoxW(g_main, text.c_str(), L"若若輸入法設定", MB_ICONWARNING);
}

// ------------------------------------------------------------------ 讀檔

void LoadTemplates() {
    g_tpl = rr::ParseTemplates(rr::ReadUtf8(PathOf(L"templates.txt")));
    g_tplTime = rr::LastWrite(PathOf(L"templates.txt"));
    g_tplDirty = false;
}

void LoadSymbols() {
    g_sym = rr::ParseSymbols(rr::ReadUtf8(PathOf(L"symbols.txt")));
    if (g_sym.empty()) g_sym = rr::DefaultSymbols();
    g_symTime = rr::LastWrite(PathOf(L"symbols.txt"));
    g_symDirty = false;
    g_symSel = -1;
    g_symEditDirty = false;
}

void LoadPhrases() {
    g_phr = rr::ParseCustomPhrases(rr::ReadUtf8(PathOf(L"user_phrases.txt")));
    g_phrTime = rr::LastWrite(PathOf(L"user_phrases.txt"));
    g_phrDirty = false;
}

// ================================================================== 一般設定

void BuildGeneral() {
    const int P = 0, lx = 30, cx = 190, cw = 220;
    int y = 60;
    auto row = [&](const wchar_t* label) { Label(P, label, lx, y + 4, 150); };
    row(L"鍵盤排列");
    Combo(P, kLayout, cx, y, cw, {L"標準（大千）", L"倚天"}, g_cfg.layout == rr::Layout::Eten ? 1 : 0);
    y += 36;
    row(L"候選字大小");
    int fs = 3;
    for (int i = 0; i < (int)(sizeof(kFontSizes) / sizeof(int)); ++i)
        if (kFontSizes[i] == g_cfg.candFontSize) fs = i;
    Combo(P, kFontSize, cx, y, cw, {L"14", L"16", L"18", L"20（預設）", L"22", L"24", L"28", L"32"}, fs);
    y += 36;
    row(L"候選字排列");
    Combo(P, kVertical, cx, y, cw, {L"直式", L"橫式"}, g_cfg.candVertical ? 0 : 1);
    y += 36;
    row(L"主題");
    Combo(P, kTheme, cx, y, cw, {L"深色", L"淺色"}, g_cfg.darkTheme ? 0 : 1);
    y += 36;
    row(L"每頁候選數");
    Combo(P, kPageSize, cx, y, cw, {L"5", L"6", L"7", L"8", L"9"}, std::max(0, g_cfg.pageSize - 5));
    y += 36;
    row(L"打字中按空白鍵");
    Combo(P, kSpace, cx, y, cw, {L"開啟候選字", L"輸入空白"}, g_cfg.spaceOpensCandidates ? 0 : 1);
    y += 36;
    auto hotkeyRow = [&](const wchar_t* label, int id, const std::wstring& value, const wchar_t* note) {
        row(label);
        HWND hk = Make(P, HOTKEY_CLASSW, L"", WS_BORDER | WS_TABSTOP, cx, y, cw, 26, id);
        unsigned vk = 0, mods = 0;
        if (rr::ParseHotkey(value, vk, mods)) {
            BYTE hm = ((mods & MOD_CONTROL) ? HOTKEYF_CONTROL : 0) | ((mods & MOD_ALT) ? HOTKEYF_ALT : 0) |
                      ((mods & MOD_SHIFT) ? HOTKEYF_SHIFT : 0);
            SendMessageW(hk, HKM_SETHOTKEY, MAKEWORD(vk, hm), 0);
        }
        Label(P, note, cx + cw + 15, y - 4, 330, 44);
        y += 50;
    };
    hotkeyRow(L"修復快捷鍵", kRepairKey, g_cfg.repairHotkey,
              L"輸入法沒反應時按這組鍵，會重設輸入法狀態。\n要包含 Ctrl 或 Alt；改了之後新開的程式才會生效。");
    hotkeyRow(L"開啟設定快捷鍵", kSettingsKey, g_cfg.settingsHotkey,
              L"打字時按這組鍵就會開這個設定視窗。\n也可以在工作列的「中/英」按右鍵開啟。");
    Check(P, kAutoBracket, lx, y, 500, L"自動補右括弧（打「（」時自動補上「）」）", g_cfg.autoBracket);
    y += 30;
    Check(P, kHistory, lx, y, 500, L"記錄打過的句子（記憶快打、長句聯想要用）", g_cfg.rememberHistory);
    y += 30;
    Check(P, kLongHint, lx, y, 500, L"打字時顯示長句聯想提示", g_cfg.longPhraseHint);
    y += 30;
    Check(P, kAutoUpdate, lx, y, 500, L"自動檢查更新（每天到 GitHub 看一次，有新版會在右下角通知）", g_cfg.autoUpdate);
    Button(P, L"立即檢查更新", 560, y - 3, 150, kCheckUpdate);
}

bool CollectGeneral() {
    g_cfg.layout = Sel(kLayout) == 1 ? rr::Layout::Eten : rr::Layout::Standard;
    g_cfg.candFontSize = kFontSizes[std::max(0, Sel(kFontSize))];
    g_cfg.candVertical = Sel(kVertical) == 0;
    g_cfg.darkTheme = Sel(kTheme) == 0;
    g_cfg.pageSize = 5 + std::max(0, Sel(kPageSize));
    g_cfg.spaceOpensCandidates = Sel(kSpace) == 0;
    g_cfg.autoBracket = Checked(kAutoBracket);
    g_cfg.rememberHistory = Checked(kHistory);
    g_cfg.longPhraseHint = Checked(kLongHint);
    g_cfg.autoUpdate = Checked(kAutoUpdate);
    auto readHotkey = [](int id, const wchar_t* name, std::wstring& out) {
        WORD hk = (WORD)SendMessageW(Item(id), HKM_GETHOTKEY, 0, 0);
        BYTE hm = HIBYTE(hk);
        unsigned mods = ((hm & HOTKEYF_CONTROL) ? MOD_CONTROL : 0) | ((hm & HOTKEYF_ALT) ? MOD_ALT : 0) |
                        ((hm & HOTKEYF_SHIFT) ? MOD_SHIFT : 0);
        std::wstring text = rr::FormatHotkey(LOBYTE(hk), mods);
        unsigned v2, m2;
        if (text.empty() || !rr::ParseHotkey(text, v2, m2)) {
            Warn(std::wstring(name) +
                 L"要包含 Ctrl 或 Alt，而且不能只用 Ctrl+Shift。\n可以用的按鍵：英文字母、數字、F1~F12。");
            TabCtrl_SetCurSel(Item(kTab), 0);
            return false;
        }
        out = text;
        return true;
    };
    std::wstring repair, settings;
    if (!readHotkey(kRepairKey, L"修復快捷鍵", repair) || !readHotkey(kSettingsKey, L"開啟設定快捷鍵", settings))
        return false;
    if (repair == settings) {
        Warn(L"修復快捷鍵和開啟設定快捷鍵不能一樣。");
        TabCtrl_SetCurSel(Item(kTab), 0);
        return false;
    }
    g_cfg.repairHotkey = repair;
    g_cfg.settingsHotkey = settings;
    return true;
}

// ================================================================== 文字範本

// 右邊欄位正在編輯哪一筆（-1 = 新的），以及載入時的內容；跟現在不同就代表有修改還沒套用
int g_tplEditIdx = -1;
std::wstring g_tplBase[3];
bool g_tplLoading = false;  // 程式自己重建清單時，不要觸發「切換前先套用」

void TplFields(std::wstring (&f)[3]) {
    f[0] = GetText(kTplCode);
    f[1] = GetText(kTplTitle);
    f[2] = GetText(kTplText);
}

void SetTplBase(int idx) {
    g_tplEditIdx = idx;
    TplFields(g_tplBase);
}

bool TplFieldsChanged() {
    std::wstring f[3];
    TplFields(f);
    if (g_tplEditIdx < 0) return !rr::Trim(f[0]).empty() || !rr::Trim(f[1]).empty() || !rr::Trim(f[2]).empty();
    return f[0] != g_tplBase[0] || f[1] != g_tplBase[1] || f[2] != g_tplBase[2];
}

void ClearTemplateFields() {
    SetText(kTplCode, L"");
    SetText(kTplTitle, L"");
    SetText(kTplText, L"");
    SetTplBase(-1);
}

void RefreshTemplates(int select) {
    g_tplLoading = true;
    HWND lv = Item(kTplList);
    ListView_DeleteAllItems(lv);
    for (int i = 0; i < (int)g_tpl.size(); ++i) {
        LvSet(lv, i, 0, g_tpl[i].code);
        LvSet(lv, i, 1, g_tpl[i].title);
        LvSet(lv, i, 2, g_tpl[i].text.substr(0, 60));
    }
    LvSelect(kTplList, select);
    g_tplLoading = false;
    if (select < 0) ClearTemplateFields();
}

void BuildTemplates() {
    const int P = 1;
    Label(P, L"打字時按 `（Esc 下面那顆）開啟範本清單，輸入代碼篩選，Enter 或空白鍵送出。", 30, 58, 740);
    ListView(P, kTplList, 30, 86, 420, 420, {{L"代碼", 80}, {L"標題", 120}, {L"內容", 200}});
    int x = 470;
    Label(P, L"代碼（英文或數字）", x, 86, 300);
    Edit(P, kTplCode, x, 110, 300, 26);
    Label(P, L"標題（顯示在清單上，可留空）", x, 144, 300);
    Edit(P, kTplTitle, x, 168, 300, 26);
    Label(P, L"內容（可以換行）", x, 202, 300);
    Edit(P, kTplText, x, 226, 300, 180, ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL);
    Button(P, L"新增", x, 418, 95, kTplAdd);
    Button(P, L"套用修改", x + 102, 418, 95, kTplUpdate);
    Button(P, L"刪除選取", x + 204, 418, 96, kTplDelete);
    Button(P, L"上移", x, 456, 95, kTplUp);
    Button(P, L"下移", x + 102, 456, 95, kTplDown);
    Button(P, L"清空欄位", x + 204, 456, 96, kTplNew);
    Label(P, L"右邊改完直接按下方「儲存」就好；切到別筆時也會自動套用。", x, 494, 300, 40);
    RefreshTemplates(-1);
}

bool ReadTemplateFields(rr::TemplateItem& t, int skipIndex) {
    t.code = rr::Trim(GetText(kTplCode));
    t.title = rr::Trim(GetText(kTplTitle));
    t.text = GetText(kTplText);
    if (t.code.empty() || t.code.find_first_of(L" \t") != std::wstring::npos) {
        Warn(L"代碼不能空白，也不能有空格。");
        return false;
    }
    if (t.text.empty()) {
        Warn(L"內容不能空白。");
        return false;
    }
    for (int i = 0; i < (int)g_tpl.size(); ++i)
        if (i != skipIndex && g_tpl[i].code == t.code) {
            Warn(L"代碼「" + t.code + L"」已經用過了。");
            return false;
        }
    if (t.title.empty()) t.title = t.code;
    return true;
}

// 把右邊欄位的修改套用到清單（不用再按「更新選取」）。內容不合法時提醒並回傳 false
bool CommitTemplateEdit() {
    if (!TplFieldsChanged()) return true;
    rr::TemplateItem t;
    if (!ReadTemplateFields(t, g_tplEditIdx)) {
        if (!g_deferWarn) TabCtrl_SetCurSel(Item(kTab), 1);
        return false;
    }
    HWND lv = Item(kTplList);
    if (g_tplEditIdx >= 0 && g_tplEditIdx < (int)g_tpl.size()) {
        g_tpl[g_tplEditIdx] = t;
        LvReplace(lv, g_tplEditIdx, 0, t.code);
    } else {
        g_tpl.push_back(t);
        g_tplEditIdx = (int)g_tpl.size() - 1;
        g_tplLoading = true;
        LvSet(lv, g_tplEditIdx, 0, t.code);
        g_tplLoading = false;
    }
    LvReplace(lv, g_tplEditIdx, 1, t.title);
    LvReplace(lv, g_tplEditIdx, 2, t.text.substr(0, 60));
    g_tplDirty = true;
    SetTplBase(g_tplEditIdx);
    return true;
}

void OnTemplateCommand(int id) {
    int sel = LvSelected(kTplList);
    rr::TemplateItem t;
    switch (id) {
        case kTplAdd:  // 用欄位內容新增一筆（原本選取的那筆不變）
            if (!ReadTemplateFields(t, -1)) return;
            g_tpl.push_back(t);
            g_tplDirty = true;
            SetTplBase(g_tplEditIdx);  // 避免切換選取時又把欄位內容寫回原本那筆
            RefreshTemplates((int)g_tpl.size() - 1);
            break;
        case kTplUpdate:
            if (sel < 0 && g_tplEditIdx < 0) return Warn(L"請先在左邊選一筆範本。");
            CommitTemplateEdit();
            break;
        case kTplDelete:
            if (sel < 0) return;
            SetTplBase(sel);  // 要刪掉的這筆不用再套用修改
            g_tpl.erase(g_tpl.begin() + sel);
            g_tplDirty = true;
            RefreshTemplates(std::min(sel, (int)g_tpl.size() - 1));
            break;
        case kTplUp:
        case kTplDown: {
            if (!CommitTemplateEdit()) return;
            sel = g_tplEditIdx;
            int to = sel + (id == kTplUp ? -1 : 1);
            if (sel < 0 || to < 0 || to >= (int)g_tpl.size()) return;
            std::swap(g_tpl[sel], g_tpl[to]);
            g_tplDirty = true;
            RefreshTemplates(to);
            break;
        }
        case kTplNew:
            if (!CommitTemplateEdit()) return;
            g_tplLoading = true;
            LvSelect(kTplList, -1);
            g_tplLoading = false;
            ClearTemplateFields();
            SetFocus(Item(kTplCode));
            break;
    }
}

void OnTemplateSelected() {
    int sel = LvSelected(kTplList);
    if (sel < 0 || sel >= (int)g_tpl.size()) return;
    SetText(kTplCode, g_tpl[sel].code);
    SetText(kTplTitle, g_tpl[sel].title);
    std::wstring text;  // Edit 控制項換行要用 \r\n
    for (wchar_t c : g_tpl[sel].text) {
        if (c == L'\n' && (text.empty() || text.back() != L'\r')) text += L'\r';
        text += c;
    }
    SetText(kTplText, text);
    SetTplBase(sel);
}

// ================================================================== 符號表

void RefreshSymbolCats(int select) {
    HWND lb = Item(kSymCats);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (auto& c : g_sym) {
        std::wstring s = c.name + L"（" + std::to_wstring(c.symbols.size()) + L"）";
        SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)s.c_str());
    }
    SendMessageW(lb, LB_SETCURSEL, select, 0);
}

void ShowSymbolCat(int i) {
    g_symSel = i;
    if (i < 0 || i >= (int)g_sym.size()) {
        SetText(kSymName, L"");
        SetText(kSymItems, L"");
    } else {
        SetText(kSymName, g_sym[i].name);
        std::wstring s;
        for (auto& x : g_sym[i].symbols) s += x + L"\r\n";
        SetText(kSymItems, s);
    }
    g_symEditDirty = false;
}

// 右邊編輯區的內容寫回分類
void ApplySymbolEdit() {
    if (!g_symEditDirty || g_symSel < 0 || g_symSel >= (int)g_sym.size()) return;
    rr::SymbolCategory& c = g_sym[g_symSel];
    std::wstring name = rr::Trim(GetText(kSymName));
    if (!name.empty()) {
        std::replace(name.begin(), name.end(), L'\t', L' ');
        c.name = name;
    }
    c.symbols.clear();
    for (auto& line : rr::Lines(GetText(kSymItems))) {
        std::wstring t = line;
        std::replace(t.begin(), t.end(), L'\t', L' ');
        while (!t.empty() && (t.back() == L' ' || t.back() == L'\r')) t.pop_back();
        while (!t.empty() && t.front() == L' ') t.erase(0, 1);
        if (!t.empty()) c.symbols.push_back(t);
    }
    g_symDirty = true;
    g_symEditDirty = false;
    RefreshSymbolCats(g_symSel);
}

void BuildSymbols() {
    const int P = 2;
    Label(P, L"Alt+` 開啟符號表。左邊選分類，右邊每一行是一個符號（也可以是表情等多個字）。", 30, 58, 740);
    Make(P, WC_LISTBOXW, L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 30, 86, 220,
         330, kSymCats);
    Button(P, L"新增分類", 30, 424, 106, kSymAddCat);
    Button(P, L"刪除分類", 144, 424, 106, kSymDelCat);
    Button(P, L"上移", 30, 460, 106, kSymUp);
    Button(P, L"下移", 144, 460, 106, kSymDown);
    int x = 270;
    Label(P, L"分類名稱", x, 86, 74);
    Edit(P, kSymName, x + 80, 83, 200, 26);
    Make(P, WC_EDITW, L"", WS_BORDER | WS_TABSTOP | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL, x, 118,
         280, 334, kSymItems);
    Button(P, L"套用這個分類", x, 460, 136, kSymApply);
    int bx = 570;
    Button(P, L"恢復內建符號表", bx, 118, 190, kSymDefault);
    Button(P, L"清除最近使用", bx, 156, 190, kSymClearRecent);
    Label(P, L"切換分類或儲存時，右邊的修改會自動套用。", bx, 200, 190, 60);
    RefreshSymbolCats(g_sym.empty() ? -1 : 0);
    ShowSymbolCat(g_sym.empty() ? -1 : 0);
}

void OnSymbolCommand(int id, int code) {
    int sel = (int)SendMessageW(Item(kSymCats), LB_GETCURSEL, 0, 0);
    switch (id) {
        case kSymCats:
            if (code == LBN_SELCHANGE) {
                ApplySymbolEdit();
                ShowSymbolCat((int)SendMessageW(Item(kSymCats), LB_GETCURSEL, 0, 0));
            }
            break;
        case kSymName:
        case kSymItems:
            if (code == EN_CHANGE) g_symEditDirty = true;
            break;
        case kSymApply:
            g_symEditDirty = true;
            ApplySymbolEdit();
            break;
        case kSymAddCat:
            ApplySymbolEdit();
            g_sym.push_back({L"新分類", {L"★"}});
            g_symDirty = true;
            RefreshSymbolCats((int)g_sym.size() - 1);
            ShowSymbolCat((int)g_sym.size() - 1);
            SetFocus(Item(kSymName));
            break;
        case kSymDelCat:
            if (sel < 0) return;
            if (!Ask((L"刪除分類「" + g_sym[sel].name + L"」？（儲存後才會生效）").c_str())) return;
            g_sym.erase(g_sym.begin() + sel);
            g_symDirty = true;
            RefreshSymbolCats(-1);
            ShowSymbolCat(-1);
            break;
        case kSymUp:
        case kSymDown: {
            ApplySymbolEdit();
            int to = sel + (id == kSymUp ? -1 : 1);
            if (sel < 0 || to < 0 || to >= (int)g_sym.size()) return;
            std::swap(g_sym[sel], g_sym[to]);
            g_symDirty = true;
            RefreshSymbolCats(to);
            ShowSymbolCat(to);
            break;
        }
        case kSymDefault:
            if (!Ask(L"把符號表換回若若內建的版本？你自訂的分類會被取代（儲存後才會生效）。")) return;
            g_sym = rr::DefaultSymbols();
            g_symDirty = true;
            RefreshSymbolCats(-1);
            ShowSymbolCat(-1);
            break;
        case kSymClearRecent:
            rr::WriteAll(PathOf(L"recent_symbols.txt"), L"");
            MessageBoxW(g_main, L"已清除最近使用的符號。", L"若若輸入法設定", MB_ICONINFORMATION);
            break;
    }
}

// ================================================================== 自訂詞

bool IsBpmfSyllable(const std::wstring& s) {
    if (s.empty()) return false;
    for (wchar_t c : s)
        if (!((c >= 0x3105 && c <= 0x312F) || c == L'ˊ' || c == L'ˇ' || c == L'ˋ' || c == L'˙')) return false;
    return true;
}

// 跟文字範本一樣：記住右邊欄位在編輯哪個詞（g_phr 的索引，-1 = 新詞）和載入時的內容
int g_phrEditIdx = -1;
std::wstring g_phrBase[2];
bool g_phrLoading = false;

void SetPhrBase(int idx) {
    g_phrEditIdx = idx;
    g_phrBase[0] = GetText(kPhrText);
    g_phrBase[1] = GetText(kPhrKey);
}

bool PhrFieldsChanged() {
    std::wstring t = GetText(kPhrText), k = GetText(kPhrKey);
    if (g_phrEditIdx < 0) return !rr::Trim(t).empty() || !rr::Trim(k).empty();
    return t != g_phrBase[0] || k != g_phrBase[1];
}

void ClearPhraseFields() {
    SetText(kPhrText, L"");
    SetText(kPhrKey, L"");
    SetPhrBase(-1);
}

// 只重建清單，不動右邊欄位（搜尋時正在編輯的內容要留著）
void RefreshPhrases(int selectIndex) {
    struct Guard {
        Guard() { g_phrLoading = true; }
        ~Guard() { g_phrLoading = false; }
    } guard;
    HWND lv = Item(kPhrList);
    std::wstring q = rr::Trim(GetText(kPhrSearch));
    ListView_DeleteAllItems(lv);
    g_phrView.clear();
    int selRow = -1;
    for (int i = 0; i < (int)g_phr.size(); ++i) {
        const auto& p = g_phr[i];
        std::wstring readings = p.key;
        std::replace(readings.begin(), readings.end(), L'-', L' ');
        if (!q.empty() && p.text.find(q) == std::wstring::npos && readings.find(q) == std::wstring::npos) continue;
        int row = (int)g_phrView.size();
        LvSet(lv, row, 0, p.text);
        LvSet(lv, row, 1, readings);
        if (i == selectIndex) selRow = row;
        g_phrView.push_back(i);
    }
    LvSelect(kPhrList, selRow);
    SetText(kPhrCount, L"共 " + std::to_wstring(g_phr.size()) + L" 個詞" +
                           (q.empty() ? L"" : L"，符合 " + std::to_wstring(g_phrView.size()) + L" 個"));
}

void BuildPhrases() {
    const int P = 3;
    Label(P, L"搜尋", 30, 62, 40);
    Edit(P, kPhrSearch, 75, 58, 300, 26);
    Make(P, WC_STATICW, L"", SS_LEFT, 390, 62, 300, 22, kPhrCount);
    ListView(P, kPhrList, 30, 92, 420, 410, {{L"詞", 160}, {L"注音", 230}});
    int x = 470;
    Label(P, L"詞", x, 92, 300);
    Edit(P, kPhrText, x, 116, 300, 26);
    Label(P, L"注音（每個字一組，用空白隔開，一聲不標）\n例如：ㄖㄨㄛˋ ㄖㄨㄛˋ", x, 150, 300, 44);
    Edit(P, kPhrKey, x, 198, 300, 26);
    Button(P, L"新增", x, 236, 95, kPhrAdd);
    Button(P, L"套用修改", x + 102, 236, 95, kPhrUpdate);
    Button(P, L"刪除選取", x + 204, 236, 96, kPhrDelete);
    Label(P, L"右邊改完直接按下方「儲存」就好；切到別的詞時也會自動套用。\n\n"
             L"打字時也可以用 Ctrl+2~9 把游標前的字加進來，或 Shift+←→ 選取後按 Enter。", x, 284, 300, 110);
    RefreshPhrases(-1);
}

bool ReadPhraseFields(rr::PhraseItem& p) {
    p.text = rr::Trim(GetText(kPhrText));
    std::vector<std::wstring> syls;
    for (auto& s : rr::Split(rr::Trim(GetText(kPhrKey)), L' '))
        if (!rr::Trim(s).empty()) syls.push_back(rr::Trim(s));
    if (p.text.empty() || p.text.find(L' ') != std::wstring::npos) {
        Warn(L"詞不能空白，也不能有空格。");
        return false;
    }
    for (auto& s : syls)
        if (!IsBpmfSyllable(s)) {
            Warn(L"「" + s + L"」不是注音。注音之間用空白隔開，例如：ㄖㄨㄛˋ ㄖㄨㄛˋ");
            return false;
        }
    if (syls.size() != rr::CodePointList(p.text).size()) {
        Warn(L"「" + p.text + L"」有 " + std::to_wstring(rr::CodePointList(p.text).size()) + L" 個字，但注音有 " +
             std::to_wstring(syls.size()) + L" 組，數量要一樣。");
        return false;
    }
    p.key.clear();
    for (size_t i = 0; i < syls.size(); ++i) p.key += (i ? L"-" : L"") + syls[i];
    return true;
}

bool PhraseExists(const rr::PhraseItem& p, int skip) {
    for (int i = 0; i < (int)g_phr.size(); ++i)
        if (i != skip && g_phr[i].text == p.text && g_phr[i].key == p.key) return true;
    return false;
}

// 把右邊欄位的修改套用到清單。內容不合法時提醒並回傳 false
bool CommitPhraseEdit() {
    if (!PhrFieldsChanged()) return true;
    rr::PhraseItem p;
    bool ok = ReadPhraseFields(p);
    if (ok && PhraseExists(p, g_phrEditIdx)) {
        Warn(L"「" + p.text + L"」已經在詞庫裡了。");
        ok = false;
    }
    if (!ok) {
        if (!g_deferWarn) TabCtrl_SetCurSel(Item(kTab), 3);
        return false;
    }
    HWND lv = Item(kPhrList);
    std::wstring readings = p.key;
    std::replace(readings.begin(), readings.end(), L'-', L' ');
    if (g_phrEditIdx >= 0 && g_phrEditIdx < (int)g_phr.size()) {
        g_phr[g_phrEditIdx] = p;
        for (int r = 0; r < (int)g_phrView.size(); ++r)
            if (g_phrView[r] == g_phrEditIdx) {
                LvReplace(lv, r, 0, p.text);
                LvReplace(lv, r, 1, readings);
            }
    } else {
        g_phr.push_back(p);
        g_phrEditIdx = (int)g_phr.size() - 1;
        g_phrLoading = true;
        int r = (int)g_phrView.size();
        LvSet(lv, r, 0, p.text);
        LvSet(lv, r, 1, readings);
        g_phrView.push_back(g_phrEditIdx);
        g_phrLoading = false;
    }
    g_phrDirty = true;
    SetPhrBase(g_phrEditIdx);
    return true;
}

void OnPhraseCommand(int id, int code) {
    int row = LvSelected(kPhrList);
    int sel = row >= 0 && row < (int)g_phrView.size() ? g_phrView[row] : -1;
    rr::PhraseItem p;
    switch (id) {
        case kPhrSearch:
            if (code == EN_CHANGE) RefreshPhrases(g_phrEditIdx);
            break;
        case kPhrAdd:  // 用欄位內容新增一個詞（原本選取的詞不變）
            if (!ReadPhraseFields(p)) return;
            if (PhraseExists(p, -1)) return Warn(L"這個詞已經在詞庫裡了。");
            g_phr.push_back(p);
            g_phrDirty = true;
            SetPhrBase((int)g_phr.size() - 1);
            RefreshPhrases(g_phrEditIdx);
            break;
        case kPhrUpdate:
            if (sel < 0 && g_phrEditIdx < 0) return Warn(L"請先在左邊選一個詞。");
            CommitPhraseEdit();
            break;
        case kPhrDelete:
            if (sel < 0) return;
            g_phr.erase(g_phr.begin() + sel);
            g_phrDirty = true;
            RefreshPhrases(-1);
            ClearPhraseFields();
            break;
    }
}

void OnPhraseSelected() {
    if (g_phrLoading) return;
    int row = LvSelected(kPhrList);
    if (row < 0 || row >= (int)g_phrView.size()) return;
    const auto& p = g_phr[g_phrView[row]];
    std::wstring readings = p.key;
    std::replace(readings.begin(), readings.end(), L'-', L' ');
    SetText(kPhrText, p.text);
    SetText(kPhrKey, readings);
    SetPhrBase(g_phrView[row]);
}

// ================================================================== 學習紀錄

size_t CountLines(const wchar_t* name) {
    size_t n = 0;
    for (auto& l : rr::Lines(rr::ReadUtf8(PathOf(name))))
        if (!l.empty() && l[0] != L'#') ++n;
    return n;
}

void RefreshStats() {
    std::wstring s;
    s += L"選字學習紀錄：" + std::to_wstring(CountLines(L"learned.txt")) + L" 筆\r\n";
    s += L"個人用詞頻率：" + std::to_wstring(CountLines(L"personal_lm.txt")) + L" 筆\r\n";
    s += L"打過的句子（記憶快打）：" + std::to_wstring(CountLines(L"history.txt")) + L" 句\r\n";
    s += L"長句聯想：" + std::to_wstring(CountLines(L"longphrases.txt")) + L" 句\r\n";
    s += L"自訂詞：" + std::to_wstring(g_phr.size()) + L" 個　文字範本：" + std::to_wstring(g_tpl.size()) + L" 組";
    SetText(kLrnStats, s);
}

void BuildLearning() {
    const int P = 4;
    Label(P, L"若若會從你的選字和打過的字學習。下面的清除會把檔案移到備份資料夾，需要時可以找回來。", 30, 58, 740);
    Make(P, WC_EDITW, L"", WS_BORDER | ES_MULTILINE | ES_READONLY, 30, 90, 420, 120, kLrnStats);
    Button(P, L"重新統計", 470, 90, 160, kLrnRefresh);
    int y = 230;
    Button(P, L"清除選字學習…", 30, y, 200, kLrnClearLearned);
    Label(P, L"你在候選窗改過的字（上下文學習）。清除後回到詞庫預設的選字。", 245, y + 6, 520);
    y += 44;
    Button(P, L"清除個人用詞頻率…", 30, y, 200, kLrnClearLm);
    Label(P, L"從你打過的字統計出來的常用詞。清除後選字不再偏向你的習慣。", 245, y + 6, 520);
    y += 44;
    Button(P, L"清除打字紀錄與長句…", 30, y, 200, kLrnClearHistory);
    Label(P, L"記憶快打的句子和長句聯想。", 245, y + 6, 520);
    y += 60;
    Button(P, L"開啟資料夾", 30, y, 200, kLrnFolder);
    Label(P, L"所有使用者資料都在這個資料夾，都是可以用記事本打開的文字檔。", 245, y + 6, 520);
}

// 把檔案搬到 backup-日期時間 資料夾（不直接刪除）
bool MoveToBackup(std::initializer_list<const wchar_t*> names) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf(stamp, 32, L"backup-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring dir = g_dir + L"\\" + stamp;
    CreateDirectoryW(dir.c_str(), nullptr);
    bool ok = true;
    for (auto* n : names) {
        std::wstring src = PathOf(n);
        if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        ok = MoveFileExW(src.c_str(), (dir + L"\\" + n).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) && ok;
    }
    return ok;
}

void OnLearningCommand(int id) {
    switch (id) {
        case kLrnRefresh:
            RefreshStats();
            break;
        case kLrnClearLearned:
            if (!Ask(L"清除所有選字學習紀錄？\n（檔案會移到備份資料夾）", MB_YESNO | MB_ICONWARNING)) return;
            if (!MoveToBackup({L"learned.txt"})) Warn(L"有檔案搬不動，請稍後再試。");
            RefreshStats();
            break;
        case kLrnClearLm:
            if (!Ask(L"清除個人用詞頻率？選字會回到詞庫預設，不再偏向你的打字習慣。\n（檔案會移到備份資料夾）",
                     MB_YESNO | MB_ICONWARNING))
                return;
            if (!MoveToBackup({L"personal_lm.txt"})) Warn(L"有檔案搬不動，請稍後再試。");
            RefreshStats();
            break;
        case kLrnClearHistory:
            if (!Ask(L"清除打過的句子與長句聯想？\n（檔案會移到備份資料夾）", MB_YESNO | MB_ICONWARNING)) return;
            if (!MoveToBackup({L"history.txt", L"longphrases.txt"})) Warn(L"有檔案搬不動，請稍後再試。");
            RefreshStats();
            break;
        case kLrnFolder:
            CreateDirectoryW(g_dir.c_str(), nullptr);
            ShellExecuteW(g_main, L"open", g_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
    }
}

// ================================================================== 說明

void BuildAbout() {
    const int P = 5;
    std::wstring help =
        L"若若輸入法 " RUORUO_VERSION L"\r\n\r\n"
        L"【切換】\r\n"
        L"Shift　中／英　　Shift+空白　全形／半形　　Ctrl+Alt+G　繁／簡輸出\r\n"
        L"修復快捷鍵（目前 " + g_cfg.repairHotkey + L"）　輸入法沒反應時按，會重設狀態\r\n"
        L"開啟設定（目前 " + g_cfg.settingsHotkey + L"）　或在工作列的「中/英」按右鍵\r\n"
        L"更新：每天自動到 GitHub（liowoir/RuoRuoIME）檢查新版，可在「一般設定」關閉\r\n\r\n"
        L"【選字】\r\n"
        L"↓ 或空白　候選字（候選窗裡按 Del 刪掉學錯的詞）　　↑　近音字\r\n"
        L"←→ Home End　在組字區移動，回頭改字\r\n\r\n"
        L"【詞語】\r\n"
        L"Ctrl+2~9　把游標前 N 個字加入／移出詞庫\r\n"
        L"Shift+←→　選取詞句 → Enter 加詞、Del 刪詞、Esc 取消\r\n\r\n"
        L"【符號與快打】\r\n"
        L"Alt+`　符號表　　游標在符號上按 ↓　換同類符號\r\n"
        L"`　文字範本　　,,　詞庫快打　　,.　記憶快打　　～～　數字快打\r\n"
        L"長句聯想：打到一半出現提示時按 →\r\n\r\n"
        L"使用者資料：" + g_dir;
    Make(P, WC_EDITW, help.c_str(), WS_BORDER | ES_MULTILINE | ES_READONLY | WS_VSCROLL, 30, 58, 740, 400);
    Button(P, L"開啟資料夾", 30, 470, 160, kAboutFolder);
}

// ================================================================== 存檔

// 檔案在編輯期間被別人改過（輸入法加詞、記事本）：問要覆蓋還是重新讀
int CheckConflict(const wchar_t* name, const FILETIME& loaded, const wchar_t* what) {
    if (rr::SameTime(rr::LastWrite(PathOf(name)), loaded)) return IDYES;
    std::wstring msg = std::wstring(what) +
                       L"在你編輯的時候被改過了（例如打字時用 Ctrl+數字加詞，或用記事本改過）。\n\n"
                       L"是：用這裡的內容覆蓋\n否：放棄這裡的修改，重新讀取檔案\n取消：先不要儲存";
    return MessageBoxW(g_main, msg.c_str(), L"若若輸入法設定", MB_YESNOCANCEL | MB_ICONWARNING);
}

void ShowPage(int page);

bool SaveAll() {
    // 右邊欄位改了但還沒套用的，先套用（以前要先按「更新選取」，很容易以為存了其實沒存）
    if (!CommitTemplateEdit() || !CommitPhraseEdit()) {
        ShowPage(TabCtrl_GetCurSel(Item(kTab)));
        return false;
    }
    if (!CollectGeneral()) return false;
    ApplySymbolEdit();
    CreateDirectoryW(g_dir.c_str(), nullptr);
    if (!g_cfg.Save(PathOf(L"settings.ini"))) {
        Warn(L"設定存檔失敗。");
        return false;
    }
    if (g_tplDirty) {
        int r = CheckConflict(L"templates.txt", g_tplTime, L"文字範本");
        if (r == IDCANCEL) return false;
        if (r == IDNO) {
            LoadTemplates();
            RefreshTemplates(-1);
        } else if (!rr::WriteAll(PathOf(L"templates.txt"), rr::FormatTemplates(g_tpl), true)) {
            Warn(L"文字範本存檔失敗。");
            return false;
        }
        LoadTemplates();
    }
    if (g_symDirty) {
        int r = CheckConflict(L"symbols.txt", g_symTime, L"符號表");
        if (r == IDCANCEL) return false;
        if (r == IDNO) {
            LoadSymbols();
            RefreshSymbolCats(-1);
            ShowSymbolCat(-1);
        } else if (!rr::WriteAll(PathOf(L"symbols.txt"), rr::FormatSymbols(g_sym), true)) {
            Warn(L"符號表存檔失敗。");
            return false;
        }
        g_symTime = rr::LastWrite(PathOf(L"symbols.txt"));
        g_symDirty = false;
    }
    if (g_phrDirty) {
        int r = CheckConflict(L"user_phrases.txt", g_phrTime, L"自訂詞");
        if (r == IDCANCEL) return false;
        if (r == IDNO) {
            LoadPhrases();
            RefreshPhrases(-1);
            ClearPhraseFields();
        } else if (!rr::WriteAll(PathOf(L"user_phrases.txt"), rr::FormatCustomPhrases(g_phr), true)) {
            Warn(L"自訂詞存檔失敗。");
            return false;
        }
        LoadPhrases();
    }
    return true;
}

bool AnyDirty() {
    return g_tplDirty || g_symDirty || g_symEditDirty || g_phrDirty || TplFieldsChanged() || PhrFieldsChanged();
}

// ================================================================== 視窗

// 「立即檢查更新」：不管有沒有略過那個版本都顯示
void CheckUpdateNow() {
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    rr::upd::ReleaseInfo rel;
    std::wstring err;
    bool ok = rr::upd::FetchLatest(rel, err);
    SetCursor(old);
    if (!ok) {
        MessageBoxW(g_main, (L"檢查更新失敗：" + err).c_str(), L"若若輸入法更新", MB_ICONWARNING);
        return;
    }
    if (!rr::upd::IsNewer(rel, RUORUO_VERSION)) {
        MessageBoxW(g_main, L"已經是最新版（" RUORUO_VERSION L"）。", L"若若輸入法更新", MB_ICONINFORMATION);
        return;
    }
    rr::upd::ShowUpdateDialog(g_main, rel, g_dir, false);
}

void ShowPage(int page) {
    g_curPage = page;
    for (int p = 0; p < kPages; ++p)
        for (HWND h : g_page[p]) ShowWindow(h, p == page ? SW_SHOW : SW_HIDE);
    if (page == 4) RefreshStats();
}

LRESULT CALLBACK WndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_main = w;
            HWND tab = Make(-1, WC_TABCONTROLW, L"", WS_CLIPSIBLINGS | WS_TABSTOP, 12, 10, 776, 530, kTab);
            for (int i = 0; i < kPages; ++i) {
                TCITEMW ti{TCIF_TEXT};
                ti.pszText = const_cast<wchar_t*>(kTabNames[i]);
                TabCtrl_InsertItem(tab, i, &ti);
            }
            BuildGeneral();
            BuildTemplates();
            BuildSymbols();
            BuildPhrases();
            BuildLearning();
            BuildAbout();
            for (int p = 0; p < kPages; ++p)
                for (HWND h : g_page[p]) SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            // 不設成預設按鈕：在單行欄位按 Enter 不該直接存檔
            Make(-1, WC_BUTTONW, L"儲存", BS_PUSHBUTTON | WS_TABSTOP, 560, 552, 110, 34, kSave);
            Make(-1, WC_BUTTONW, L"關閉", BS_PUSHBUTTON | WS_TABSTOP, 678, 552, 110, 34, kClose);
            Make(-1, WC_STATICW, L"儲存後，輸入法下一次打字就會套用（不用重開程式）。", SS_LEFT, 14, 560, 520, 22);
            ShowPage(0);
            return 0;
        }
        case WM_NOTIFY: {
            auto* nh = reinterpret_cast<NMHDR*>(lp);
            if (nh->idFrom == kTab && nh->code == TCN_SELCHANGE) ShowPage(TabCtrl_GetCurSel(nh->hwndFrom));
            if (nh->code == LVN_ITEMCHANGING) {
                // 換選取之前，先把右邊欄位的修改套用到原本那筆；不合法就擋下來不換
                auto* nl = reinterpret_cast<NMLISTVIEW*>(lp);
                bool selChange = (nl->uChanged & LVIF_STATE) &&
                                 ((nl->uOldState ^ nl->uNewState) & LVIS_SELECTED);
                bool ok = true;
                g_deferWarn = true;
                if (selChange && nh->idFrom == kTplList && !g_tplLoading) ok = CommitTemplateEdit();
                if (selChange && nh->idFrom == kPhrList && !g_phrLoading) ok = CommitPhraseEdit();
                g_deferWarn = false;
                if (!g_deferredWarn.empty()) PostMessageW(w, WM_APP_WARN, 0, 0);
                if (!ok) {
                    // 有些情況清單不理會「不准換」，所以之後再把選取放回正在編輯的那筆，欄位內容保持不動
                    bool& hold = nh->idFrom == kTplList ? g_tplHold : g_phrHold;
                    if (!hold) PostMessageW(w, WM_APP_RESTORE, nh->idFrom, 0);
                    hold = true;
                }
                return ok ? FALSE : TRUE;  // TRUE = 不准換選取
            }
            if (nh->code == LVN_ITEMCHANGED) {
                auto* nl = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((nl->uNewState & LVIS_SELECTED) && !(nl->uOldState & LVIS_SELECTED)) {
                    if (nh->idFrom == kTplList && !g_tplHold) OnTemplateSelected();
                    if (nh->idFrom == kPhrList && !g_phrHold) OnPhraseSelected();
                }
            }
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp), code = HIWORD(wp);
            if (id >= 200 && id < 300 && code == BN_CLICKED) OnTemplateCommand(id);
            else if (id >= 300 && id < 400) OnSymbolCommand(id, code);
            else if (id >= 400 && id < 500) OnPhraseCommand(id, code);
            else if (id >= 500 && id < 600 && code == BN_CLICKED) OnLearningCommand(id);
            else if (id == kAboutFolder) OnLearningCommand(kLrnFolder);
            else if (id == kCheckUpdate && code == BN_CLICKED) CheckUpdateNow();
            else if (id == kSave) {
                if (SaveAll()) MessageBoxW(w, L"已儲存。", L"若若輸入法設定", MB_ICONINFORMATION);
            } else if (id == kClose) {
                SendMessageW(w, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        case WM_CLOSE:
            if (AnyDirty()) {
                int r = MessageBoxW(w, L"有修改還沒儲存，要先儲存嗎？", L"若若輸入法設定", MB_YESNOCANCEL | MB_ICONQUESTION);
                if (r == IDCANCEL) return 0;
                if (r == IDYES && !SaveAll()) return 0;
            }
            DestroyWindow(w);
            return 0;
        case WM_CTLCOLORSTATIC: {
            HWND c = (HWND)lp;
            wchar_t cls[32];
            GetClassNameW(c, cls, 32);
            if (_wcsicmp(cls, WC_EDITW) != 0) {  // 唯讀的 Edit 保持原本的灰底
                SetBkMode((HDC)wp, TRANSPARENT);
                return (LRESULT)PanelBrush();
            }
            break;
        }
        case WM_APP_RESTORE:
            // 放回選取的過程中不要重新載入欄位（hold 保持 true 到最後）
            if (wp == kTplList) {
                g_tplHold = true;
                g_tplLoading = true;
                LvSelect(kTplList, g_tplEditIdx);
                g_tplLoading = false;
                g_tplHold = false;
            } else {
                int row = -1;
                for (int r = 0; r < (int)g_phrView.size(); ++r)
                    if (g_phrView[r] == g_phrEditIdx) row = r;
                g_phrHold = true;
                g_phrLoading = true;
                LvSelect(kPhrList, row);
                g_phrLoading = false;
                g_phrHold = false;
            }
            return 0;
        case WM_APP_WARN: {
            std::wstring text;
            text.swap(g_deferredWarn);
            if (!text.empty()) Warn(text);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

}  // namespace

// 測試用：RuoRuoSettings.exe --snapshot <資料夾>，在螢幕外開視窗、不搶焦點，把每一頁存成 PNG
static void Snapshot(HWND w, const std::wstring& dir) {
    Gdiplus::GdiplusStartupInput gi;
    ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token, &gi, nullptr);
    CLSID png{};
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    std::string buf(size, '\0');
    auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, enc);
    for (UINT i = 0; i < num; ++i)
        if (wcscmp(enc[i].MimeType, L"image/png") == 0) png = enc[i].Clsid;
    RECT rc;
    GetWindowRect(w, &rc);
    for (int p = 0; p < kPages; ++p) {
        TabCtrl_SetCurSel(Item(kTab), p);
        ShowPage(p);
        if (p == 1 && !g_tpl.empty()) LvSelect(kTplList, 0);
        RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        HDC screen = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(screen);
        HBITMAP bmp = CreateCompatibleBitmap(screen, rc.right - rc.left, rc.bottom - rc.top);
        HGDIOBJ old = SelectObject(mem, bmp);
        PrintWindow(w, mem, PW_RENDERFULLCONTENT);
        SelectObject(mem, old);
        {
            Gdiplus::Bitmap b(bmp, nullptr);
            b.Save((dir + L"\\settings_page" + std::to_wstring(p) + L".png").c_str(), &png);
        }
        DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
    }
    Gdiplus::GdiplusShutdown(token);
}

// 測試用：RuoRuoSettings.exe --selftest <資料夾> <報告檔>，在螢幕外用指定的資料夾跑「改欄位→切換/儲存」流程
static void SelfTest(const std::wstring& report) {
    std::wstring log, warnings;
    g_testWarnings = &warnings;
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const std::wstring& what) {
        (ok ? pass : fail)++;
        log += (ok ? L"OK  " : L"NG  ") + what + L"\n" + warnings;
        warnings.clear();
    };
    auto fileHas = [](const wchar_t* name, const std::wstring& s) {
        return rr::ReadUtf8(PathOf(name)).find(s) != std::wstring::npos;
    };
    // 1. 範本：選第一筆、改內容、直接按儲存
    TabCtrl_SetCurSel(Item(kTab), 1);
    ShowPage(1);
    LvSelect(kTplList, 0);
    std::wstring code0 = GetText(kTplCode);
    SetText(kTplText, L"自測內容A");
    check(AnyDirty(), L"範本改了內容 → 算未儲存");
    check(SaveAll() && fileHas(L"templates.txt", L"自測內容A"), L"範本只改欄位就按儲存 → 有寫進檔案");
    check(!AnyDirty(), L"儲存後 → 沒有未儲存");
    // 2. 改標題後切到第二筆 → 自動套用
    SetText(kTplTitle, L"自測標題B");
    LvSelect(kTplList, 1);
    check(g_tpl[0].title == L"自測標題B" && LvSelected(kTplList) == 1 && GetText(kTplCode) == g_tpl[1].code,
          L"改標題後切到別筆 → 自動套用並載入新的一筆");
    // 3. 第二筆改成重複代碼後切走 → 擋下、留在原本那筆
    SetText(kTplCode, code0);
    LvSelect(kTplList, 2);
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);  // 處理延後顯示的警告
    check(LvSelected(kTplList) == 1 && GetText(kTplCode) == code0 && g_tpl[1].code != code0,
          L"重複代碼時切走 → 被擋下，留在原本那筆（選取=" + std::to_wstring(LvSelected(kTplList)) + L"，下一個選取=" +
              std::to_wstring(ListView_GetNextItem(Item(kTplList), LvSelected(kTplList), LVNI_SELECTED)) +
              L"，欄位代碼=" + GetText(kTplCode) + L"，editIdx=" + std::to_wstring(g_tplEditIdx) + L"）");
    check(!SaveAll(), L"重複代碼時按儲存 → 不存並提醒");
    OnTemplateSelected();  // 放棄這次修改
    // 4. 清空欄位、輸入新範本、直接儲存 → 新增
    OnTemplateCommand(kTplNew);
    SetText(kTplCode, L"zzselftest");
    SetText(kTplText, L"自測新範本");
    size_t n = g_tpl.size();
    check(SaveAll() && g_tpl.size() == n + 1 && fileHas(L"templates.txt", L"自測新範本"), L"新範本不按新增直接儲存 → 有新增");
    // 5. 自訂詞：注音打錯按儲存 → 擋下；改對 → 存進去
    TabCtrl_SetCurSel(Item(kTab), 3);
    ShowPage(3);
    LvSelect(kPhrList, 0);
    std::wstring keep = GetText(kPhrKey);
    SetText(kPhrKey, L"abc");
    check(!SaveAll(), L"自訂詞注音打錯按儲存 → 不存並提醒");
    LvSelect(kPhrList, 1);
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    check(LvSelected(kPhrList) == 0 && GetText(kPhrKey) == L"abc", L"自訂詞注音打錯時切走 → 被擋下，欄位保留");
    SetText(kPhrKey, keep);
    check(!AnyDirty(), L"改回原樣 → 沒有未儲存");
    ClearPhraseFields();
    SetText(kPhrText, L"若測");
    SetText(kPhrKey, L"ㄖㄨㄛˋ ㄘㄜˋ");
    check(SaveAll() && fileHas(L"user_phrases.txt", L"若測"), L"新詞不按新增直接儲存 → 有新增");
    // 6. 自訂詞：搜尋時正在編輯的內容不會被洗掉
    SetText(kPhrKey, L"ㄖㄨㄛˋ ㄘㄜ");
    SetText(kPhrSearch, L"若");
    check(GetText(kPhrKey) == L"ㄖㄨㄛˋ ㄘㄜ", L"編輯中打搜尋 → 欄位內容保留");
    check(SaveAll() && fileHas(L"user_phrases.txt", L"若測 ㄖㄨㄛˋ ㄘㄜ") &&
              !fileHas(L"user_phrases.txt", L"若測 ㄖㄨㄛˋ ㄘㄜˋ"),
          L"搜尋後儲存 → 修改有寫進檔案");
    log += L"\n" + std::to_wstring(pass) + L" 通過，" + std::to_wstring(fail) + L" 失敗\n";
    g_testWarnings = nullptr;
    rr::WriteAll(report, log, true);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const bool selftest = argc >= 4 && wcscmp(argv[1], L"--selftest") == 0;
    const bool snapshot = selftest || (argc >= 3 && wcscmp(argv[1], L"--snapshot") == 0);
    if (snapshot) {
        g_dpi = GetDpiForSystem();
        g_dir = selftest ? std::wstring(argv[2]) : UserDir();
        g_cfg.Load(PathOf(L"settings.ini"));
        LoadTemplates();
        LoadSymbols();
        LoadPhrases();
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_HOTKEY_CLASS};
        InitCommonControlsEx(&icc);
        g_font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                             L"Microsoft JhengHei UI");
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = PanelBrush();
        wc.lpszClassName = L"RuoRuoSettingsSnapshot";
        RegisterClassExW(&wc);
        RECT r{0, 0, S(800), S(598)};
        AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
        HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"若若輸入法設定",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, -20000, -20000, r.right - r.left,
                                 r.bottom - r.top, nullptr, nullptr, inst, nullptr);
        ShowWindow(w, SW_SHOWNOACTIVATE);
        if (selftest)
            SelfTest(argv[3]);
        else
            Snapshot(w, argv[2]);
        DestroyWindow(w);
        return 0;
    }
    // 背景檢查更新（排程工作）：要在「只開一個設定視窗」之前處理，設定視窗開著時也要能檢查
    if (argc >= 2 && wcscmp(argv[1], L"--check-update") == 0) return rr::upd::RunBackgroundCheck(inst, UserDir());
    if (argc >= 4 && wcscmp(argv[1], L"--update-selftest") == 0) return rr::upd::RunSelfTest(argv[2], argv[3]);
    // 只開一個設定視窗
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"RuoRuoIME.Settings");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND old = FindWindowW(L"RuoRuoSettings", nullptr)) {
            ShowWindow(old, SW_RESTORE);
            SetForegroundWindow(old);
        }
        return 0;
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_HOTKEY_CLASS};
    InitCommonControlsEx(&icc);
    g_dpi = GetDpiForSystem();
    g_dir = UserDir();
    {
        rr::UserModel um;
        um.Init(g_dir);  // 確保資料夾與範本檔存在
    }
    g_cfg.Load(PathOf(L"settings.ini"));
    LoadTemplates();
    LoadSymbols();
    LoadPhrases();
    g_font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                         L"Microsoft JhengHei UI");

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = PanelBrush();
    wc.lpszClassName = L"RuoRuoSettings";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101));
    RegisterClassExW(&wc);
    RECT r{0, 0, S(800), S(598)};
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"若若輸入法設定　" RUORUO_VERSION,
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(w, show);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(w, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    DeleteObject(g_font);
    if (mutex) CloseHandle(mutex);
    return 0;
}
