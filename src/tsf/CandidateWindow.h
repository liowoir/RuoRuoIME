#pragma once
// 候選字視窗：不搶焦點的 popup，在宿主程式的 UI 執行緒上建立。
// 也用來顯示短暫提示（中/英、加詞成功…）與長句聯想提示。
#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace rrtsf {

struct GridRow {
    std::wstring label;
    std::vector<std::wstring> cells;
};

struct CandidateStyle {
    int fontSize = 20;
    bool vertical = true;
    bool dark = true;
};

class CandidateWindow {
public:
    ~CandidateWindow() { Destroy(); }
    void Show(const std::vector<std::wstring>& items, int pageStart, int pageSize, int selection,
              const std::wstring& title, bool numbered, const RECT& anchor, const CandidateStyle& style);
    // 符號表：rows 是這一頁的列；expandable 時每列後面畫 >>
    void ShowGrid(const std::vector<GridRow>& rows, int pageStart, int totalRows, int selection, int columns,
                  const std::wstring& title, bool expandable, const RECT& anchor, const CandidateStyle& style);
    // 短暫提示，約一秒後自動消失
    void Flash(const std::wstring& text, const RECT& anchor, const CandidateStyle& style);
    // 持續顯示的一行提示（長句聯想）
    void ShowHint(const std::wstring& text, const RECT& anchor, const CandidateStyle& style);
    void Hide();
    // 正在顯示短暫提示時不要關掉
    void HideUnlessFlashing();
    void Destroy();
    bool Visible() const { return hwnd_ && IsWindowVisible(hwnd_); }
    // 滑鼠點選候選（絕對索引）
    std::function<void(int)> onPick;
    // 滑鼠點符號表（絕對列、欄；欄 -1 表示點分類名稱或 >>）
    std::function<void(int, int)> onPickCell;
    // 測試用：不顯示視窗，只把目前內容畫成點陣圖（呼叫端負責 DeleteObject）
    bool offscreen = false;
    HBITMAP Snapshot();

private:
    enum class Kind { Candidates, Flash, Hint, Grid };
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    bool Ensure(const CandidateStyle& style);
    void Layout(const RECT& anchor);
    void Paint(HDC dc);
    int HitTest(POINT pt) const;
    void LayoutGrid(HDC dc);
    void PaintGrid(HDC dc);
    void Present(const RECT& anchor);

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr, smallFont_ = nullptr;
    int fontSize_ = 0;
    int dpi_ = 96;
    CandidateStyle style_;
    Kind kind_ = Kind::Candidates;
    std::vector<std::wstring> items_;
    std::vector<RECT> itemRects_;
    std::wstring title_, text_;
    bool numbered_ = true;
    int pageStart_ = 0, pageSize_ = 9, sel_ = 0, total_ = 0;
    int width_ = 0, height_ = 0;
    // 符號表
    std::vector<GridRow> grid_;
    int gridColumns_ = 8, gridTotal_ = 0, labelW_ = 0, cellW_ = 0, moreW_ = 0, rowH_ = 0, headerH_ = 0;
    bool expandable_ = false;
};

}  // namespace rrtsf
