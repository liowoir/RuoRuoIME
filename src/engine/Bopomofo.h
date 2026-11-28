#pragma once
// 標準（大千）注音鍵盤排列與單一音節的組字器。
#include <string>

#include "Settings.h"

namespace rr {

enum class BpmfKind { None, Initial, Medial, Final, Tone };

struct BpmfKey {
    BpmfKind kind = BpmfKind::None;
    wchar_t symbol = 0;  // 注音符號或聲調符號；一聲（空白鍵）為 L' '
};

// 依虛擬鍵碼（與目前鍵盤配置無關）查注音排列。
BpmfKey MapStandardLayout(unsigned vk);
BpmfKey MapEtenLayout(unsigned vk);
inline BpmfKey MapLayout(Layout layout, unsigned vk) {
    return layout == Layout::Eten ? MapEtenLayout(vk) : MapStandardLayout(vk);
}

class SyllableComposer {
public:
    bool Empty() const { return !initial_ && !medial_ && !final_; }
    // 只有一個注音符號時回傳它（快打觸發用），否則 0
    wchar_t Single() const {
        int n = (initial_ ? 1 : 0) + (medial_ ? 1 : 0) + (final_ ? 1 : 0);
        return n == 1 ? (initial_ ? initial_ : medial_ ? medial_ : final_) : 0;
    }
    void Clear() { initial_ = medial_ = final_ = 0; }
    void Put(const BpmfKey& k);
    void Backspace();
    // 不含聲調的顯示字串
    std::wstring Display() const;
    // 加上聲調後的詞庫鍵；一聲不加符號
    std::wstring KeyWithTone(wchar_t tone) const;

private:
    wchar_t initial_ = 0, medial_ = 0, final_ = 0;
};

}  // namespace rr
