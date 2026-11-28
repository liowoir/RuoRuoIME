// COM 與 TSF 輸入法設定檔註冊（regsvr32 呼叫）。
#include "Register.h"

#include <windows.h>
#include <msctf.h>

#include <string>

#include "Globals.h"

namespace rrtsf {

namespace {

const GUID kCategories[] = {
    GUID_TFCAT_TIP_KEYBOARD,
    GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER,
    GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT,
    GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT,
    GUID_TFCAT_TIPCAP_INPUTMODECOMPARTMENT,
};

std::wstring ClsidKey() {
    wchar_t clsid[64];
    StringFromGUID2(CLSID_RuoRuoTextService, clsid, 64);
    return std::wstring(L"CLSID\\") + clsid;
}

std::wstring ModulePath() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(g_hInst, path, MAX_PATH);
    return path;
}

bool SetString(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                          DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

}  // namespace

bool RegisterServer() {
    HKEY key = nullptr, inproc = nullptr;
    bool ok = false;
    if (RegCreateKeyExW(HKEY_CLASSES_ROOT, ClsidKey().c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) ==
        ERROR_SUCCESS) {
        SetString(key, nullptr, kDisplayName);
        if (RegCreateKeyExW(key, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &inproc, nullptr) ==
            ERROR_SUCCESS) {
            ok = SetString(inproc, nullptr, ModulePath()) && SetString(inproc, L"ThreadingModel", L"Apartment");
            RegCloseKey(inproc);
        }
        RegCloseKey(key);
    }
    return ok;
}

void UnregisterServer() { RegDeleteTreeW(HKEY_CLASSES_ROOT, ClsidKey().c_str()); }

bool RegisterProfiles() {
    ITfInputProcessorProfileMgr* mgr = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&mgr))))
        return false;
    std::wstring icon = ModulePath();
    // 圖示索引用負的資源 ID（IDI_MAIN = 101）
    HRESULT hr = mgr->RegisterProfile(CLSID_RuoRuoTextService, kLangId, GUID_RuoRuoProfile, kDisplayName,
                                      (ULONG)wcslen(kDisplayName), icon.c_str(), (ULONG)icon.size(), (UINT)-101,
                                      nullptr, 0, TRUE, 0);
    mgr->Release();
    return SUCCEEDED(hr);
}

void UnregisterProfiles() {
    ITfInputProcessorProfileMgr* mgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&mgr)))) {
        mgr->UnregisterProfile(CLSID_RuoRuoTextService, kLangId, GUID_RuoRuoProfile, 0);
        mgr->Release();
    }
}

bool RegisterCategories() {
    ITfCategoryMgr* cat = nullptr;
    if (FAILED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr,
                                reinterpret_cast<void**>(&cat))))
        return false;
    bool ok = true;
    for (const GUID& g : kCategories)
        ok = SUCCEEDED(cat->RegisterCategory(CLSID_RuoRuoTextService, g, CLSID_RuoRuoTextService)) && ok;
    cat->Release();
    return ok;
}

void UnregisterCategories() {
    ITfCategoryMgr* cat = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfCategoryMgr,
                                   reinterpret_cast<void**>(&cat)))) {
        for (const GUID& g : kCategories) cat->UnregisterCategory(CLSID_RuoRuoTextService, g, CLSID_RuoRuoTextService);
        cat->Release();
    }
}

}  // namespace rrtsf
