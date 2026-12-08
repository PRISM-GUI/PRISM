#include <prism/text/find.hpp>
#include <prism/core/utf8.hpp>
#include <prism/text/fuzzy.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace prism::text {

std::size_t fuzzy_errors(std::size_t query_chars) {
    if (query_chars < 4) return 0;
    return query_chars < 8 ? 1 : 2;
}

namespace {

char fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

// Approximate matching, the standard typo-tolerant text search (agrep, fuse.js): the Bitap algorithm
// in Wu and Manber's form, a bit-parallel run of the pattern allowing k substitutions, insertions
// and deletions. https://en.wikipedia.org/wiki/Bitap_algorithm and Wu & Manber, "Fast text
// searching allowing errors", CACM 35(10), 1992. It reports where matches end; the start of each
// comes from a small backwards edit-distance table (Sellers, 1980) over the last pattern + k bytes.
// simplify: the pattern must fit a machine word, so a longer query is searched exactly.
constexpr std::size_t max_bitap_bytes = 63;
constexpr std::size_t max_errors = 2;
constexpr std::size_t max_window = max_bitap_bytes + max_errors;

using Masks = std::array<std::uint64_t, 256>;

Masks pattern_masks(std::string_view pattern) {
    Masks masks{};
    for (std::size_t i = 0; i < pattern.size(); ++i) masks[static_cast<unsigned char>(fold(pattern[i]))] |= std::uint64_t{1} << i;
    return masks;
}

std::string folded(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), fold);
    return out;
}

struct Candidate {
    std::size_t begin = 0, end = 0;
    std::size_t errors = 0;
};

bool better(const Candidate& a, const Candidate& b) {
    return a.errors != b.errors ? a.errors < b.errors : a.end - a.begin > b.end - b.begin;
}

// Where, among the bytes before `end`, a match of `pattern` with the fewest edits begins; the
// longest such match when several tie.
std::size_t match_begin(std::string_view text, std::size_t end, std::string_view pattern, std::size_t k) {
    const std::size_t m = pattern.size(), window = std::min(m + k, end);
    std::array<std::size_t, max_window + 1> prev{}, cur{};
    for (std::size_t j = 0; j <= window; ++j) prev[j] = j;
    for (std::size_t i = 1; i <= m; ++i) {
        cur[0] = i;
        for (std::size_t j = 1; j <= window; ++j) {
            const std::size_t cost = pattern[m - i] == fold(text[end - j]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        prev = cur;
    }
    std::size_t best = 0;
    for (std::size_t j = 1; j <= window; ++j) if (prev[j] <= prev[best]) best = j;
    return end - best;
}

// Calls on_end(end, errors) for every position where the pattern ends with at most k errors.
template <typename OnEnd>
void bitap_ends(std::string_view text, const Masks& masks, std::size_t m, std::size_t k, OnEnd on_end) {
    std::array<std::uint64_t, max_errors + 1> row{};
    for (std::size_t d = 0; d <= k; ++d) row[d] = (std::uint64_t{1} << d) - 1;
    const std::uint64_t accept = std::uint64_t{1} << (m - 1);
    for (std::size_t pos = 0; pos < text.size(); ++pos) {
        const std::uint64_t mask = masks[static_cast<unsigned char>(fold(text[pos]))];
        std::uint64_t before = row[0];
        row[0] = ((row[0] << 1) | 1) & mask;
        for (std::size_t d = 1; d <= k; ++d) {
            const std::uint64_t old = row[d];
            row[d] = (((old << 1) | 1) & mask) | before | ((before << 1) | 1) | ((row[d - 1] << 1) | 1);
            before = old;
        }
        for (std::size_t d = 0; d <= k; ++d)
            if (row[d] & accept) { on_end(pos + 1, d); break; }
    }
}

Candidate on_char_boundaries(std::string_view text, Candidate c) {
    c.begin = core::utf8::snap(text, c.begin);
    while (c.end < text.size() && core::utf8::is_continuation(text[c.end])) ++c.end;
    return c;
}

// Matches in one line, non-overlapping: of the candidates that overlap, the best one is kept.
void fuzzy_matches_in(std::string_view text, std::size_t block, std::string_view pattern, std::size_t k, const Masks& masks,
                      std::size_t limit, std::vector<Range>& out) {
    std::optional<Candidate> pending;
    const auto flush = [&] {
        if (pending) out.push_back({{block, pending->begin}, {block, pending->end}});
        pending.reset();
    };
    bitap_ends(text, masks, pattern.size(), k, [&](std::size_t end, std::size_t errors) {
        if (out.size() >= limit) return;
        const auto c = on_char_boundaries(text, {match_begin(text, end, pattern, k), end, errors});
        if (pending && c.begin < pending->end) {
            if (better(c, *pending)) pending = c;
            return;
        }
        flush();
        pending = c;
    });
    if (out.size() < limit) flush();
}

std::vector<Range> fuzzy_find_all(const Document& doc, std::string_view needle, std::size_t k, std::size_t limit) {
    std::vector<Range> out;
    const auto pattern = folded(needle);
    const auto masks = pattern_masks(pattern);
    for (std::size_t i = 0; i < doc.size() && out.size() < limit; ++i) fuzzy_matches_in(doc[i].text, i, pattern, k, masks, limit, out);
    return out;
}

bool whole_word_at(std::string_view text, std::size_t at, std::size_t n) {
    return (at == 0 || !is_word_byte(text[at - 1])) && (at + n >= text.size() || !is_word_byte(text[at + n]));
}

// Where `needle` occurs in `text`, with a searcher built once for the needle.
template <typename Searcher>
void matches_in(std::string_view text, std::size_t block, std::size_t n, const Searcher& searcher, bool whole_word,
                std::size_t limit, std::vector<Range>& out) {
    for (auto it = text.begin(); it != text.end();) {
        const auto [from, to] = searcher(it, text.end());
        if (from == text.end()) break;
        const auto at = static_cast<std::size_t>(from - text.begin());
        if (whole_word && !whole_word_at(text, at, n)) { it = from + 1; continue; }
        out.push_back({{block, at}, {block, at + n}});
        if (out.size() >= limit) return;
        it = to;   // after the match: matches never overlap, so each can be replaced
    }
}

} // namespace

std::vector<Range> find_all(const Document& doc, std::string_view needle, FindOptions options, std::size_t limit) {
    std::vector<Range> out;
    if (needle.empty() || needle.find('\n') != std::string_view::npos) return out;
    const auto k = fuzzy_errors(core::utf8::count(needle));
    if (options.fuzzy && k > 0 && needle.size() <= max_bitap_bytes) return fuzzy_find_all(doc, needle, k, limit);
    if (options.fuzzy) options = {.case_sensitive = false, .whole_word = false};
    const auto each_block = [&](const auto& searcher) {
        for (std::size_t i = 0; i < doc.size() && out.size() < limit; ++i)
            matches_in(doc[i].text, i, needle.size(), searcher, options.whole_word, limit, out);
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
