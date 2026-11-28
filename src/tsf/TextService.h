#pragma once
// 若若輸入法的 TSF text service：接收按鍵、管理組字區與候選窗。
#include <windows.h>
#include <ctffunc.h>
#include <msctf.h>

#include <functional>
#include <string>

#include "../engine/Engine.h"
#include "CandidateWindow.h"

namespace rrtsf {

class LangBarButton;

class TextService : public ITfTextInputProcessorEx,
                    public ITfThreadMgrEventSink,
                    public ITfKeyEventSink,
                    public ITfCompositionSink,
                    public ITfDisplayAttributeProvider,
                    public ITfThreadFocusSink,
                    public ITfCompartmentEventSink,
                    public ITfFnConfigure {
public:
    TextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor(Ex)
    STDMETHODIMP Activate(ITfThreadMgr* tm, TfClientId id) override { return ActivateEx(tm, id, 0); }
    STDMETHODIMP ActivateEx(ITfThreadMgr* tm, TfClientId id, DWORD flags) override;
    STDMETHODIMP Deactivate() override;

    // ITfThreadMgrEventSink
    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
    STDMETHODIMP OnSetFocus(ITfDocumentMgr* focus, ITfDocumentMgr* prev) override;
    STDMETHODIMP OnPushContext(ITfContext*) override { return S_OK; }
    STDMETHODIMP OnPopContext(ITfContext*) override { return S_OK; }

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL) override { return S_OK; }
    STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wp, LPARAM lp, BOOL* eaten) override;
    STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wp, LPARAM lp, BOOL* eaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wp, LPARAM lp, BOOL* eaten) override;
    STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wp, LPARAM lp, BOOL* eaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID guid, BOOL* eaten) override;

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ec, ITfComposition* comp) override;

    // ITfDisplayAttributeProvider
    STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** out) override;
    STDMETHODIMP GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** out) override;

    // ITfThreadFocusSink
    STDMETHODIMP OnSetThreadFocus() override { return S_OK; }
    STDMETHODIMP OnKillThreadFocus() override;

    // ITfCompartmentEventSink：程式或 Ctrl+空白鍵 關掉輸入法時，讓工作列的中/英跟著變
    STDMETHODIMP OnChange(REFGUID guid) override;

    // ITfFnConfigure（Windows 設定裡輸入法的「選項」按鈕）
    STDMETHODIMP GetDisplayName(BSTR* name) override;
    STDMETHODIMP Show(HWND parent, LANGID langid, REFGUID profile) override;

    // 工作列顯示用：中文模式而且輸入法沒被關掉
    bool IsChinese() const { return engine_.ChineseMode() && OpenCloseOn(); }
    // allowReopen：輸入法被關掉時要不要重新打開（只有點工作列「中/英」才允許；
    // Shift 不行，否則遊戲刻意關掉輸入法時按 Shift 會把注音叫回來）
    void ToggleMode(ITfContext* pic, bool allowReopen = false);

private:
    ~TextService();

    bool KeyboardUsable(ITfContext* pic) const;
    // 英文模式但上一段中文還沒寫進程式（只在剛切換的 3 秒內認 composition，避免殘留的組字一直吃掉英文）
    bool FlushPending() const {
        return !engine_.ChineseMode() &&
               (engine_.HasPendingCommit() || (composition_ && GetTickCount() - toggleTick_ < 3000));
    }
    bool OpenCloseOn() const;
    // 修復快捷鍵：把所有狀態重設，並記錄當下狀態到 repair.log
    void Repair(ITfContext* pic);
    void LogState(ITfContext* pic, const wchar_t* reason);
    rr::KeyEvent MakeKey(WPARAM wp, LPARAM lp) const;
    void TrackShift(WPARAM wp, bool down);
    // 依 engine 狀態更新組字區與候選窗；flash 非空時在游標旁顯示提示
    void UpdateUI(ITfContext* pic, bool sync, const std::wstring& flash = L"");
    HRESULT DoUpdate(TfEditCookie ec, ITfContext* pic, const std::wstring& flash);
    bool StartComposition(TfEditCookie ec, ITfContext* pic);
    void EndComposition(TfEditCookie ec, ITfContext* pic);
    void SetAttribute(TfEditCookie ec, ITfContext* pic, ITfRange* range, bool on, TfGuidAtom atom = TF_INVALID_GUIDATOM);
    bool CaretRect(TfEditCookie ec, ITfContext* pic, int caret, RECT& rc);
    // 焦點離開時把組字內容送出
    void FinishComposition();
    ITfContext* FocusedContext() const;
    void SetLastContext(ITfContext* pic);
    void SetOpenCloseCompartment(bool open);

    LONG ref_ = 1;
    ITfThreadMgr* threadMgr_ = nullptr;
    TfClientId clientId_ = TF_CLIENTID_NULL;
    DWORD threadMgrCookie_ = TF_INVALID_COOKIE;
    DWORD threadFocusCookie_ = TF_INVALID_COOKIE;
    bool keySinkAdvised_ = false;
    ITfComposition* composition_ = nullptr;
    ITfContext* lastContext_ = nullptr;
    LangBarButton* langBar_ = nullptr;
    TfGuidAtom attrAtom_ = TF_INVALID_GUIDATOM;
    TfGuidAtom attrAtomTarget_ = TF_INVALID_GUIDATOM;
    bool symbolKeyPreserved_ = false;
    TF_PRESERVEDKEY repairKey_{};
    bool repairKeyPreserved_ = false;
    TF_PRESERVEDKEY settingsKey_{};
    bool settingsKeyPreserved_ = false;
    std::wstring repairHotkeyText_ = L"Ctrl+Alt+R";   // 右鍵選單上顯示用
    std::wstring settingsHotkeyText_ = L"Ctrl+Alt+S";
    DWORD openCloseCookie_ = TF_INVALID_COOKIE;
    DWORD toggleTick_ = 0;
    CandidateWindow cand_;
    rr::Engine engine_;
    bool shiftPending_ = false;
    DWORD shiftDownTick_ = 0;
};

}  // namespace rrtsf
