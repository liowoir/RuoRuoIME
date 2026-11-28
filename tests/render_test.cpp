// 把候選窗／符號表畫成 PNG（不顯示任何視窗），用來檢查外觀。
// 用法: render_test <dict> <userDir> <outDir>
#include <windows.h>
#include <gdiplus.h>

#include <string>

#include "../src/engine/Engine.h"
#include "../src/tsf/CandidateWindow.h"

namespace rrtsf {
HINSTANCE g_hInst = GetModuleHandleW(nullptr);
}

using namespace rrtsf;

static std::wstring Wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

static void SavePng(HBITMAP bmp, const std::wstring& path) {
    CLSID png{};
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    std::string buf(size, '\0');
    auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buf.data());
    Gdiplus::GetImageEncoders(num, size, enc);
    for (UINT i = 0; i < num; ++i)
        if (wcscmp(enc[i].MimeType, L"image/png") == 0) png = enc[i].Clsid;
    Gdiplus::Bitmap b(bmp, nullptr);
    b.Save(path.c_str(), &png);
}

static void Grid(CandidateWindow& w, rr::Engine& eng, const std::wstring& out, const CandidateStyle& st) {
    const auto& all = eng.GridRows();
    const int start = eng.GridPageStart();
    std::vector<GridRow> rows;
    for (int i = start; i < (int)all.size() && i < start + rr::Engine::kGridRows; ++i) rows.push_back({all[i].label, all[i].cells});
    RECT rc{100, 100, 100, 120};
    w.ShowGrid(rows, start, (int)all.size(), eng.GridSelection(), rr::Engine::kGridCols, eng.CandidateTitle(),
               eng.GridExpandable(), rc, st);
    HBITMAP b = w.Snapshot();
    SavePng(b, out);
    DeleteObject(b);
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    Gdiplus::GdiplusStartupInput gi;
    ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token, &gi, nullptr);
    rr::Dictionary dict;
    dict.Open(argv[1]);
    rr::Engine eng;
    eng.Init(&dict, argv[2]);
    std::wstring out = argv[3];
    CandidateStyle dark{20, true, true}, light{20, true, false};
    CandidateWindow w;
    w.offscreen = true;

    eng.OpenSymbolTable();
    Grid(w, eng, out + L"\\grid_categories.png", dark);
    rr::KeyEvent down;
    down.vk = VK_DOWN;
    eng.ProcessKey(down);
    eng.ProcessKey(down);
    Grid(w, eng, out + L"\\grid_selected_row3.png", dark);
    rr::KeyEvent right;
    right.vk = VK_RIGHT;
    eng.ProcessKey(right);
    Grid(w, eng, out + L"\\grid_expanded.png", light);

    // 一般候選窗
    RECT rc{100, 100, 100, 120};
    w.Show({L"你好", L"妳好", L"擬好", L"你", L"妳", L"擬"}, 0, 9, 0, L"", true, rc, dark);
    HBITMAP b = w.Snapshot();
    SavePng(b, out + L"\\candidates.png");
    DeleteObject(b);
    w.Destroy();
    Gdiplus::GdiplusShutdown(token);
    return 0;
}
