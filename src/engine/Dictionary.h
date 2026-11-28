#pragma once
// 若若輸入法詞庫：唯讀 memory-mapped 二進位檔（由 tools/build_dict.py 產生）。
// 同一份檔案在所有行程間共用實體記憶體頁，載入成本只有一次 MapViewOfFile。
#include <windows.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rr {

struct Candidate {
    std::wstring text;
    float score;
};

class Dictionary {
public:
    Dictionary() = default;
    ~Dictionary();
    Dictionary(const Dictionary&) = delete;
    Dictionary& operator=(const Dictionary&) = delete;

    bool Open(const std::wstring& path);
    void Close();
    bool IsOpen() const { return base_ != nullptr; }

    // key: 以 '-' 串接的注音音節，例如 L"ㄊㄞˊ-ㄨㄢ"。結果依分數由高到低。
    bool Has(const std::wstring& key) const;
    void Lookup(const std::wstring& key, std::vector<Candidate>& out, size_t limit = SIZE_MAX) const;
    // 走訪所有讀音鍵與該鍵分數最高的詞（快打建索引用）
    void ForEach(const std::function<void(const wchar_t* key, size_t keyLen, const wchar_t* text, size_t textLen,
                                          float score)>& fn) const;

private:
#pragma pack(push, 1)
    struct Header { char magic[4]; uint32_t version, keyCount, keyTable, valTable, keyPool, strPool, reserved; };
    struct KeyRec { uint32_t keyOff; uint16_t keyLen, valCount; uint32_t valStart; };
    struct ValRec { uint32_t strOff; uint16_t strLen, pad; float score; };
#pragma pack(pop)
    const KeyRec* Find(const std::wstring& key) const;

    HANDLE file_ = INVALID_HANDLE_VALUE;
    HANDLE map_ = nullptr;
    const uint8_t* base_ = nullptr;
    size_t size_ = 0;
    const Header* hdr_ = nullptr;
    const KeyRec* keys_ = nullptr;
    const ValRec* vals_ = nullptr;
    const wchar_t* keyPool_ = nullptr;
    const wchar_t* strPool_ = nullptr;
};

}  // namespace rr
