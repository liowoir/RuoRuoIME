#include "CandidateWindow.h"

#include <dwmapi.h>

#include <algorithm>

#include "Globals.h"

namespace rrtsf {

namespace {

const wchar_t kClassName[] = L"RuoRuoIMECandidateWindow";
const UINT_PTR kFlashTimer = 1;

struct Palette { COLORREF bg, border, text, number, selBg, selText, dim; };
const Palette kDark = {RGB(0x1E, 0x1F, 0x24), RGB(0x3A, 0x3C, 0x45), RGB(0xEC, 0xEC, 0xF0), RGB(0x86, 0x88, 0x96),
                       RGB(0x3D, 0x6F, 0xD8), RGB(0xFF, 0xFF, 0xFF), RGB(0x78, 0x7A, 0x88)};
const Palette kLight = {RGB(0xFF, 0xFF, 0xFF), RGB(0xB8, 0xB8, 0xC0), RGB(0x20, 0x20, 0x20), RGB(0x70, 0x70, 0x80),
                        RGB(0x35, 0x78, 0xD6), RGB(0xFF, 0xFF, 0xFF), RGB(0x90, 0x90, 0x98)};

int Scale(int v, int dpi) { return MulDiv(v, dpi, 96); }

void Fill(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

SIZE TextSize(HDC dc, const std::wstring& s) {
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    return sz;
}

}  // namespace

bool CandidateWindow::Ensure(const CandidateStyle& style) {
    style_ = style;
    if (!hwnd_) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc{sizeof(wc)};
            wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW | CS_IME;
            wc.lpfnWndProc = WndProc;
            wc.hInstance = g_hInst;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.lpszClassName = kClassName;
            if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
            registered = true;
        }
        hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kClassName, L"", WS_POPUP, 0, 0, 1,
                                1, nullptr, nullptr, g_hInst, this);
        if (!hwnd_) return false;
        // Windows 11：圓角（舊版 Windows 不支援就忽略）
        DWORD corner = 3;  // DWMWCP_ROUNDSMALL
        DwmSetWindowAttribute(hwnd_, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));
        HDC dc = GetDC(nullptr);
        dpi_ = GetDeviceCaps(dc, LOGPIXELSY);
        ReleaseDC(nullptr, dc);
    }
    COLORREF border = (style_.dark ? kDark : kLight).border;
    DwmSetWindowAttribute(hwnd_, 34 /*DWMWA_BORDER_COLOR*/, &border, sizeof(border));
    if (!font_ || fontSize_ != style_.fontSize) {
        if (font_) DeleteObject(font_);
        if (smallFont_) DeleteObject(smallFont_);
        fontSize_ = style_.fontSize;
        font_ = CreateFontW(-Scale(fontSize_, dpi_), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                            CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
        smallFont_ = CreateFontW(-Scale(std::max(11, fontSize_ * 2 / 3), dpi_), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                 DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    }
    return true;
}

void CandidateWindow::Destroy() {
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    if (font_) DeleteObject(font_);
    if (smallFont_) DeleteObject(smallFont_);
    font_ = smallFont_ = nullptr;
    fontSize_ = 0;
}

void CandidateWindow::Hide() {
    if (hwnd_) {
        KillTimer(hwnd_, kFlashTimer);
        ShowWindow(hwnd_, SW_HIDE);
    }
}

void CandidateWindow::HideUnlessFlashing() {
    if (kind_ != Kind::Flash) Hide();
}

HBITMAP CandidateWindow::Snapshot() {
    if (!hwnd_) return nullptr;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, std::max(1, width_), std::max(1, height_));
    HGDIOBJ old = SelectObject(mem, bmp);
    Paint(mem);
    SelectObject(mem, old);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return bmp;
}

void CandidateWindow::Present(const RECT& anchor) {
    Layout(anchor);
    if (offscreen) return;
    InvalidateRect(hwnd_, nullptr, TRUE);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd_);
}

