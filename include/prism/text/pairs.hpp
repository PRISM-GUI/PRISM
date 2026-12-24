#pragma once

#include <cstddef>
#include <string_view>

namespace prism::text {

// The bracket that closes this one; '\0' for any other character.
[[nodiscard]] constexpr char closer_of(char open) { return open == '(' ? ')' : open == '[' ? ']' : open == '{' ? '}' : '\0'; }

// What an editor adds after a bracket or a quote typed at a byte of a line; '\0' for nothing: a word follows, an
// apostrophe is within a word, the quote ends one opened before, or the line already closes more than it opens.
[[nodiscard]] char closer_typed(std::string_view line, std::size_t at, char typed);

} // namespace prism::text
