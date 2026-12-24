#pragma once

#include <string>
#include <string_view>

// Text with its letters in lower case, to compare or search it whatever its case. A letter only ever
// becomes one of as many UTF-8 bytes, so a byte offset in the result is the same offset in the text.
namespace prism::core {

// ASCII, Latin, Greek, Cyrillic, Armenian and full-width letters; every other byte is unchanged.
// simplify: letters whose other case has another length (Turkish dotted I, the capital sharp s) or lie in
// rarer scripts keep theirs; the upgrade is Unicode's CaseFolding.txt with a map of offsets.
[[nodiscard]] std::string fold_case(std::string_view text);

// The same, ASCII letters left as they are.
[[nodiscard]] std::string fold_case_beyond_ascii(std::string_view text);

[[nodiscard]] bool has_non_ascii(std::string_view text);

} // namespace prism::core
