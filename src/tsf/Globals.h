#pragma once
#include <windows.h>
#include <msctf.h>

#include <string>

namespace rr {
class Dictionary;
}

namespace rrtsf {

extern HINSTANCE g_hInst;
extern LONG g_objectCount;

// {135359BF-477F-42C3-B8E5-ACCE48B00DB5}
extern const CLSID CLSID_RuoRuoTextService;
// {0F27F21F-C366-4B28-866C-45FE6F10812E}
extern const GUID GUID_RuoRuoProfile;
// {3B5EB67F-3AF1-4B47-A5E7-8EE82CC63065}
extern const GUID GUID_RuoRuoDisplayAttributeInput;
// {FB846501-9390-46EF-96A1-1E6057CE7709} Shift+方向鍵選取的反白
extern const GUID GUID_RuoRuoDisplayAttributeTarget;
// {C7AACF9B-84C0-47EC-9C35-76C82E75B8DA} Alt+` 符號表
extern const GUID GUID_RuoRuoPreservedSymbol;
// {5EBE82A9-CA92-4C77-ABD4-B24557C1EC61} 修復快捷鍵
extern const GUID GUID_RuoRuoPreservedRepair;
// {4D51C551-0852-4C86-B16E-C5AE387CA86D} 開啟設定快捷鍵
extern const GUID GUID_RuoRuoPreservedSettings;

// 開啟設定程式（32 位元 DLL 旁沒有設定程式時改用 64 位元那份）
void LaunchSettings(HWND parent);

constexpr LANGID kLangId = MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL);  // 0x0404
#include "../Version.h"

// 顯示在 Win+空白鍵 輸入法清單的名稱（含版本號）
constexpr wchar_t kDisplayName[] = L"若若輸入法 " RUORUO_VERSION;
constexpr wchar_t kVersion[] = RUORUO_VERSION;

inline void DllAddRef() { InterlockedIncrement(&g_objectCount); }
inline void DllRelease() { InterlockedDecrement(&g_objectCount); }

std::wstring ModuleDir();
// 整個行程共用一份唯讀詞庫，第一次用到才 map
const rr::Dictionary* SharedDictionary();
std::wstring UserDataDir();

}  // namespace rrtsf
