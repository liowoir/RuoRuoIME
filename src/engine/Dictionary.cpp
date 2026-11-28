#include "Dictionary.h"

#include <cwchar>

namespace rr {

Dictionary::~Dictionary() { Close(); }

bool Dictionary::Open(const std::wstring& path) {
    Close();
    file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(file_, &sz) || sz.QuadPart < (LONGLONG)sizeof(Header)) { Close(); return false; }
    map_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!map_) { Close(); return false; }
    base_ = static_cast<const uint8_t*>(MapViewOfFile(map_, FILE_MAP_READ, 0, 0, 0));
    if (!base_) { Close(); return false; }
    size_ = (size_t)sz.QuadPart;
    hdr_ = reinterpret_cast<const Header*>(base_);
    // 檔案損毀就當作沒有詞庫，不要讓宿主程式崩潰
    if (memcmp(hdr_->magic, "RRIM", 4) != 0 || hdr_->version != 1 ||
        hdr_->keyTable + (uint64_t)hdr_->keyCount * sizeof(KeyRec) > size_ || hdr_->valTable > size_ ||
        hdr_->keyPool > size_ || hdr_->strPool > size_) {
        Close();
        return false;
    }
    keys_ = reinterpret_cast<const KeyRec*>(base_ + hdr_->keyTable);
    vals_ = reinterpret_cast<const ValRec*>(base_ + hdr_->valTable);
    keyPool_ = reinterpret_cast<const wchar_t*>(base_ + hdr_->keyPool);
    strPool_ = reinterpret_cast<const wchar_t*>(base_ + hdr_->strPool);
    return true;
}

void Dictionary::Close() {
    if (base_) UnmapViewOfFile(base_);
    if (map_) CloseHandle(map_);
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    base_ = nullptr; map_ = nullptr; file_ = INVALID_HANDLE_VALUE;
    hdr_ = nullptr; keys_ = nullptr; vals_ = nullptr; keyPool_ = strPool_ = nullptr; size_ = 0;
}

const Dictionary::KeyRec* Dictionary::Find(const std::wstring& key) const {
    if (!base_) return nullptr;
    size_t lo = 0, hi = hdr_->keyCount;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const KeyRec& k = keys_[mid];
        size_t n = k.keyLen < key.size() ? k.keyLen : key.size();
        int c = wmemcmp(keyPool_ + k.keyOff, key.data(), n);
        if (c == 0) c = (k.keyLen < key.size()) ? -1 : (k.keyLen > key.size() ? 1 : 0);
        if (c == 0) return &k;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return nullptr;
}

bool Dictionary::Has(const std::wstring& key) const { return Find(key) != nullptr; }

void Dictionary::Lookup(const std::wstring& key, std::vector<Candidate>& out, size_t limit) const {
    const KeyRec* k = Find(key);
    if (!k) return;
    size_t n = k->valCount < limit ? k->valCount : limit;
    for (size_t i = 0; i < n; ++i) {
        const ValRec& v = vals_[k->valStart + i];
        out.push_back({std::wstring(strPool_ + v.strOff, v.strLen), v.score});
    }
}

void Dictionary::ForEach(const std::function<void(const wchar_t*, size_t, const wchar_t*, size_t, float)>& fn) const {
    if (!base_) return;
    for (uint32_t i = 0; i < hdr_->keyCount; ++i) {
        const KeyRec& k = keys_[i];
        if (!k.valCount) continue;
        const ValRec& v = vals_[k.valStart];
        fn(keyPool_ + k.keyOff, k.keyLen, strPool_ + v.strOff, v.strLen, v.score);
    }
}

}  // namespace rr
