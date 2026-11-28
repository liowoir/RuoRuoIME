// 檢查設定程式寫出的檔案，輸入法讀回來內容不變：Parse(Format(Parse(檔案))) == Parse(檔案)
// 用法: roundtrip_test <使用者資料夾>
#include <windows.h>

#include <cstdio>
#include <string>

#include "../src/engine/UserFiles.h"

using namespace rr;

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    std::wstring dir = argv[1];
    int bad = 0;

    auto tpl = ParseTemplates(ReadUtf8(dir + L"\\templates.txt"));
    auto tpl2 = ParseTemplates(FormatTemplates(tpl));
    bool ok = tpl.size() == tpl2.size();
    for (size_t i = 0; ok && i < tpl.size(); ++i)
        ok = tpl[i].code == tpl2[i].code && tpl[i].title == tpl2[i].title && tpl[i].text == tpl2[i].text;
    printf("templates: %zu items %s\n", tpl.size(), ok ? "OK" : "MISMATCH");
    bad += !ok;

    // 含換行、Tab、反斜線的範本
    std::vector<TemplateItem> tricky = {{L"a", L"A", L"line1\r\nline2\tx\\ny\\\\z"}};
    auto tricky2 = ParseTemplates(FormatTemplates(tricky));
    ok = tricky2.size() == 1 && tricky2[0].text == tricky[0].text;
    printf("escape: %s\n", ok ? "OK" : "MISMATCH");
    bad += !ok;

    auto sym = ParseSymbols(ReadUtf8(dir + L"\\symbols.txt"));
    auto sym2 = ParseSymbols(FormatSymbols(sym));
    ok = sym.size() == sym2.size();
    for (size_t i = 0; ok && i < sym.size(); ++i) ok = sym[i].name == sym2[i].name && sym[i].symbols == sym2[i].symbols;
    printf("symbols: %zu categories %s\n", sym.size(), ok ? "OK" : "MISMATCH");
    bad += !ok;

    auto phr = ParseCustomPhrases(ReadUtf8(dir + L"\\user_phrases.txt"));
    auto phr2 = ParseCustomPhrases(FormatCustomPhrases(phr));
    ok = phr.size() == phr2.size();
    for (size_t i = 0; ok && i < phr.size(); ++i) ok = phr[i].text == phr2[i].text && phr[i].key == phr2[i].key;
    printf("phrases: %zu items %s\n", phr.size(), ok ? "OK" : "MISMATCH");
    bad += !ok;
    return bad;
}
