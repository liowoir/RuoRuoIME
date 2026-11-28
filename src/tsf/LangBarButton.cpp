#include "LangBarButton.h"

#include <string>

#include "Globals.h"

namespace rrtsf {

namespace {

const DWORD kSinkCookie = 0x52524C42;  // 'RRLB'

bool TaskbarIsLight() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v != 0;
    return false;
}

// 用 GDI 即時畫出「中」「英」圖示，配合工作列深淺色
HICON MakeTextIcon(const wchar_t* text) {
    const int size = GetSystemMetrics(SM_CXSMICON) > 0 ? GetSystemMetrics(SM_CXSMICON) : 16;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP color = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!color || !bits) {
        if (color) DeleteObject(color);
        DeleteDC(dc);
        return nullptr;
    }
    HGDIOBJ oldBmp = SelectObject(dc, color);
    memset(bits, 0, size * size * 4);
    HFONT font = CreateFontW(-size, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0,
                             L"Microsoft JhengHei UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT rc{0, 0, size, size};
    DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBmp);
    // GDI 畫在黑底上的白字 → 用亮度當 alpha，再換成工作列適合的顏色
    const bool light = TaskbarIsLight();
    const BYTE c = light ? 0x10 : 0xFF;
    DWORD* px = static_cast<DWORD*>(bits);
    for (int i = 0; i < size * size; ++i) {
        BYTE a = BYTE(px[i] & 0xFF);
        BYTE premul = BYTE(c * a / 255);
        px[i] = (DWORD(a) << 24) | (DWORD(premul) << 16) | (DWORD(premul) << 8) | premul;
    }
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{TRUE, 0, 0, mask, color};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    DeleteDC(dc);
    return icon;
}

}  // namespace

LangBarButton::LangBarButton(std::function<bool()> isChinese, std::function<void()> toggle,
                             std::function<std::vector<LangBarMenuItem>()> menu, std::function<void(UINT)> command)
    : isChinese_(std::move(isChinese)),
      toggle_(std::move(toggle)),
      menu_(std::move(menu)),
      command_(std::move(command)) {
    DllAddRef();
}

LangBarButton::~LangBarButton() {
    if (sink_) sink_->Release();
    DllRelease();
}

STDMETHODIMP LangBarButton::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfLangBarItem) ||
        IsEqualIID(riid, IID_ITfLangBarItemButton))
        *ppv = static_cast<ITfLangBarItemButton*>(this);
    else if (IsEqualIID(riid, IID_ITfSource))
        *ppv = static_cast<ITfSource*>(this);
    if (!*ppv) return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) LangBarButton::AddRef() { return InterlockedIncrement(&ref_); }

STDMETHODIMP_(ULONG) LangBarButton::Release() {
    LONG r = InterlockedDecrement(&ref_);
    if (r == 0) delete this;
    return r;
}

STDMETHODIMP LangBarButton::GetInfo(TF_LANGBARITEMINFO* info) {
    if (!info) return E_INVALIDARG;
    info->clsidService = CLSID_RuoRuoTextService;
    info->guidItem = GUID_LBI_INPUTMODE;
    info->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_SHOWNINTRAY;
    info->ulSort = 0;
    wcscpy_s(info->szDescription, L"若若輸入法 中/英切換");
    return S_OK;
}

STDMETHODIMP LangBarButton::GetStatus(DWORD* status) {
    if (!status) return E_INVALIDARG;
    *status = 0;
    return S_OK;
}

