// DLL 進入點、class factory 與全域資源。
#include <windows.h>
#include <shlobj.h>

#include <mutex>
#include <new>

#include "../engine/Dictionary.h"
#include "Globals.h"
#include "Register.h"
#include "TextService.h"

namespace rrtsf {

HINSTANCE g_hInst = nullptr;
LONG g_objectCount = 0;

const CLSID CLSID_RuoRuoTextService = {0x135359bf, 0x477f, 0x42c3, {0xb8, 0xe5, 0xac, 0xce, 0x48, 0xb0, 0x0d, 0xb5}};
const GUID GUID_RuoRuoProfile = {0x0f27f21f, 0xc366, 0x4b28, {0x86, 0x6c, 0x45, 0xfe, 0x6f, 0x10, 0x81, 0x2e}};
const GUID GUID_RuoRuoDisplayAttributeInput = {0x3b5eb67f, 0x3af1, 0x4b47, {0xa5, 0xe7, 0x8e, 0xe8, 0x2c, 0xc6, 0x30, 0x65}};

const GUID GUID_RuoRuoDisplayAttributeTarget = {0xfb846501, 0x9390, 0x46ef, {0x96, 0xa1, 0x1e, 0x60, 0x57, 0xce, 0x77, 0x09}};
const GUID GUID_RuoRuoPreservedSymbol = {0xc7aacf9b, 0x84c0, 0x47ec, {0x9c, 0x35, 0x76, 0xc8, 0x2e, 0x75, 0xb8, 0xda}};
const GUID GUID_RuoRuoPreservedRepair = {0x5ebe82a9, 0xca92, 0x4c77, {0xab, 0xd4, 0xb2, 0x45, 0x57, 0xc1, 0xec, 0x61}};
const GUID GUID_RuoRuoPreservedSettings = {0x4d51c551, 0x0852, 0x4c86, {0xb1, 0x6e, 0xc5, 0xae, 0x38, 0x7c, 0xa8, 0x6d}};

std::wstring ModuleDir() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_hInst, path, MAX_PATH);
    std::wstring s(path);
    return s.substr(0, s.find_last_of(L'\\'));
}

const rr::Dictionary* SharedDictionary() {
    static rr::Dictionary* dict = new (std::nothrow) rr::Dictionary();
    static std::mutex mu;
    // 上次沒開成功（例如更新時檔案正被換掉）就再試一次；開過的不會重開，讀取中的執行緒不受影響
    std::lock_guard<std::mutex> lock(mu);
    if (dict && !dict->IsOpen()) dict->Open(ModuleDir() + L"\\ruoruo.dict");
    return dict;
}

std::wstring UserDataDir() {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p)) && p) dir = std::wstring(p) + L"\\RuoRuoIME";
    CoTaskMemFree(p);
    return dir;
}

class ClassFactory : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            DllAddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { DllAddRef(); return 2; }
    STDMETHODIMP_(ULONG) Release() override { DllRelease(); return 1; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (!ppv) return E_INVALIDARG;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        TextService* ts = new (std::nothrow) TextService();
        if (!ts) return E_OUTOFMEMORY;
        HRESULT hr = ts->QueryInterface(riid, ppv);
        ts->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) DllAddRef(); else DllRelease();
        return S_OK;
    }
};

ClassFactory g_factory;

}  // namespace rrtsf

using namespace rrtsf;

STDAPI DllUnregisterServer();

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hInst;
        DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (!ppv) return E_INVALIDARG;
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, CLSID_RuoRuoTextService)) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, ppv);
}

STDAPI DllCanUnloadNow() { return g_objectCount <= 0 ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    if (!RegisterServer() || !RegisterProfiles() || !RegisterCategories()) {
        DllUnregisterServer();
        return E_FAIL;
    }
    return S_OK;
}

STDAPI DllUnregisterServer() {
    UnregisterProfiles();
    UnregisterCategories();
    UnregisterServer();
    return S_OK;
}
