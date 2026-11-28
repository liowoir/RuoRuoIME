#include "Converter.h"

#include <windows.h>

#include <algorithm>
#include <string>

namespace rr {

bool Converter::Load(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    std::string bytes;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 16 * 1024 * 1024) {
        bytes.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        if (!ReadFile(h, bytes.data(), (DWORD)bytes.size(), &got, nullptr)) got = 0;
        bytes.resize(got);
    }
    CloseHandle(h);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring all(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), all.data(), n);
    size_t p = 0;
    while (p < all.size()) {
        size_t e = all.find(L'\n', p);
        if (e == std::wstring::npos) e = all.size();
        size_t tab = all.find(L'\t', p);
        if (tab != std::wstring::npos && tab < e) {
            std::wstring k = all.substr(p, tab - p), v = all.substr(tab + 1, e - tab - 1);
            if (!v.empty() && v.back() == L'\r') v.pop_back();
            if (!k.empty() && !v.empty()) {
                if (k.size() > maxLen_) maxLen_ = k.size();
                map_.emplace(std::move(k), std::move(v));
            }
        }
        p = e + 1;
    }
    return !map_.empty();
}

std::wstring Converter::ToSimplified(const std::wstring& s) const {
    if (map_.empty()) return s;
    std::wstring out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        bool hit = false;
        for (size_t len = std::min(maxLen_, s.size() - i); len >= 1; --len) {
            // 不要切斷 surrogate pair
            if (i + len < s.size() && IS_LOW_SURROGATE(s[i + len])) continue;
            auto it = map_.find(s.substr(i, len));
            if (it != map_.end()) {
                out += it->second;
                i += len;
                hit = true;
                break;
            }
        }
        if (!hit) out += s[i++];
    }
    return out;
}

}  // namespace rr
