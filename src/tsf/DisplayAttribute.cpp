#include "DisplayAttribute.h"

#include <new>

#include "Globals.h"

namespace rrtsf {

DisplayAttributeInfo::DisplayAttributeInfo(int which) : which_(which) { DllAddRef(); }
DisplayAttributeInfo::~DisplayAttributeInfo() { DllRelease(); }

STDMETHODIMP DisplayAttributeInfo::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfDisplayAttributeInfo)) {
        *ppv = static_cast<ITfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}
STDMETHODIMP_(ULONG) DisplayAttributeInfo::AddRef() { return InterlockedIncrement(&ref_); }
STDMETHODIMP_(ULONG) DisplayAttributeInfo::Release() {
    LONG r = InterlockedDecrement(&ref_);
    if (r == 0) delete this;
    return r;
}

STDMETHODIMP DisplayAttributeInfo::GetGUID(GUID* guid) {
    if (!guid) return E_INVALIDARG;
    *guid = which_ ? GUID_RuoRuoDisplayAttributeTarget : GUID_RuoRuoDisplayAttributeInput;
    return S_OK;
}

STDMETHODIMP DisplayAttributeInfo::GetDescription(BSTR* desc) {
    if (!desc) return E_INVALIDARG;
    *desc = SysAllocString(which_ ? L"若若輸入法選取" : L"若若輸入法組字");
    return *desc ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP DisplayAttributeInfo::GetAttributeInfo(TF_DISPLAYATTRIBUTE* attr) {
    if (!attr) return E_INVALIDARG;
    attr->crText.type = TF_CT_NONE;
    attr->crBk.type = TF_CT_NONE;
    attr->lsStyle = TF_LS_DOT;
    attr->fBoldLine = FALSE;
    attr->crLine.type = TF_CT_NONE;
    attr->bAttr = TF_ATTR_INPUT;
    if (which_) {  // 選取：反白＋粗底線（不支援顏色的程式至少會畫粗底線）
        attr->crText.type = TF_CT_COLORREF;
        attr->crText.cr = RGB(0xFF, 0xFF, 0xFF);
        attr->crBk.type = TF_CT_COLORREF;
        attr->crBk.cr = RGB(0x3D, 0x6F, 0xD8);
        attr->lsStyle = TF_LS_SOLID;
        attr->fBoldLine = TRUE;
        attr->bAttr = TF_ATTR_TARGET_CONVERTED;
    }
    return S_OK;
}

EnumDisplayAttributeInfo::EnumDisplayAttributeInfo() { DllAddRef(); }
EnumDisplayAttributeInfo::~EnumDisplayAttributeInfo() { DllRelease(); }

STDMETHODIMP EnumDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IEnumTfDisplayAttributeInfo)) {
        *ppv = static_cast<IEnumTfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}
STDMETHODIMP_(ULONG) EnumDisplayAttributeInfo::AddRef() { return InterlockedIncrement(&ref_); }
STDMETHODIMP_(ULONG) EnumDisplayAttributeInfo::Release() {
    LONG r = InterlockedDecrement(&ref_);
    if (r == 0) delete this;
    return r;
}

STDMETHODIMP EnumDisplayAttributeInfo::Clone(IEnumTfDisplayAttributeInfo** out) {
    if (!out) return E_INVALIDARG;
    auto* e = new (std::nothrow) EnumDisplayAttributeInfo();
    if (!e) return E_OUTOFMEMORY;
    e->index_ = index_;
    *out = e;
    return S_OK;
}

STDMETHODIMP EnumDisplayAttributeInfo::Next(ULONG count, ITfDisplayAttributeInfo** info, ULONG* fetched) {
    if (!info) return E_INVALIDARG;
    ULONG n = 0;
    while (n < count && index_ < 2) {
        info[n] = new (std::nothrow) DisplayAttributeInfo((int)index_);
        if (!info[n]) return E_OUTOFMEMORY;
        ++n;
        ++index_;
    }
    if (fetched) *fetched = n;
    return n == count ? S_OK : S_FALSE;
}

STDMETHODIMP EnumDisplayAttributeInfo::Skip(ULONG count) {
    ULONG left = 2 - index_;
    ULONG skip = count < left ? count : left;
    index_ += skip;
    return skip == count ? S_OK : S_FALSE;
}

}  // namespace rrtsf