void CandidateWindow::Show(const std::vector<std::wstring>& items, int pageStart, int pageSize, int selection,
                           const std::wstring& title, bool numbered, const RECT& anchor, const CandidateStyle& style) {
    if (!Ensure(style)) return;
    KillTimer(hwnd_, kFlashTimer);
    kind_ = Kind::Candidates;
    total_ = (int)items.size();
    pageStart_ = pageStart;
    pageSize_ = pageSize;
    sel_ = selection;
    title_ = title;
    numbered_ = numbered;
    items_.assign(items.begin() + std::min(pageStart, total_), items.begin() + std::min(pageStart + pageSize, total_));
    Present(anchor);
}

void CandidateWindow::ShowGrid(const std::vector<GridRow>& rows, int pageStart, int totalRows, int selection,
                               int columns, const std::wstring& title, bool expandable, const RECT& anchor,
                               const CandidateStyle& style) {
    if (!Ensure(style)) return;
    KillTimer(hwnd_, kFlashTimer);
    kind_ = Kind::Grid;
    grid_ = rows;
    pageStart_ = pageStart;
    gridTotal_ = totalRows;
    sel_ = selection;
    gridColumns_ = columns;
    expandable_ = expandable;
    int pages = std::max(1, (totalRows + 7) / 8);
    title_ = title + L" (" + std::to_wstring(pageStart / 8 + 1) + L"/" + std::to_wstring(pages) + L")";
    Present(anchor);
}

void CandidateWindow::LayoutGrid(HDC dc) {
    const int pad = Scale(6, dpi_);
    SelectObject(dc, font_);
    const int textH = TextSize(dc, L"國").cy;
    rowH_ = textH + Scale(6, dpi_);
    labelW_ = 0;
    int widest = 0;
    for (auto& r : grid_) {
        labelW_ = std::max<int>(labelW_, TextSize(dc, r.label).cx);
        for (auto& c : r.cells) widest = std::max<int>(widest, TextSize(dc, c).cx);
    }
    cellW_ = std::clamp(widest + pad * 2, textH * 3 / 2, textH * 4);
    moreW_ = expandable_ ? TextSize(dc, L">>").cx + pad * 2 : 0;
    SelectObject(dc, smallFont_);
    headerH_ = TextSize(dc, L"1").cy + pad;
    labelW_ = std::max<int>(labelW_ + pad * 2, TextSize(dc, title_).cx + pad * 2 - (expandable_ ? 0 : 0));
    if (labelW_ < pad * 2) labelW_ = pad * 2;
    width_ = labelW_ + cellW_ * gridColumns_ + moreW_ + pad;
    height_ = headerH_ + rowH_ * std::max<int>(1, (int)grid_.size()) + pad / 2;
}