STDMETHODIMP LangBarButton::GetTooltipString(BSTR* tip) {
    if (!tip) return E_INVALIDARG;
    std::wstring t = std::wstring(L"若若輸入法 ") + kVersion + (isChinese_() ? L"｜中文模式（按 Shift 切換）" : L"｜英數模式（按 Shift 切換）");
    *tip = SysAllocString(t.c_str());
    return *tip ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP LangBarButton::OnClick(TfLBIClick click, POINT pt, const RECT*) {
    try {
        if (click == TF_LBI_CLK_LEFT) {
            toggle_();
            return S_OK;
        }
        if (click != TF_LBI_CLK_RIGHT) return S_OK;
        // 右鍵：自己彈出選單（工作列的輸入指示器在右鍵時呼叫這裡）
        HMENU m = CreatePopupMenu();
        if (!m) return S_OK;
        for (const auto& it : menu_()) {
            if (it.id == 0)
                AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            else
                AppendMenuW(m, MF_STRING | (it.grayed ? MF_GRAYED : 0), it.id, it.text.c_str());
        }
        // TrackPopupMenu 需要本執行緒的視窗當擁有者，用一個看不見的暫時視窗
        HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, pt.x, pt.y, 0, 0, nullptr, nullptr,
                                     g_hInst, nullptr);
        UINT cmd = 0;
        if (owner) {
            SetForegroundWindow(owner);
            cmd = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x,
                                       pt.y, 0, owner, nullptr);
            PostMessageW(owner, WM_NULL, 0, 0);
            DestroyWindow(owner);
        }
        DestroyMenu(m);
        if (cmd) command_(cmd);
    } catch (...) {
    }
    return S_OK;
}

// 有些版本的 Windows 用 ITfMenu 來建右鍵選單，兩條路都支援
STDMETHODIMP LangBarButton::InitMenu(ITfMenu* menu) {
    if (!menu) return E_INVALIDARG;
    try {
        for (const auto& it : menu_()) {
            DWORD flags = it.id == 0 ? TF_LBMENUF_SEPARATOR : (it.grayed ? TF_LBMENUF_GRAYED : 0);
            // ITfMenu 不認得 Tab 對齊，改成「文字（快捷鍵）」
            std::wstring text = it.text;
            size_t tab = text.find(L'\t');
            if (tab != std::wstring::npos) text = text.substr(0, tab) + L"（" + text.substr(tab + 1) + L"）";
            menu->AddMenuItem(it.id, flags, nullptr, nullptr, text.c_str(), (ULONG)text.size(), nullptr);
        }
    } catch (...) {
    }
    return S_OK;
}

STDMETHODIMP LangBarButton::OnMenuSelect(UINT id) {
    try {
        if (id) command_(id);
    } catch (...) {
    }
    return S_OK;
}

STDMETHODIMP LangBarButton::GetIcon(HICON* icon) {
    if (!icon) return E_INVALIDARG;
    *icon = MakeTextIcon(isChinese_() ? L"中" : L"英");
    return *icon ? S_OK : E_FAIL;
}

STDMETHODIMP LangBarButton::GetText(BSTR* text) {
    if (!text) return E_INVALIDARG;
    *text = SysAllocString(isChinese_() ? L"中" : L"英");
    return *text ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP LangBarButton::AdviseSink(REFIID riid, IUnknown* punk, DWORD* cookie) {
    if (!IsEqualIID(riid, IID_ITfLangBarItemSink)) return CONNECT_E_CANNOTCONNECT;
    if (sink_) return CONNECT_E_ADVISELIMIT;
    if (!punk || !cookie) return E_INVALIDARG;
    if (FAILED(punk->QueryInterface(IID_ITfLangBarItemSink, reinterpret_cast<void**>(&sink_)))) {
        sink_ = nullptr;
        return E_NOINTERFACE;
    }
    *cookie = kSinkCookie;
    return S_OK;
}

STDMETHODIMP LangBarButton::UnadviseSink(DWORD cookie) {
    if (cookie != kSinkCookie || !sink_) return CONNECT_E_NOCONNECTION;
    sink_->Release();
    sink_ = nullptr;
    return S_OK;
}

void LangBarButton::Update() {
    if (sink_) sink_->OnUpdate(TF_LBI_ICON | TF_LBI_TEXT | TF_LBI_TOOLTIP);
}

}  // namespace rrtsf
