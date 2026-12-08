#pragma once

#include <prism/text/document.hpp>

#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

// Finding and replacing in a document (doc/design/text-stack.md): Boyer-Moore-Horspool
// (std::boyer_moore_horspool_searcher) block by block, so a match never spans a newline.
//
//   matches.set(text::find_all(doc, query));          // shown with .highlights(matches)
//   text::replace_all(doc, "old", "new");             // one undo step
//
// Fuzzy mode is the Bitap algorithm (agrep, fuse.js) with Levenshtein distance: "funcion" finds
// "function". It is for text; lists and filters rank by letters in order instead (text/fuzzy.hpp).
// A needle over 63 bytes is searched exactly.
//
// simplify: ignoring case folds ASCII letters only, and a needle holding a newline finds nothing.
// Unicode case folding and multi-line needles when a search needs them.
namespace prism::text {

struct FindOptions {
    bool case_sensitive = true;
    bool whole_word = false;   // not inside a longer word (letters, digits, _; a non-ASCII letter counts)
    bool fuzzy = false;        // typo-tolerant: a match may differ from the needle by a few letters
                               // (fuzzy_errors); the two flags above are ignored, and replace_all
                               // replaces nothing
};

// How many letters a typo-tolerant match may get wrong, by the needle's length in characters:
// none up to 3, one up to 7, two from 8. Each substituted, missing or extra letter counts one.
// simplify: a fixed table; tune it if real searches find too much or too little.
[[nodiscard]] std::size_t fuzzy_errors(std::size_t query_chars);

// What a caller that only needs a cheap count passes to find_all (the find bar shows "10000+").
// simplify: counting further belongs to an incremental search. find_next and replace_all never cap.
inline constexpr std::size_t find_limit = 10000;
inline constexpr std::size_t no_limit = std::numeric_limits<std::size_t>::max();

// At most `limit` matches, in document order.
[[nodiscard]] std::vector<Range> find_all(const Document& doc, std::string_view needle, FindOptions options = {},
                                          std::size_t limit = no_limit);

// The first match starting at or after `from`, else the first from the top (it wraps around).
[[nodiscard]] std::optional<Range> find_next(const Document& doc, std::string_view needle, Position from,
                                             FindOptions options = {});

// Every match replaced, as one undo step. Returns how many.
std::size_t replace_all(Document& doc, std::string_view needle, std::string_view with, FindOptions options = {});

} // namespace prism::text
