#include <prism/text/find.hpp>
#include <prism/text/fuzzy.hpp>

#include <algorithm>
#include <cctype>
#include <functional>

namespace prism::text {

namespace {

char fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool word_byte(char c) { return word_char(c) || (c & 0x80); }

// A word matches when each typed letter sits on a word start or right after the previous one,
// which scores at least matched + at_word_start (1 + 6) per letter. "gw" finds get_widget and
// gridWidth, not glow (w mid-word); a letter mid-word on its own never carries a match.
constexpr int fuzzy_per_letter = 7;
int fuzzy_threshold(std::string_view typed) { return static_cast<int>(typed.size()) * fuzzy_per_letter; }

void fuzzy_words_in(std::string_view text, std::size_t block, std::string_view typed, std::vector<Range>& out) {
    for (std::size_t i = 0; i < text.size() && out.size() < find_limit;) {
        if (!word_byte(text[i])) { ++i; continue; }
        std::size_t end = i;
        while (end < text.size() && word_byte(text[end])) ++end;
        const auto score = fuzzy_score(typed, text.substr(i, end - i));
        if (score && *score >= fuzzy_threshold(typed)) out.push_back({{block, i}, {block, end}});
        i = end;
    }
}

std::vector<Range> fuzzy_find_all(const Document& doc, std::string_view needle) {
    std::vector<Range> out;
    for (std::size_t i = 0; i < doc.size() && out.size() < find_limit; ++i) fuzzy_words_in(doc[i].text, i, needle, out);
    return out;
}

bool whole_word_at(std::string_view text, std::size_t at, std::size_t n) {
    return (at == 0 || !word_char(text[at - 1])) && (at + n >= text.size() || !word_char(text[at + n]));
}

// Where `needle` occurs in `text`, with a searcher built once for the needle.
template <typename Searcher>
void matches_in(std::string_view text, std::size_t block, std::size_t n, const Searcher& searcher, bool whole_word,
                std::vector<Range>& out) {
    for (auto it = text.begin(); it != text.end();) {
        const auto [from, to] = searcher(it, text.end());
        if (from == text.end()) break;
        const auto at = static_cast<std::size_t>(from - text.begin());
        if (whole_word && !whole_word_at(text, at, n)) { it = from + 1; continue; }
        out.push_back({{block, at}, {block, at + n}});
        if (out.size() >= find_limit) return;
        it = to;   // after the match: matches never overlap, so each can be replaced
    }
}

} // namespace

std::vector<Range> find_all(const Document& doc, std::string_view needle, FindOptions options) {
    std::vector<Range> out;
    if (needle.empty() || needle.find('\n') != std::string_view::npos) return out;
    if (options.fuzzy) return fuzzy_find_all(doc, needle);
    const auto each_block = [&](const auto& searcher) {
        for (std::size_t i = 0; i < doc.size() && out.size() < find_limit; ++i)
            matches_in(doc[i].text, i, needle.size(), searcher, options.whole_word, out);
    };
    if (options.case_sensitive) {
        each_block(std::boyer_moore_horspool_searcher(needle.begin(), needle.end()));
    } else {
        const auto hash = [](char c) { return std::hash<char>{}(fold(c)); };
        const auto same = [](char a, char b) { return fold(a) == fold(b); };
        each_block(std::boyer_moore_horspool_searcher(needle.begin(), needle.end(), hash, same));
    }
    return out;
}

std::optional<Range> find_next(const Document& doc, std::string_view needle, Position from, FindOptions options) {
    const auto all = find_all(doc, needle, options);
    if (all.empty()) return std::nullopt;
    const auto next = std::ranges::find_if(all, [&](const Range& r) { return r.begin >= from; });
    return next != all.end() ? *next : all.front();
}

std::size_t replace_all(Document& doc, std::string_view needle, std::string_view with, FindOptions options) {
    if (options.fuzzy) return 0;
    const auto all = find_all(doc, needle, options);
    doc.replace_each(all, with);
    return all.size();
}

} // namespace prism::text
