#pragma once
// 使用者資料檔的讀寫與格式。輸入法 DLL 和設定程式都用這一份，兩邊對檔案的解讀才會一致。
#include <windows.h>

#include <string>
#include <vector>

namespace rr {

// ---- 檔案
// 讀整個 UTF-8 檔案轉成 UTF-16；檔案不存在或沒權限（例如 AppContainer）就回傳空字串
std::wstring ReadUtf8(const std::wstring& path);
// 先寫暫存檔再取代，避免寫到一半被其他行程讀到
bool WriteAll(const std::wstring& path, const std::wstring& text, bool bom = false);
bool AppendLine(const std::wstring& path, const std::wstring& line);
FILETIME LastWrite(const std::wstring& path);
bool SameTime(const FILETIME& a, const FILETIME& b);

// ---- 字串
std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep);
std::vector<std::wstring> Lines(const std::wstring& all);
std::wstring Trim(const std::wstring& s);
std::vector<std::wstring> CodePointList(const std::wstring& s);
// 範本內容的跳脫：\n 換行、\t Tab、\\ 反斜線
std::wstring Escape(const std::wstring& s);
std::wstring Unescape(const std::wstring& s);

// ---- 自訂詞（user_phrases.txt：「詞 注音 注音 …」）
struct PhraseItem { std::wstring text, key; };  // key 以 '-' 串接音節
bool ParseCustomLine(const std::wstring& raw, std::wstring& text, std::wstring& key);
std::vector<PhraseItem> ParseCustomPhrases(const std::wstring& all);
std::wstring FormatCustomPhrases(const std::vector<PhraseItem>& items);

// ---- 文字範本（templates.txt：「代碼<Tab>標題<Tab>內容」）
struct TemplateItem { std::wstring code, title, text; };
std::vector<TemplateItem> ParseTemplates(const std::wstring& all);
std::wstring FormatTemplates(const std::vector<TemplateItem>& items);

// ---- 符號表（symbols.txt：「分類<Tab>符號<Tab>符號…」）
struct SymbolCategory { std::wstring name; std::vector<std::wstring> symbols; };
std::vector<SymbolCategory> ParseSymbols(const std::wstring& all);
std::wstring FormatSymbols(const std::vector<SymbolCategory>& cats);
// 內建符號表（沒有 symbols.txt 時使用）
std::vector<SymbolCategory> DefaultSymbols();

}  // namespace rr
