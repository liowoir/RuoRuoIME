#pragma once
// 工作列輸入指示器上的「中/英」按鈕（GUID_LBI_INPUTMODE），點一下切換模式。
#include <windows.h>
#include <msctf.h>
#include <ctffunc.h>
#include <olectl.h>

#include <functional>
#include <string>
#include <vector>

namespace rrtsf {

// 右鍵選單的項目（id 0 = 分隔線；grayed = 只顯示不能點，例如版本號）
struct LangBarMenuItem {
    UINT id;
    std::wstring text;
    bool grayed = false;
};

class LangBarButton : public ITfLangBarItemButton, public ITfSource {
public:
    LangBarButton(std::function<bool()> isChinese, std::function<void()> toggle,
                  std::function<std::vector<LangBarMenuItem>()> menu, std::function<void(UINT)> command);

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;
    // ITfLangBarItem
    STDMETHODIMP GetInfo(TF_LANGBARITEMINFO* info) override;
    STDMETHODIMP GetStatus(DWORD* status) override;
    STDMETHODIMP Show(BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP GetTooltipString(BSTR* tip) override;
    // ITfLangBarItemButton
    STDMETHODIMP OnClick(TfLBIClick click, POINT pt, const RECT* area) override;
    STDMETHODIMP InitMenu(ITfMenu* menu) override;
    STDMETHODIMP OnMenuSelect(UINT id) override;
    STDMETHODIMP GetIcon(HICON* icon) override;
    STDMETHODIMP GetText(BSTR* text) override;
    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown* punk, DWORD* cookie) override;
    STDMETHODIMP UnadviseSink(DWORD cookie) override;

    void Update();

private:
    ~LangBarButton();
    LONG ref_ = 1;
    ITfLangBarItemSink* sink_ = nullptr;
    std::function<bool()> isChinese_;
    std::function<void()> toggle_;
    std::function<std::vector<LangBarMenuItem>()> menu_;
    std::function<void(UINT)> command_;
};

}  // namespace rrtsf
