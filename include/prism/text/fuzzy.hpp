#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

// Fuzzy matching: `typed` matches `label` when its characters are all in `label`, in order,
// ignoring ASCII case. The match is the best alignment (fzf style), not the first one found.
// A letter at the start beats one at a later word's start ("gw": get_widget), which beats one
// inside a word; a letter right after the previous one and the same case count more.
namespace prism::text {

struct FuzzyMatch {
    int score;
    std::vector<std::size_t> positions;   // byte offsets into the label, ascending, one per typed byte
};

[[nodiscard]] std::optional<FuzzyMatch> fuzzy_match(std::string_view typed, std::string_view label);
[[nodiscard]] std::optional<int> fuzzy_score(std::string_view typed, std::string_view label);

// A word starts at j: after a separator (get_widget, a/b, a.b, a-b, a b) or at a capital after a
// small letter (getWidget). Never at 0: the start of the text scores on its own.
[[nodiscard]] bool is_word_start(std::string_view s, std::size_t j);

} // namespace prism::text
