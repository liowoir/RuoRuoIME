// 引擎命令列測試：每一行是一串「實體按鍵」（以美式鍵盤字元表示），例如
//   su3cl3          -> 你好
//   su3cl3{down}    -> 開候選窗
// 特殊鍵: {down} {up} {left} {right} {enter} {esc} {bs} {del} {home} {end} {space}
//         {S,} Shift+某鍵   {SL} {SR} {SH} {SE} Shift+←→Home End   {SS} Shift+空白
//         {C2}..{C9} Ctrl+數字   {CAG} Ctrl+Alt+G   {A`} Alt+`（符號表）   {n5} 數字鍵盤 5
// 指令: #reset 清空；#layout 1 倚天
// 每行結束時輸出：組字內容、游標、已送出文字、候選、提示。
//
// 匯入模式: engine_cli <dict> <userDir> --replay <file>
//   file 每行「讀音-讀音…<Tab>句子」，依序模擬使用者改字，學到的東西寫進 userDir。
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "../src/engine/Engine.h"

using namespace rr;

static void Out(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    fwrite(s.data(), 1, s.size(), stdout);
}

static std::wstring Wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static unsigned VkOf(char c) {
    if (c >= 'a' && c <= 'z') return unsigned(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return unsigned(c);
    if (c >= '0' && c <= '9') return unsigned(c);
    switch (c) {
        case ',': return VK_OEM_COMMA; case '.': return VK_OEM_PERIOD; case ';': return VK_OEM_1;
        case '/': return VK_OEM_2; case '-': return VK_OEM_MINUS; case ' ': return VK_SPACE;
        case '[': return VK_OEM_4; case ']': return VK_OEM_6; case '\'': return VK_OEM_7; case '=': return VK_OEM_PLUS;
        case '`': return VK_OEM_3; case '\\': return VK_OEM_5;
    }
    return 0;
}

static int Replay(Engine& eng, const char* file) {
    std::ifstream in(file, std::ios::binary);
    std::string line;
    long long sentences = 0, learned = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::wstring key = Wide(line.substr(0, tab)), text = Wide(line.substr(tab + 1));
        std::vector<std::wstring> syls;
        size_t p = 0;
        while (p <= key.size()) {
            size_t q = key.find(L'-', p);
            if (q == std::wstring::npos) q = key.size();
            syls.push_back(key.substr(p, q - p));
            p = q + 1;
        }
        learned += eng.Replay(syls, text);
        ++sentences;
    }
    printf("replayed %lld sentences, learned %lld corrections\n", sentences, learned);
    return 0;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe);
    dir = dir.substr(0, dir.find_last_of(L'\\'));
    std::wstring dictPath = argc > 1 ? Wide(argv[1]) : dir + L"\\ruoruo.dict";
    Dictionary dict;
    if (!dict.Open(dictPath)) { Out(L"無法開啟詞庫 " + dictPath + L"\n"); return 1; }
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring userDir = argc > 2 ? Wide(argv[2]) : std::wstring(tmp) + L"RuoRuoIME-test";
    Engine eng;
    eng.Init(&dict, userDir, dir);
    if (argc > 4 && std::string(argv[3]) == "--replay") return Replay(eng, argv[4]);
    if (argc > 4 && std::string(argv[3]) == "--eval") {  // 只算需要改幾次字，不學習
        eng.Config().learn = false;
        return Replay(eng, argv[4]);
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "#reset") { eng.Reset(); continue; }
        if (line.rfind("#layout ", 0) == 0) { eng.Config().layout = line[8] == '1' ? Layout::Eten : Layout::Standard; continue; }
        if (!line.empty() && line[0] == '#') continue;
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        std::wstring notices;
        for (size_t i = 0; i < line.size(); ++i) {
            KeyEvent k;
            if (line[i] == '{') {
                size_t j = line.find('}', i);
                std::string name = line.substr(i + 1, j - i - 1);
                i = j;
                if (name == "down") k.vk = VK_DOWN; else if (name == "up") k.vk = VK_UP;
                else if (name == "left") k.vk = VK_LEFT; else if (name == "right") k.vk = VK_RIGHT;
                else if (name == "enter") k.vk = VK_RETURN; else if (name == "esc") k.vk = VK_ESCAPE;
                else if (name == "bs") k.vk = VK_BACK; else if (name == "del") k.vk = VK_DELETE;
                else if (name == "home") k.vk = VK_HOME; else if (name == "end") k.vk = VK_END;
                else if (name == "space") { k.vk = VK_SPACE; k.ch = L' '; }
                else if (name == "SL") { k.vk = VK_LEFT; k.shift = true; }
                else if (name == "SR") { k.vk = VK_RIGHT; k.shift = true; }
                else if (name == "SH") { k.vk = VK_HOME; k.shift = true; }
                else if (name == "SE") { k.vk = VK_END; k.shift = true; }
                else if (name == "SS") { k.vk = VK_SPACE; k.shift = true; k.ch = L' '; }
                else if (name == "CAG") { k.vk = 'G'; k.ctrl = k.alt = true; }
                else if (name == "A`") { eng.OpenSymbolTable(); continue; }
                else if (name.size() == 2 && name[0] == 'C') { k.vk = VkOf(name[1]); k.ctrl = true; }
                else if (name.size() == 2 && name[0] == 'n') k.vk = VK_NUMPAD0 + (name[1] - '0');
                else if (name.size() == 2 && name[0] == 'S') {
                    k.vk = VkOf(name[1]);
                    k.shift = true;
                    static const std::string from = "1234567890-=[]\\;',./`", to = "!@#$%^&*()_+{}|:\"<>?~";
                    size_t pos = from.find(name[1]);
                    k.ch = (wchar_t)(pos != std::string::npos ? to[pos] : toupper(name[1]));
                }
                else if (name.size() == 1) k.vk = VkOf(name[0]);
            } else {
                k.vk = VkOf(line[i]);
                k.ch = (wchar_t)line[i];
            }
            eng.ProcessKey(k);
            std::wstring nt = eng.TakeNotice();
            if (!nt.empty()) notices += L"〈" + nt + L"〉";
        }
        QueryPerformanceCounter(&t1);
        std::wstring comp = eng.Composition();
        Out(L"組字[" + comp.substr(0, eng.Caret()) + L"|" + comp.substr(eng.Caret()) + L"] 送出[" + eng.TakeCommit() + L"]");
        int ss, se;
        if (eng.Selection(ss, se)) Out(L" 選取[" + comp.substr(ss, se - ss) + L"]");
        if (!notices.empty()) Out(L" 提示" + notices);
        if (!eng.Hint().empty()) Out(L" 長句→" + eng.Hint());
        if (eng.CandidatesOpen()) {
            Out(L" 候選(" + eng.CandidateTitle() + L"):");
            const auto& c = eng.Candidates();
            for (int i = eng.CandidatePageStart(); i < (int)c.size() && i < eng.CandidatePageStart() + eng.PageSize(); ++i)
                Out(L" " + (i == eng.CandidateSelection() ? std::wstring(L"*") : L"") + std::to_wstring(i - eng.CandidatePageStart() + 1) + L"." + c[i]);
            Out(L" (共" + std::to_wstring(c.size()) + L")");
        }
        Out(L" " + std::to_wstring((t1.QuadPart - t0.QuadPart) * 1000000 / f.QuadPart) + L"us\n");
    }
    return 0;
}
