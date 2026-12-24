#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

// Fuzzy matching: `typed` matches `label` when its characters are all in `label`, in order,
// whatever their case (core/case_fold.hpp). The match is the best alignment (fzf style), not the first one found.
// A letter at the start beats one at a later word's start ("gw": get_widget), which beats one
// inside a word; a letter right after the previous one and the same case count more.
namespace prism::text {

struct FuzzyMatch {
    int score;
    std::vector<std::size_t> positions;   // byte offsets into the label, ascending, one per typed byte
};

[[nodiscard]] std::optional<FuzzyMatch> fuzzy_match(std::string_view typed, std::string_view label);
[[nodiscard]] std::optional<int> fuzzy_score(std::string_view typed, std::string_view label);

// Whether the character starting at byte i of s is part of a word: a letter, a digit, a combining
// mark or `_`, as UAX #29 says (ui::is_word_character), so a curly quote is not. What fuzzy words,
// completion, whole-word search and the editor's word moves split a line by.
[[nodiscard]] bool is_word_at_non_ascii(std::string_view s, std::size_t i);
[[nodiscard]] inline bool is_word_at(std::string_view s, std::size_t i) {
    const char c = s[i];
    if (static_cast<unsigned char>(c) & 0x80U) return is_word_at_non_ascii(s, i);
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}
// The same for the character that ends at byte i (i > 0).
[[nodiscard]] bool is_word_before(std::string_view s, std::size_t i);

// A word starts at j: after a separator (get_widget, a/b, a.b, a-b, a b) or at a capital after a
// small letter (getWidget). Never at 0: the start of the text scores on its own.
[[nodiscard]] bool is_word_start(std::string_view s, std::size_t j);

} // namespace prism::text
