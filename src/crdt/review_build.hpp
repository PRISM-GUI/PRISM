#pragma once

#include <prism/crdt/review.hpp>
#include <prism/text/document.hpp>

#include <ycpp/any.hpp>
#include <ycpp/text.hpp>

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The pieces a review is built from: two walks of one shared text (what the merge holds, and what the
// original's reader saw), turned into the text to show and the changes left, and the bookkeeping a
// Review keeps between actions. In src/crdt/ because it names ycpp's run type; the build below is a
// pure function over those runs, so it is tested directly, with hand-made runs and no replica.
namespace prism::crdt {

class Doc;

namespace review_detail {

// A change is settled by the ids of the items that made it: ycpp's {client, clock}, ordered as a
// pair. One change can hold several, since an insertion comes back as several runs where their
// attributes differ.
using ItemId = std::pair<std::uint64_t, std::uint32_t>;

ItemId id_of(const ycpp::ID& id);

// What a run does to the text the original held: added text, removed text, or text both have, whose
// formatting may differ.
enum class Mark : std::uint8_t { none, added, removed };

// One shown run: its bytes in the review's text, and where they come from in the original.
struct Piece {
    std::size_t begin = 0, end = 0;
    Mark mark = Mark::none;
};

struct Built {
    prism::text::Document document;
    std::vector<Review::Change> changes;         // in document order
    std::vector<std::vector<ItemId>> ids;        // one list per change: every run it came from
    std::vector<Piece> pieces;                   // one per run the review shows, in order
};

// The review of one merged text: `merged` is the shared text after the fork (its runs carry the
// ychange marks), `original` the same text as the original's reader saw it (no marks), and `settled`
// the ids of the changes already accepted or dropped, which are left out. Formatting is compared on
// the inline styles only: a block's kind is shown as the merge has it, not reported as a change.
Built build(const std::vector<ycpp::TextRun>& merged, const std::vector<ycpp::TextRun>& original,
            const std::set<ItemId>& settled);

// Where a byte of the review's text comes from in the original's: the bytes of the runs it shows,
// added runs counting for none, so an offset inside added text names the byte it would be inserted
// before.
std::size_t original_offset(const std::vector<Piece>& pieces, std::size_t review_offset);

} // namespace review_detail

// What a Review holds between actions: where it came from, what it shows, and what is settled. The
// Doc that built it fills it (doc.cpp), so ycpp stays in src/crdt/.
struct Review::Impl {
    const Doc* original = nullptr;
    const Doc* fork = nullptr;
    std::string key;
    prism::text::Document document;
    std::vector<Review::Change> changes;
    std::vector<std::vector<review_detail::ItemId>> ids;
    std::vector<review_detail::Piece> pieces;
    std::set<review_detail::ItemId> settled;
};

} // namespace prism::crdt
