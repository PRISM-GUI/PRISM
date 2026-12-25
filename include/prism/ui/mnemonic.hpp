#pragma once

#include <prism/core/case_fold.hpp>
#include <prism/core/utf8.hpp>
#include <prism/input/input_event.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

// Keyboard mnemonics in menu labels, as in Qt and Windows: "&File" shows "File" with the F
// underlined, and Alt+F opens it; "&&" is a literal "&".
namespace prism::ui::menu_detail {

struct Mnemonic {
    std::string text;                           // the label as shown
    std::size_t underline = std::string::npos;  // byte offset of the marked character in text
};

inline Mnemonic parse_mnemonic(std::string_view label) {
    Mnemonic m;
    m.text.reserve(label.size());
    for (std::size_t i = 0; i < label.size(); ++i) {
        if (label[i] == '&' && i + 1 < label.size()) {
            ++i;   // the marker goes; "&&" leaves one "&", which marks nothing
            if (label[i] != '&' && m.underline == std::string::npos) m.underline = m.text.size();
        }
        m.text += label[i];
    }
    return m;
}

inline bool is_mnemonic_key(std::int32_t key) {
    return (key >= 'a' && key <= 'z') || (key >= '0' && key <= '9');
}

// The letter marked in the label, in lower case, or its digit; 0: none is marked, or a sign no key is known by.
inline std::int32_t mnemonic_key(std::string_view label) {
    const auto m = parse_mnemonic(label);
    if (m.underline == std::string::npos) return 0;
    const auto c = static_cast<std::int32_t>(core::utf8::code_point(core::fold_case(m.text), m.underline));
    return c >= 0x80 || is_mnemonic_key(c) ? c : 0;
}

// What a press may stand for among the marked letters, the likeliest first: the letter on the user's keyboard,
// then the one a Latin keyboard has there.
inline std::array<std::int32_t, 2> mnemonics_of(const input::KeyPress& kp) {
    return {static_cast<std::int32_t>(kp.character), is_mnemonic_key(kp.key) ? kp.key : 0};
}

// Whether the press types a letter or a digit.
inline bool types_a_letter(const input::KeyPress& kp) { return kp.character != 0 || is_mnemonic_key(kp.key); }

} // namespace prism::ui::menu_detail

namespace prism::ui {
// A menu label as shown, without its "&" marker: compare a chosen item against this.
inline std::string menu_text(std::string_view label) { return menu_detail::parse_mnemonic(label).text; }
template <typename Item> requires requires(const Item& i) { i.text; }
std::string menu_text(const Item& item) { return menu_text(item.text); }
}
