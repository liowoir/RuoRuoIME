#pragma once
// 若若輸入法核心：與 TSF 無關的組字狀態機，可以單獨用 engine_cli 測試。
#include <string>
#include <unordered_map>
#include <vector>

#include "Bopomofo.h"
#include "Converter.h"
#include "Dictionary.h"
#include "Settings.h"
#include "UserModel.h"

namespace rr {

struct KeyEvent {
    unsigned vk = 0;
    wchar_t ch = 0;  // ToUnicode 的結果（含 Shift/CapsLock 效果），沒有就 0
    bool shift = false, ctrl = false, alt = false, capsLock = false;
};

class Engine {
public:
    // dict 由呼叫端持有（整個行程共用一份 memory map）；dataDir 放 ts.txt
    void Init(const Dictionary* dict, const std::wstring& userDir, const std::wstring& dataDir = L"");
    Settings& Config() { return cfg_; }
    // 設定檔或使用者資料被其他程式改過就重新載入
    void ReloadIfChanged();
    // 修復用：清掉所有狀態、強制重新讀取設定與使用者資料
    void ForceReload();
    UserModel& User() { return user_; }

    bool ChineseMode() const { return chinese_; }
    void SetChineseMode(bool on);  // 切換時有組字就直接送出
    bool FullWidth() const { return fullWidth_; }
    bool Simplified() const { return simplified_; }

    // 不改變狀態，只判斷這個鍵要不要吃掉（給 OnTestKeyDown 用）
    bool TestKey(const KeyEvent& k) const;
    // 處理按鍵；回傳 true 表示吃掉
    bool ProcessKey(const KeyEvent& k);
    // Alt+` 開符號表
    void OpenSymbolTable();

    bool IsComposing() const { return !readings_.empty() || !syl_.Empty() || mode_ != Mode::Normal; }
    std::wstring Composition() const;
    int Caret() const;  // 以 wchar 計
    // Shift+方向鍵選取的範圍（wchar），沒有選取回傳 false
    bool Selection(int& start, int& end) const;
    // 取走待送出的文字（繁簡轉換在這裡做）
    std::wstring TakeCommit();
    bool HasPendingCommit() const { return !commit_.empty(); }
    // 英文模式下、前面的中文還沒真正寫進程式時，英文字母先排在中文後面一起送出，順序才不會亂
    void TypeThrough(wchar_t ch);
    // 取走要提示使用者的訊息（加詞、全半形切換…）
    std::wstring TakeNotice();
    // 長句聯想提示（按 → 開啟）
    const std::wstring& Hint() const { return hint_; }
    // 焦點離開等情況：把組字內容全部轉成待送出文字
    void CommitAll();
    void Reset();

    bool CandidatesOpen() const { return candOpen_; }
    const std::vector<std::wstring>& Candidates() const { return candText_; }
    int CandidateSelection() const { return candSel_; }
    int CandidatePageStart() const { return candSel_ / cfg_.pageSize * cfg_.pageSize; }
    int PageSize() const { return cfg_.pageSize; }
    std::wstring CandidateTitle() const;
    bool CandidateNumbered() const;  // 候選前面要不要顯示 1–9
    // 給 UI 用滑鼠點選
    void SelectCandidate(int index);

    // 符號表（表格：每列一個分類，後面預覽前 8 個符號；展開分類後每列 8 個符號）
    static constexpr int kGridRows = 8, kGridCols = 8;
    struct GridRow { std::wstring label; std::vector<std::wstring> cells; int category; };
    bool GridOpen() const { return mode_ == Mode::Symbol; }
    const std::vector<GridRow>& GridRows() const { return grid_; }
    int GridSelection() const { return gridSel_; }
    int GridPageStart() const { return gridSel_ / kGridRows * kGridRows; }
    bool GridExpandable() const { return symbolCat_ == -1; }  // 分類清單：每列後面有 >>
    // col = -1 表示展開該列的分類
    void PickGridCell(int row, int col);

