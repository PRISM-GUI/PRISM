#pragma once

#include <prism/text/document.hpp>

#include <ycpp/any.hpp>
#include <ycpp/text.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The mapping between text::Document's formatting and the attributes a Yjs text carries in the shape
// y-quill writes (doc/design/sync.md step 5): the five rich styles on the characters, and a block's
// kind, level and info on the newline that ends it. Pure functions over ycpp's delta types, so the
// binding in doc.cpp reads as a sequence of steps and this can be read on its own.
//
// The text a binding shares is the Document's text (its blocks joined by '\n') followed by one more
// '\n', so that every block, the last one included, has a newline to carry its kind. A text a peer
// wrote some other way is read as what it says: its last block ends with the text.
namespace prism::crdt::rich_detail {

// Two blocks that say the same thing: text, spans, kind, level and info alike (a version differs at
// every write and says nothing).
bool same_format(const prism::text::Block& a, const prism::text::Block& b);

// What a run reads as: its characters, or U+FFFC for an embed (a Quill image), which is one unit of
// the shared text, as a plain binding shows it.
std::string_view run_text(const ycpp::TextRun& run);

// Whether two attribute maps carry the same inline formatting: the five rich styles, a link's target
// compared, and whatever else they hold ignored.
bool same_inline(const ycpp::AnyMap& a, const ycpp::AnyMap& b);

// The value a map holds under `key`, or null. An attribute map holds a handful of keys, so a search
// is the lookup, and this is the one copy of it.
const ycpp::Any* find_entry(const ycpp::AnyMap& map, std::string_view key);

// The five styles a run of shared text can carry, a link's target included: what a formatting change
// compares and applies.
std::span<const prism::text::Style> inline_styles();

// The blocks of a shared text, its runs split at each newline. A run's inline attributes become the
// spans of the characters it covers, and the attributes of the newline ending a block become that
// block's kind, level and info, with the marker or number a display needs rebuilt here rather than
// sent. An attribute this code does not know is left out, never refused.
std::vector<prism::text::Block> blocks_in(const std::vector<ycpp::TextRun>& runs);

// The attributes an insert at byte `begin` of `block` carries: the inline styles the bytes there
// cover, and the attributes this code does not know as they are in force at `index` of the shared
// text. Quill keeps a peer's color on what is typed inside it, and a formatting this code cannot
// show has to survive being typed in.
ycpp::AnyMap insert_attributes(const prism::text::Block& block, std::size_t begin,
                               const std::vector<ycpp::TextRun>& runs, std::size_t index);

// The attributes the newline ending `block` carries: its kind, level and info, and a null for every
// block attribute the block does not use, so that a kind taken off here is taken off on the peers.
ycpp::AnyMap newline_of(const prism::text::Block& block);

// A piece of a block's characters the shared text has to be formatted to, so that it says what the
// Document does: the bytes, and the map to write (a null for every known style the Document does not
// apply there).
struct Piece {
    std::size_t begin = 0, end = 0;
    ycpp::AnyMap attributes{};
};

// What changed between two versions of one block's formatting: the pieces of `after`'s characters
// whose inline attributes differ from `before`'s, in order. Blocks with different text (or a style
// over no bytes) give nothing.
std::vector<Piece> pieces(const prism::text::Block& before, const prism::text::Block& after);

// Byte offsets in `text` to UTF-16 units: one entry per byte plus the end. A character past U+FFFF
// counts two, which is what a Yjs text counts.
std::vector<std::size_t> unit_offsets(std::string_view text);

} // namespace prism::crdt::rich_detail
