#include "Bopomofo.h"

#include <windows.h>

namespace rr {

BpmfKey MapStandardLayout(unsigned vk) {
    struct Entry { unsigned vk; BpmfKind kind; wchar_t sym; };
    static const Entry table[] = {
        {'1', BpmfKind::Initial, L'ㄅ'}, {'Q', BpmfKind::Initial, L'ㄆ'}, {'A', BpmfKind::Initial, L'ㄇ'},
        {'Z', BpmfKind::Initial, L'ㄈ'}, {'2', BpmfKind::Initial, L'ㄉ'}, {'W', BpmfKind::Initial, L'ㄊ'},
        {'S', BpmfKind::Initial, L'ㄋ'}, {'X', BpmfKind::Initial, L'ㄌ'}, {'E', BpmfKind::Initial, L'ㄍ'},
        {'D', BpmfKind::Initial, L'ㄎ'}, {'C', BpmfKind::Initial, L'ㄏ'}, {'R', BpmfKind::Initial, L'ㄐ'},
        {'F', BpmfKind::Initial, L'ㄑ'}, {'V', BpmfKind::Initial, L'ㄒ'}, {'5', BpmfKind::Initial, L'ㄓ'},
        {'T', BpmfKind::Initial, L'ㄔ'}, {'G', BpmfKind::Initial, L'ㄕ'}, {'B', BpmfKind::Initial, L'ㄖ'},
        {'Y', BpmfKind::Initial, L'ㄗ'}, {'H', BpmfKind::Initial, L'ㄘ'}, {'N', BpmfKind::Initial, L'ㄙ'},
        {'U', BpmfKind::Medial, L'ㄧ'},  {'J', BpmfKind::Medial, L'ㄨ'},  {'M', BpmfKind::Medial, L'ㄩ'},
        {'8', BpmfKind::Final, L'ㄚ'},   {'I', BpmfKind::Final, L'ㄛ'},   {'K', BpmfKind::Final, L'ㄜ'},
        {VK_OEM_COMMA, BpmfKind::Final, L'ㄝ'}, {'9', BpmfKind::Final, L'ㄞ'}, {'O', BpmfKind::Final, L'ㄟ'},
        {'L', BpmfKind::Final, L'ㄠ'},   {VK_OEM_PERIOD, BpmfKind::Final, L'ㄡ'}, {'0', BpmfKind::Final, L'ㄢ'},
        {'P', BpmfKind::Final, L'ㄣ'},   {VK_OEM_1, BpmfKind::Final, L'ㄤ'}, {VK_OEM_2, BpmfKind::Final, L'ㄥ'},
        {VK_OEM_MINUS, BpmfKind::Final, L'ㄦ'},
        {'3', BpmfKind::Tone, L'ˇ'}, {'4', BpmfKind::Tone, L'ˋ'}, {'6', BpmfKind::Tone, L'ˊ'}, {'7', BpmfKind::Tone, L'˙'},
        {VK_SPACE, BpmfKind::Tone, L' '},
    };
    for (const auto& e : table)
        if (e.vk == vk) return {e.kind, e.sym};
    return {};
}

BpmfKey MapEtenLayout(unsigned vk) {
    struct Entry { unsigned vk; BpmfKind kind; wchar_t sym; };
    static const Entry table[] = {
        {'B', BpmfKind::Initial, L'ㄅ'}, {'P', BpmfKind::Initial, L'ㄆ'}, {'M', BpmfKind::Initial, L'ㄇ'},
        {'F', BpmfKind::Initial, L'ㄈ'}, {'D', BpmfKind::Initial, L'ㄉ'}, {'T', BpmfKind::Initial, L'ㄊ'},
        {'N', BpmfKind::Initial, L'ㄋ'}, {'L', BpmfKind::Initial, L'ㄌ'}, {'V', BpmfKind::Initial, L'ㄍ'},
        {'K', BpmfKind::Initial, L'ㄎ'}, {'H', BpmfKind::Initial, L'ㄏ'}, {'G', BpmfKind::Initial, L'ㄐ'},
        {'7', BpmfKind::Initial, L'ㄑ'}, {'C', BpmfKind::Initial, L'ㄒ'}, {VK_OEM_COMMA, BpmfKind::Initial, L'ㄓ'},
        {VK_OEM_PERIOD, BpmfKind::Initial, L'ㄔ'}, {VK_OEM_2, BpmfKind::Initial, L'ㄕ'}, {'J', BpmfKind::Initial, L'ㄖ'},
        {VK_OEM_1, BpmfKind::Initial, L'ㄗ'}, {VK_OEM_7, BpmfKind::Initial, L'ㄘ'}, {'S', BpmfKind::Initial, L'ㄙ'},
        {'E', BpmfKind::Medial, L'ㄧ'},  {'X', BpmfKind::Medial, L'ㄨ'},  {'U', BpmfKind::Medial, L'ㄩ'},
        {'A', BpmfKind::Final, L'ㄚ'},   {'O', BpmfKind::Final, L'ㄛ'},   {'R', BpmfKind::Final, L'ㄜ'},
        {'W', BpmfKind::Final, L'ㄝ'},   {'I', BpmfKind::Final, L'ㄞ'},   {'Q', BpmfKind::Final, L'ㄟ'},
        {'Z', BpmfKind::Final, L'ㄠ'},   {'Y', BpmfKind::Final, L'ㄡ'},   {'8', BpmfKind::Final, L'ㄢ'},
        {'9', BpmfKind::Final, L'ㄣ'},   {'0', BpmfKind::Final, L'ㄤ'},   {VK_OEM_MINUS, BpmfKind::Final, L'ㄥ'},
        {VK_OEM_PLUS, BpmfKind::Final, L'ㄦ'},
        {'1', BpmfKind::Tone, L'˙'}, {'2', BpmfKind::Tone, L'ˊ'}, {'3', BpmfKind::Tone, L'ˇ'}, {'4', BpmfKind::Tone, L'ˋ'},
        {VK_SPACE, BpmfKind::Tone, L' '},
    };
    for (const auto& e : table)
        if (e.vk == vk) return {e.kind, e.sym};
    return {};
}

void SyllableComposer::Put(const BpmfKey& k) {
    switch (k.kind) {
        case BpmfKind::Initial: initial_ = k.symbol; break;
        case BpmfKind::Medial: medial_ = k.symbol; break;
        case BpmfKind::Final: final_ = k.symbol; break;
        default: break;
    }
}

void SyllableComposer::Backspace() {
    if (final_) final_ = 0;
    else if (medial_) medial_ = 0;
    else initial_ = 0;
}

std::wstring SyllableComposer::Display() const {
    std::wstring s;
    if (initial_) s += initial_;
    if (medial_) s += medial_;
    if (final_) s += final_;
    return s;
}

std::wstring SyllableComposer::KeyWithTone(wchar_t tone) const {
    std::wstring s = Display();
    if (tone && tone != L' ') s += tone;
    return s;
}

}  // namespace rr