    // 匯入舊輸入法打字紀錄用：模擬使用者打出 syllables 並改成 text，回傳學到幾處
    int Replay(const std::vector<std::wstring>& syllables, const std::wstring& text);

private:
    enum class Mode { Normal, Symbol, Template, Idiom, Memory, Number, LongPhrase };
    enum class Kind { Phrase, NearSound, Category, Symbol, Template, Insert, Readings, Long, ReplaceLiteral };
    struct Reading {
        std::wstring key;   // 詞庫鍵；字面字元以 '\x01' 開頭
        bool literal = false;
        std::wstring text;  // 字面字元的內容
    };
    struct Fixed { int start, len; std::wstring text; };
    struct Node { int start, len; std::wstring text; float score; };
    struct Cand {
        Kind kind;
        std::wstring label, text;
        int start = -1, len = 0;  // Phrase/NearSound 的範圍；Category 的分類索引
        std::wstring key;         // NearSound 的新讀音；Readings 的讀音串
    };

    bool ProcessKeyImpl(const KeyEvent& k);
    bool HandleCandidateKey(const KeyEvent& k);
    bool HandleSelectionKey(const KeyEvent& k);
    void HandleModeKey(const KeyEvent& k);
    bool Navigate(const KeyEvent& k);
    void EnterMode(Mode m);
    void ExitMode();
    void RefreshModeCandidates();
    void ShowCandidates(std::vector<Cand> c);
    void BuildGrid();
    void HandleGridKey(const KeyEvent& k);
    void InsertSymbol(const std::wstring& s);

    void InsertReading(const Reading& r);
    void DeleteReading(int index);
    void InsertLiteral(const std::wstring& text);
    void InsertPunctuation(const std::wstring& p);
    void InsertText(const std::wstring& text);
    void InsertReadingsFixed(const std::wstring& key, const std::wstring& text);
    void Walk();
    void AutoCommit();
    bool OpenCandidates();
    bool OpenNearSound();
    bool OpenSimilarSymbols(int p);
    void CloseCandidates();
    void Choose(const Cand& c);
    void LearnSelection(int start, int len, const std::wstring& text);
    void TogglePhrase(int start, int len);
    void AddSelectedPhrase(bool remove);
    void RecordHistory();
    void UpdateHint();

    std::wstring SpanKey(int start, int len) const;
    std::wstring SpanText(int start, int len) const;
    bool MatchBefore(int i, const std::wstring& prev) const;
    bool MatchAfter(int end, const std::wstring& next) const;
    bool ApplyContext(int i, int len, Node& node) const;
    void NeighborKeys(int start, int len, std::wstring& prev, std::wstring& next) const;
    bool SpanHasLiteral(int start, int len) const;
    bool BestFor(int start, int len, std::wstring& text, float& score);
    void CandidatesFor(const std::wstring& key, std::vector<std::wstring>& out);
    std::wstring ConvertedText() const;
    std::wstring ModePrompt() const;
    wchar_t Punctuation(const KeyEvent& k) const;
    bool IsBpmfKey(const KeyEvent& k) const;
    static bool IsNumpadLiteral(unsigned vk, wchar_t& out);

    const Dictionary* dict_ = nullptr;
    UserModel user_;
    Settings cfg_;
    std::wstring settingsPath_, dataDir_;
    unsigned long long settingsTime_ = 0;
    Converter conv_;
    bool chinese_ = true, fullWidth_ = false, simplified_ = false;

    SyllableComposer syl_;
    std::vector<Reading> readings_;
    std::vector<Fixed> fixed_;
    std::vector<Node> path_;
    std::vector<std::wstring> perReading_;  // 每個讀音對應的輸出文字
    int cursor_ = 0;                        // 以讀音計
    int selAnchor_ = -1;                    // Shift+方向鍵選取的起點（讀音），-1 表示沒有選取
    std::wstring commit_, notice_, hint_;
    unsigned lastVk_ = 0;

    Mode mode_ = Mode::Normal;
    std::wstring filter_;  // 範本代碼 / 快打首碼 / 數字算式
    int symbolCat_ = -1;   // 符號表：-1 為分類清單，-2 為最近使用
    std::vector<GridRow> grid_;
    int gridSel_ = 0, gridCatSel_ = 0;
    bool nearSound_ = false;

    bool candOpen_ = false;
    std::vector<Cand> cand_;
    std::vector<std::wstring> candText_;
    int candSel_ = 0;

    struct Best { std::wstring text; float score; bool found; };
    std::unordered_map<std::wstring, Best> bestCache_;
};

}  // namespace rr
