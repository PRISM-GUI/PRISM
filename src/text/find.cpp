#include <prism/text/find.hpp>
#include <prism/core/case_fold.hpp>
#include <prism/core/utf8.hpp>
#include <prism/text/fuzzy.hpp>
#include <prism/ui/text_segmentation.hpp>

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

char fold(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }   // without tolower's locale lookup

// A line as searched: letters beyond ASCII are folded when the needle has some, which moves no byte.
class SearchedLine {
public:
    explicit SearchedLine(bool folds) : folds_(folds) {}
    std::string_view operator()(std::string_view text) {
        if (!folds_ || !core::has_non_ascii(text)) return text;
        folded_ = core::fold_case_beyond_ascii(text);
        return folded_;
    }

private:
    bool folds_;
    std::string folded_;
};

// Approximate matching, the standard typo-tolerant text search (agrep, fuse.js): the Bitap algorithm
// in Wu and Manber's form, a bit-parallel run of the pattern allowing k substitutions, insertions
// and deletions. https://en.wikipedia.org/wiki/Bitap_algorithm and Wu & Manber, "Fast text
// searching allowing errors", CACM 35(10), 1992. It reports where matches end; the start of each
// comes from a small backwards edit-distance table (Sellers, 1980) over the last pattern + k
// characters. Edits count characters (code points), so "cafe" is one edit from "café".
// simplify: the pattern must fit a machine word, so a query over 63 bytes is searched exactly.
constexpr std::size_t max_bitap_bytes = 63;
constexpr std::size_t max_errors = 2;
constexpr std::size_t max_window = max_bitap_bytes + max_errors;

struct Glyph {
    std::uint32_t cp;
    std::size_t byte;   // where it starts in the line
};

struct Decoded {
    std::uint32_t cp;
    std::size_t size;
};

// One character at i, ASCII letters folded; a byte that is not valid UTF-8 stands for itself, in
// a private range no real character uses.
Decoded decode(std::string_view s, std::size_t i) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) return {static_cast<std::uint32_t>(fold(static_cast<char>(c))), 1};
    const std::size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (len == 0 || i + len > s.size()) return {0x110000u | c, 1};
    std::uint32_t cp = c & (0xFFu >> (len + 1));
    for (std::size_t k = 1; k < len; ++k) {
        if (!core::utf8::is_continuation(s[i + k])) return {0x110000u | c, 1};
        cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3Fu);
    }
    return {cp, len};
}

std::vector<std::uint32_t> characters(std::string_view s) {
    std::vector<std::uint32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        const auto [cp, size] = decode(s, i);
        out.push_back(cp);
        i += size;
    }
    return out;
}

// Bit i of a character's mask is set when the pattern's i-th character is it.
struct Masks {
    std::array<std::uint64_t, 128> ascii{};
    std::vector<std::pair<std::uint32_t, std::uint64_t>> others;   // the pattern's own non-ASCII characters

    explicit Masks(const std::vector<std::uint32_t>& pattern) {
        for (std::size_t i = 0; i < pattern.size(); ++i) bit_of(pattern[i]) |= std::uint64_t{1} << i;
    }
    std::uint64_t& bit_of(std::uint32_t cp) {
        if (cp < 128) return ascii[cp];
        const auto at = std::ranges::find(others, cp, &std::pair<std::uint32_t, std::uint64_t>::first);
        return at != others.end() ? at->second : others.emplace_back(cp, 0).second;
    }
    std::uint64_t of(std::uint32_t cp) const {
        if (cp < 128) return ascii[cp];
        const auto at = std::ranges::find(others, cp, &std::pair<std::uint32_t, std::uint64_t>::first);
        return at != others.end() ? at->second : 0;
    }
};

struct Candidate {
    std::size_t begin = 0, end = 0;   // bytes
    std::size_t errors = 0;
};

bool better(const Candidate& a, const Candidate& b) {
    return a.errors != b.errors ? a.errors < b.errors : a.end - a.begin > b.end - b.begin;
}

