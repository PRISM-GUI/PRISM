#pragma once

// The words of a filter box and whether a text holds them all: shared by the table's and the
// tree's filters, so both match the same way.

#include <algorithm>
#include <cctype>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <prism/core/case_fold.hpp>
#include <prism/text/fuzzy.hpp>

namespace prism::ui::filter_match {

// Case-folded words of `text`, split on any whitespace; no empty words.
inline std::vector<std::string> filter_words(std::string_view text) {
    std::vector<std::string> words;
    size_t start = 0;
    while (start < text.size()) {
        while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
        size_t end = start;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        if (end > start) words.push_back(core::fold_case(text.substr(start, end - start)));
        start = end;
    }
    return words;
}

// Whether `text` holds `word` (case-folded), whatever its case: as a substring, or with
// `fuzzy` as letters in order (text::fuzzy_match).
// simplify: fuzzy_score aligns the word against every cell of every row on each text change, so
// perf_lab's 100k rows are slow with it on; score only the rows still shown when the text grows
// (the note on matching_rows).
inline bool holds_word(std::string_view text, const std::string& word, bool fuzzy) {
    if (fuzzy) return text::fuzzy_score(word, text).has_value();
    return core::fold_case(text).find(word) != std::string::npos;
}

// Whether every one of `words` (case-folded) is in `text`.
inline bool holds_words(std::string_view text, std::span<const std::string> words, bool fuzzy = false) {
    return std::ranges::all_of(words, [&](const std::string& w) { return holds_word(text, w, fuzzy); });
}

} // namespace prism::ui::filter_match
