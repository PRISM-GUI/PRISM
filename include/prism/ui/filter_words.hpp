#pragma once

// The words of a filter box and whether a text holds them all: shared by the table's and the
// tree's filters, so both match the same way.

#include <algorithm>
#include <cctype>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::ui::filter_match {

// ASCII case fold; every other byte unchanged.
inline std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c + 'a' - 'A');
    return out;
}

// Lower-cased (ASCII) words of `text`, split on any whitespace; no empty words.
inline std::vector<std::string> filter_words(std::string_view text) {
    std::vector<std::string> words;
    size_t start = 0;
    while (start < text.size()) {
        while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
        size_t end = start;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        if (end > start) words.push_back(lower_ascii(text.substr(start, end - start)));
        start = end;
    }
    return words;
}

// Whether every one of `words` (lower-cased) is in `text`, ignoring ASCII case.
inline bool holds_words(std::string_view text, std::span<const std::string> words) {
    const auto lower = lower_ascii(text);
    return std::ranges::all_of(words, [&](const std::string& w) { return lower.find(w) != std::string::npos; });
}

} // namespace prism::ui::filter_match
