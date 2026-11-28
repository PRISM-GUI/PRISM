#pragma once

#include <prism/core/utf8.hpp>

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace prism::crdt::utf16 {

// Yjs counts positions in UTF-16 code units: a code point above U+FFFF (four UTF-8 bytes) takes
// two, every other one takes one.
// simplify: counted from the start of the text on every edit, O(n); upgrade: a UTF-16 count kept
// in the Document's sum tree.
inline std::size_t units(std::string_view text, std::size_t bytes) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < std::min(bytes, text.size());) {
        const std::size_t after = core::utf8::next(text, i);
        count += after - i == 4 ? 2 : 1;
        i = after;
    }
    return count;
}

// The byte offset `count` UTF-16 code units after the byte offset `from` (clamped to the end).
inline std::size_t byte_at(std::string_view text, std::size_t from, std::size_t count) {
    std::size_t i = from;
    while (count > 0 && i < text.size()) {
        const std::size_t after = core::utf8::next(text, i);
        const std::size_t width = after - i == 4 ? 2 : 1;
        count = count > width ? count - width : 0;
        i = after;
    }
    return i;
}

} // namespace prism::crdt::utf16
