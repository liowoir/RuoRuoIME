#pragma once
// 繁體 → 簡體轉換（OpenCC 的 TSPhrases + TSCharacters，最長詞優先）。資料檔 ts.txt 與 DLL 放在一起。
#include <string>
#include <unordered_map>

namespace rr {

class Converter {
public:
    bool Load(const std::wstring& path);
    bool Loaded() const { return !map_.empty(); }
    std::wstring ToSimplified(const std::wstring& s) const;

private:
    std::unordered_map<std::wstring, std::wstring> map_;
    size_t maxLen_ = 1;  // 以 wchar 計
};

}  // namespace rr
