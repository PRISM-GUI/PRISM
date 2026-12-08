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
// simplify: ignoring case folds ASCII letters only, and a needle holding a newline finds nothing.
// Unicode case folding and multi-line needles when a search needs them.
namespace prism::text {

struct FindOptions {
    bool case_sensitive = true;
    bool whole_word = false;   // not inside a longer word (letters, digits, _; a non-ASCII letter counts)
    bool fuzzy = false;        // whole words the needle's letters spell in order (text/fuzzy.hpp); the
                               // two flags above are ignored, and replace_all replaces nothing
};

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