void CandidateWindow::PaintGrid(HDC dc) {
    const Palette& pal = style_.dark ? kDark : kLight;
    const int pad = Scale(6, dpi_);
    // 標題列：左邊標題，右邊欄號 1~8
    SelectObject(dc, smallFont_);
    SetTextColor(dc, pal.dim);
    RECT tr{pad, pad / 2, labelW_, headerH_};
    DrawTextW(dc, title_.c_str(), (int)title_.size(), &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SetTextColor(dc, pal.number);
    for (int c = 0; c < gridColumns_; ++c) {
        wchar_t num[3] = {wchar_t(L'1' + c), 0};
        RECT nr{labelW_ + c * cellW_, pad / 2, labelW_ + (c + 1) * cellW_, headerH_};
        DrawTextW(dc, num, -1, &nr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, font_);
    for (int i = 0; i < (int)grid_.size(); ++i) {
        RECT row{Scale(2, dpi_), headerH_ + i * rowH_, width_ - Scale(2, dpi_), headerH_ + (i + 1) * rowH_};
        const bool selected = pageStart_ + i == sel_;
        if (selected) Fill(dc, row, pal.selBg);
        SetTextColor(dc, selected ? pal.selText : pal.text);
        RECT lr{pad, row.top, labelW_, row.bottom};
        DrawTextW(dc, grid_[i].label.c_str(), (int)grid_[i].label.size(), &lr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        for (int c = 0; c < (int)grid_[i].cells.size() && c < gridColumns_; ++c) {
            RECT cr{labelW_ + c * cellW_ + Scale(2, dpi_), row.top, labelW_ + (c + 1) * cellW_ - Scale(2, dpi_), row.bottom};
            const auto& t = grid_[i].cells[c];
            DrawTextW(dc, t.c_str(), (int)t.size(), &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        if (expandable_) {
            SetTextColor(dc, selected ? pal.selText : pal.dim);
            RECT mr{labelW_ + gridColumns_ * cellW_, row.top, width_ - pad, row.bottom};
            DrawTextW(dc, L">>", 2, &mr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

void CandidateWindow::Flash(const std::wstring& text, const RECT& anchor, const CandidateStyle& style) {
    if (!Ensure(style)) return;
    kind_ = Kind::Flash;
    text_ = text;
    Present(anchor);
    SetTimer(hwnd_, kFlashTimer, text.size() > 4 ? 1500 : 700, nullptr);
}

void CandidateWindow::ShowHint(const std::wstring& text, const RECT& anchor, const CandidateStyle& style) {
    if (!Ensure(style)) return;
    KillTimer(hwnd_, kFlashTimer);
    kind_ = Kind::Hint;
    text_ = text;
    Present(anchor);
}

void CandidateWindow::Layout(const RECT& anchor) {
    HDC dc = GetDC(hwnd_);
    HGDIOBJ old = SelectObject(dc, font_);
    const int pad = Scale(6, dpi_);
    const int rowH = TextSize(dc, L"國").cy + Scale(6, dpi_);
    itemRects_.clear();
    if (kind_ == Kind::Grid) {
        LayoutGrid(dc);
    } else if (kind_ != Kind::Candidates) {
        SIZE sz = TextSize(dc, text_);
        if (kind_ == Kind::Hint) {
            SelectObject(dc, smallFont_);
            sz = TextSize(dc, text_);
        }
        width_ = sz.cx + pad * 4;
        height_ = sz.cy + pad * 2;
    } else {
        SelectObject(dc, smallFont_);
        const int titleH = title_.empty() ? 0 : TextSize(dc, title_).cy + pad;
        const int titleW = title_.empty() ? 0 : TextSize(dc, title_).cx + pad * 2;
        const int footerH = total_ > pageSize_ ? TextSize(dc, L"1/9").cy + pad / 2 : 0;
        SelectObject(dc, font_);
        const int numW = numbered_ ? TextSize(dc, L"9.").cx + Scale(4, dpi_) : Scale(4, dpi_);
        int y = pad / 2 + titleH, x = Scale(2, dpi_);
        int maxW = 0;
        for (size_t i = 0; i < items_.size(); ++i) {
            int w = pad + numW + TextSize(dc, items_[i]).cx + pad;
            if (style_.vertical) {
                itemRects_.push_back({0, y, w, y + rowH});
                y += rowH;
                maxW = std::max(maxW, w);
            } else {
                itemRects_.push_back({x, y, x + w, y + rowH});
                x += w;
                maxW = x;
            }
        }
        if (style_.vertical) {
            width_ = std::max({maxW + Scale(4, dpi_), titleW, Scale(90, dpi_)});
            for (auto& r : itemRects_) { r.left = Scale(2, dpi_); r.right = width_ - Scale(2, dpi_); }
            height_ = y + pad / 2 + footerH;
        } else {
            width_ = std::max({maxW + Scale(2, dpi_) + (footerH ? Scale(40, dpi_) : 0), titleW, Scale(90, dpi_)});
            height_ = pad / 2 + titleH + rowH + pad / 2;
        }
        if (items_.empty()) height_ = std::max(height_, titleH + pad);
    }
    SelectObject(dc, old);
    ReleaseDC(hwnd_, dc);

    // 預設放在文字下方；超出螢幕就翻到上方
    HMONITOR mon = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT& wa = mi.rcWork;
    int x = anchor.left, y = anchor.bottom + Scale(2, dpi_);
    if (y + height_ > wa.bottom) y = anchor.top - height_ - Scale(2, dpi_);
    if (x + width_ > wa.right) x = wa.right - width_;
    x = std::max<int>(x, wa.left);
    y = std::max<int>(y, wa.top);
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width_, height_, SWP_NOACTIVATE);
}

void CandidateWindow::Paint(HDC dc) {
    const Palette& pal = style_.dark ? kDark : kLight;
    RECT rc{0, 0, width_, height_};
    Fill(dc, rc, pal.bg);
    HBRUSH border = CreateSolidBrush(pal.border);
    FrameRect(dc, &rc, border);
    DeleteObject(border);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, font_);
    const int pad = Scale(6, dpi_);
    if (kind_ == Kind::Grid) {
        PaintGrid(dc);
        SelectObject(dc, old);
        return;
    }
    if (kind_ != Kind::Candidates) {
        if (kind_ == Kind::Hint) SelectObject(dc, smallFont_);
        SetTextColor(dc, kind_ == Kind::Hint ? pal.number : pal.text);
        DrawTextW(dc, text_.c_str(), (int)text_.size(), &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        return;
    }
    if (!title_.empty()) {
        SelectObject(dc, smallFont_);
        SetTextColor(dc, pal.dim);
        RECT tr{pad, pad / 2, width_ - pad, pad / 2 + TextSize(dc, title_).cy};
        DrawTextW(dc, title_.c_str(), (int)title_.size(), &tr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, font_);
    }
    const int numW = numbered_ ? TextSize(dc, L"9.").cx + Scale(4, dpi_) : Scale(4, dpi_);
    for (int i = 0; i < (int)items_.size(); ++i) {
        RECT row = itemRects_[i];
        bool selected = pageStart_ + i == sel_;
        if (selected) Fill(dc, row, pal.selBg);
        if (numbered_) {
            wchar_t label[4] = {wchar_t(L'1' + i), L'.', 0};
            RECT lr = row;
            lr.left += pad;
            SetTextColor(dc, selected ? pal.selText : pal.number);
            DrawTextW(dc, label, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        RECT tr = row;
        tr.left += pad + numW;
        SetTextColor(dc, selected ? pal.selText : pal.text);
        DrawTextW(dc, items_[i].c_str(), (int)items_[i].size(), &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if (total_ > pageSize_) {
        SelectObject(dc, smallFont_);
        SetTextColor(dc, pal.dim);
        int pages = (total_ + pageSize_ - 1) / pageSize_;
        std::wstring f = std::to_wstring(pageStart_ / pageSize_ + 1) + L"/" + std::to_wstring(pages);
        RECT fr{0, 0, width_ - pad, height_ - pad / 2};
        DrawTextW(dc, f.c_str(), (int)f.size(), &fr, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE);
    }
    SelectObject(dc, old);
}

int CandidateWindow::HitTest(POINT pt) const {
    for (int i = 0; i < (int)itemRects_.size(); ++i)
        if (PtInRect(&itemRects_[i], pt)) return pageStart_ + i;
    return -1;
}

LRESULT CALLBACK CandidateWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    CandidateWindow* self = reinterpret_cast<CandidateWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
            break;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            if (self) {
                // 雙緩衝避免閃爍
                HDC mem = CreateCompatibleDC(dc);
                HBITMAP bmp = CreateCompatibleBitmap(dc, std::max(1, self->width_), std::max(1, self->height_));
                HGDIOBJ ob = SelectObject(mem, bmp);
                self->Paint(mem);
                BitBlt(dc, 0, 0, self->width_, self->height_, mem, 0, 0, SRCCOPY);
                SelectObject(mem, ob);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN:
            if (self && self->kind_ == Kind::Grid && self->onPickCell) {
                POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
                int row = (pt.y - self->headerH_) / std::max(1, self->rowH_);
                if (pt.y >= self->headerH_ && row >= 0 && row < (int)self->grid_.size()) {
                    int col = pt.x < self->labelW_ ? -1 : (pt.x - self->labelW_) / std::max(1, self->cellW_);
                    if (col >= self->gridColumns_) col = -1;  // >>
                    self->onPickCell(self->pageStart_ + row, col);
                }
                return 0;
            }
            if (self && self->kind_ == Kind::Candidates && self->onPick) {
                int idx = self->HitTest(POINT{(short)LOWORD(lp), (short)HIWORD(lp)});
                if (idx >= 0) self->onPick(idx);
            }
            return 0;
        case WM_TIMER:
            if (wp == kFlashTimer && self) {
                KillTimer(hwnd, kFlashTimer);
                self->kind_ = Kind::Candidates;
                ShowWindow(hwnd, SW_HIDE);
            }
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace rrtsf