// How many characters before `end` (a count of characters) the match of `pattern` with the fewest
// edits begins; the longest such match when several tie.
std::size_t match_length(const std::vector<Glyph>& line, std::size_t end, const std::vector<std::uint32_t>& pattern, std::size_t k) {
    const std::size_t m = pattern.size(), window = std::min(m + k, end);
    std::array<std::size_t, max_window + 1> prev{}, cur{};
    for (std::size_t j = 0; j <= window; ++j) prev[j] = j;
    for (std::size_t i = 1; i <= m; ++i) {
        cur[0] = i;
        for (std::size_t j = 1; j <= window; ++j) {
            const std::size_t cost = pattern[m - i] == line[end - j].cp ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        prev = cur;
    }
    std::size_t best = 0;
    for (std::size_t j = 1; j <= window; ++j) if (prev[j] <= prev[best]) best = j;
    return best;
}

// Calls on_end(characters before the end, byte offset of the end, errors) for every position where
// the pattern ends with at most k errors.
template <std::size_t K, typename OnEnd>
void bitap_ends_k(std::string_view text, const Masks& masks, std::size_t m, OnEnd on_end) {
    std::array<std::uint64_t, max_errors + 1> row{};
    for (std::size_t d = 0; d <= K; ++d) row[d] = (std::uint64_t{1} << d) - 1;
    const std::uint64_t accept = std::uint64_t{1} << (m - 1);
    std::size_t count = 0;
    for (std::size_t pos = 0; pos < text.size(); ++count) {
        const auto [cp, size] = decode(text, pos);
        pos += size;
        const std::uint64_t mask = masks.of(cp);
        std::uint64_t before = row[0];
        row[0] = ((row[0] << 1) | 1) & mask;
        for (std::size_t d = 1; d <= K; ++d) {
            const std::uint64_t old = row[d];
            row[d] = (((old << 1) | 1) & mask) | before | ((before << 1) | 1) | ((row[d - 1] << 1) | 1);
            before = old;
        }
        if (!((row[0] | row[1] | row[2]) & accept)) continue;
        for (std::size_t d = 0; d <= K; ++d)
            if (row[d] & accept) { on_end(count + 1, pos, d); break; }
    }
}

// K is a template argument so the error rows stay in registers.
template <typename OnEnd>
void bitap_ends(std::string_view text, const Masks& masks, std::size_t m, std::size_t k, OnEnd on_end) {
    if (k == 1) bitap_ends_k<1>(text, masks, m, on_end);
    else bitap_ends_k<2>(text, masks, m, on_end);
}

void decode_line(std::string_view text, std::vector<Glyph>& line) {
    line.clear();
    for (std::size_t i = 0; i < text.size();) {
        const auto [cp, size] = decode(text, i);
        line.push_back({cp, i});
        i += size;
    }
}

// The pigeonhole filter: split the pattern into k + 1 pieces; a line holding a match with at most k
// errors holds one of the pieces exactly (an edit damages one piece at most). A line holding none is
// skipped without running Bitap. Navarro, "A guided tour to approximate string matching", ACM
// Computing Surveys 33(1), 2001, section 8; Wu & Manber (1992) partition the pattern the same way.
class Pieces {
public:
    Pieces(std::string_view needle, std::size_t k) {
        const auto chars = characters(needle).size();
        std::size_t from = 0;
        for (std::size_t i = 0; i <= k; ++i) {
            const std::size_t take = chars / (k + 1) + (i < chars % (k + 1) ? 1 : 0);
            std::size_t to = from;
            for (std::size_t c = 0; c < take; ++c) to += decode(needle, to).size;
            pieces_.emplace_back(needle.substr(from, to - from));
            for (auto& b : pieces_.back()) b = fold(b);
            starts_[static_cast<unsigned char>(pieces_.back().front())] = true;
            starts_[static_cast<unsigned char>(upper(pieces_.back().front()))] = true;
            from = to;
        }
    }
    bool in(std::string_view text) const {
        for (std::size_t i = 0; i < text.size(); ++i)
            if (starts_[static_cast<unsigned char>(text[i])] && any_at(text, i)) return true;
        return false;
    }

private:
    static char upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - ('a' - 'A')) : c; }
    bool any_at(std::string_view text, std::size_t i) const {
        return std::ranges::any_of(pieces_, [&](const std::string& p) {
            return i + p.size() <= text.size() &&
                   std::ranges::equal(p, text.substr(i, p.size()), {}, {}, [](char c) { return fold(c); });
        });
    }
    std::vector<std::string> pieces_;
    std::array<bool, 256> starts_{};
};

struct FuzzyQuery {
    std::vector<std::uint32_t> pattern;
    Masks masks;
    std::size_t k;
    Pieces pieces;
};

// Matches in one line, non-overlapping: of the candidates that overlap, the best one is kept. `line`
// is scratch, decoded only when the line has a match.
void fuzzy_matches_in(std::string_view text, std::size_t block, const FuzzyQuery& q, std::size_t limit,
                      std::vector<Glyph>& line, std::vector<Range>& out) {
    if (!q.pieces.in(text)) return;
    std::optional<Candidate> pending;
    const auto flush = [&] {
        if (pending) out.push_back({{block, pending->begin}, {block, pending->end}});
        pending.reset();
    };
    bool decoded = false;
    bitap_ends(text, q.masks, q.pattern.size(), q.k, [&](std::size_t end, std::size_t end_byte, std::size_t errors) {
        if (out.size() >= limit) return;
        if (!std::exchange(decoded, true)) decode_line(text, line);
        const Candidate c{line[end - match_length(line, end, q.pattern, q.k)].byte, end_byte, errors};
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
    auto pattern = characters(needle);
    const FuzzyQuery q{pattern, Masks{pattern}, k, Pieces{needle, k}};
    std::vector<Glyph> line;
    SearchedLine searched{core::has_non_ascii(needle)};
    for (std::size_t i = 0; i < doc.size() && out.size() < limit; ++i)
        fuzzy_matches_in(searched(doc[i].text), i, q, limit, line, out);
    return out;
}

bool whole_word_at(std::string_view text, std::size_t at, std::size_t n) {
    return (at == 0 || !is_word_before(text, at)) &&
           (at + n >= text.size() || !is_word_at(text, at + n));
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
    const bool folds = (options.fuzzy || !options.case_sensitive) && core::has_non_ascii(needle);
    const std::string folded = folds ? core::fold_case_beyond_ascii(needle) : std::string{};
    if (folds) needle = folded;
    const auto k = fuzzy_errors(core::utf8::count(needle));
    if (options.fuzzy && k > 0 && needle.size() <= max_bitap_bytes) return fuzzy_find_all(doc, needle, k, limit);
    if (options.fuzzy) options = {.case_sensitive = false, .whole_word = false};
    SearchedLine searched{folds};
    const auto each_block = [&](const auto& searcher) {
        for (std::size_t i = 0; i < doc.size() && out.size() < limit; ++i)
            matches_in(searched(doc[i].text), i, needle.size(), searcher, options.whole_word, limit, out);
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
