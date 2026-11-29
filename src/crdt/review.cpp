// The review of one fork: two walks of one merged text become the text to show, with the agent's
// additions and removals marked, and the changes left to accept or reject. The part that turns runs
// into blocks and changes is pure and tested directly; the rest applies an accepted change to the
// original as the user could have written it.
#include <prism/crdt/review.hpp>

#include <prism/crdt/doc.hpp>

#include "review_build.hpp"
#include "rich_text.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::crdt {

namespace {

using prism::text::Block;
using prism::text::Document;
using prism::text::Position;
using prism::text::Range;
using prism::text::Span;
using prism::text::Style;

const ycpp::Any* attribute_of(const ycpp::AnyMap& map, std::string_view name) {
    for (const auto& [key, value] : map.entries)
        if (std::string_view(key) == name) return &value;
    return nullptr;
}

// What the ychange mark on a run says of its characters: added since the original's snapshot, removed
// since it, or there in both (where their formatting may still differ).
review_detail::Mark mark_of(const ycpp::AnyMap& attributes) {
    const ycpp::Any* change = attribute_of(attributes, "ychange");
    if (change == nullptr || change->kind() != ycpp::AnyKind::map) return review_detail::Mark::none;
    const ycpp::Any* type = attribute_of(change->as_map(), "type");
    if (type == nullptr || type->kind() != ycpp::AnyKind::string) return review_detail::Mark::none;
    if (type->as_string() == "added") return review_detail::Mark::added;
    if (type->as_string() == "removed") return review_detail::Mark::removed;
    return review_detail::Mark::none;
}

// One run as the review shows it: the mark, whether it is settled already, and the attributes to
// display. The mark comes out of them: it is the review's own notation, not a peer's formatting.
struct Shown {
    ycpp::TextRun run;
    review_detail::Mark mark = review_detail::Mark::none;
    bool settled = false;
};

std::vector<Shown> shown_runs(const std::vector<ycpp::TextRun>& merged,
                              const std::set<review_detail::ItemId>& settled) {
    std::vector<Shown> shown;
    shown.reserve(merged.size());
    for (const ycpp::TextRun& run : merged) {
        if (rich_detail::run_text(run).empty()) continue;
        Shown entry{run, mark_of(run.attributes), settled.contains(review_detail::id_of(run.id))};
        std::erase_if(entry.run.attributes.entries,
                      [](const auto& one) { return std::string_view(one.first) == "ychange"; });
        if (entry.mark == review_detail::Mark::added && entry.settled) continue;
        shown.push_back(std::move(entry));
    }
    return shown;
}

// One stay of one attribute map over a stretch of the text: what the original's reader saw there.
struct Segment {
    std::size_t begin = 0, end = 0;
    const ycpp::AnyMap* attributes = nullptr;
};

std::vector<Segment> segments_of(const std::vector<ycpp::TextRun>& runs) {
    std::vector<Segment> segments;
    std::size_t at = 0;
    for (const ycpp::TextRun& run : runs) {
        const std::string_view text = rich_detail::run_text(run);
        if (text.empty()) continue;
        segments.push_back({at, at + text.size(), &run.attributes});
        at += text.size();
    }
    return segments;
}

const ycpp::AnyMap* attributes_at(const std::vector<Segment>& segments, std::size_t offset) {
    for (const Segment& segment : segments)
        if (segment.begin <= offset && offset < segment.end) return segment.attributes;
    return nullptr;
}

// The spans [begin, end) of `blocks` covers, as one span of `style`: a decoration over bytes a review
// marks, which no block attribute speaks of.
void mark_range(std::vector<Block>& blocks, std::size_t begin, std::size_t end, Style style) {
    std::size_t base = 0;
    for (Block& block : blocks) {
        const std::size_t stop = std::min(end, base + block.text.size());
        if (begin < stop) block.spans.push_back({begin > base ? begin - base : 0, stop - base, style, {}});
        base += block.text.size() + 1;   // and the newline that ends it
        if (base >= end) break;
    }
}

// The bytes where one shown run's formatting differs from the original's, as elementary intervals of
// the two runs' texts: adjacent ones from the same run make one change.
struct FormatChange {
    std::size_t begin = 0, end = 0;   // bytes of the review's text
    std::size_t run = 0;              // which shown run, for the id that settles it
};

void add_change(std::vector<FormatChange>& changes, FormatChange change) {
    if (!changes.empty() && changes.back().end == change.begin && changes.back().run == change.run)
        changes.back().end = change.end;
    else
        changes.push_back(change);
}

std::vector<FormatChange> differing(const std::vector<ycpp::TextRun>& shown,
                                    const std::vector<review_detail::Piece>& pieces,
                                    const std::vector<Segment>& before) {
    std::vector<FormatChange> changes;
    std::size_t segment = 0;
    std::size_t original = 0;   // where this run's text starts in the original's
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const std::size_t length = pieces[i].end - pieces[i].begin;
        // The original's own walk holds the text the agent removed too: its snapshot does not know
        // that deletion, so the run still counts here, and the shift stays right for what follows.
        if (pieces[i].mark == review_detail::Mark::added) continue;
        const std::size_t begin = original;
        const std::size_t end = original + length;
        const std::size_t shift = pieces[i].begin - begin;   // review offset = original offset + shift
        original = end;
        if (pieces[i].mark == review_detail::Mark::removed) continue;   // going away: its look no longer matters
        std::size_t at = begin;
        while (at < end && segment < before.size()) {
            if (before[segment].end <= at) {
                ++segment;
                continue;
            }
            if (before[segment].begin > at) {
                at = before[segment].begin;
                continue;
            }
            const std::size_t stop = std::min(end, before[segment].end);
            if (!rich_detail::same_inline(shown[i].attributes, *before[segment].attributes))
                add_change(changes, {at + shift, stop + shift, i});
            at = stop;
        }
    }
    return changes;
}

// The span of `style` a Document carries over the whole of `range`, or null: a review's formatting
// change lives inside one block.
const Span* covering(const Document& document, const Range& range, Style style) {
    if (range.begin.block != range.end.block || range.begin.block >= document.size()) return nullptr;
    for (const Span& span : document[range.begin.block].spans)
        if (span.style == style && span.begin <= range.begin.byte && span.end >= range.end.byte)
            return &span;
    return nullptr;
}

bool same_span(const Span* a, const Span* b) {
    if (a == nullptr || b == nullptr) return a == nullptr && b == nullptr;
    return a->target == b->target;
}

// Makes the original's formatting say what the review shows over `to`, writing only where the two
// differ: a Document always emits a change for a style call, bound to a Doc as to the peers.
void apply_format(Document& target, const Document& review, const Range& from, const Range& to) {
    for (const Style style : rich_detail::inline_styles()) {
        const Span* wanted = covering(review, from, style);
        if (same_span(wanted, covering(target, to, style))) continue;
        if (wanted == nullptr) target.unstyle(to, style);
        else target.style(to, style, wanted->target);
    }
}

// Whether two blocks look the same: what an insertion has to bring over, and only where it differs.
bool same_look(const Block& a, const Block& b) {
    return a.kind == b.kind && a.level == b.level && a.info == b.info;
}

// An insertion carries plain characters. The review knows what the agent meant them to be, so each
// block the insertion opened takes its kind, level and info from the review, and the characters take
// the review's inline styles; the inserted mark is a decoration, not one of them, so it stays out of
// the shared text.
void format_inserted(Document& target, const Document& review, const Range& shown, const Range& into) {
    for (std::size_t i = 0; shown.begin.block + i <= shown.end.block; ++i) {
        const std::size_t from = shown.begin.block + i;
        const std::size_t to = into.begin.block + i;
        if (from >= review.size() || to >= target.size()) return;
        const std::size_t first = i == 0 ? shown.begin.byte : 0;
        const std::size_t last = from == shown.end.block ? shown.end.byte : review[from].text.size();
        if (last <= first) continue;
        const std::size_t at = i == 0 ? into.begin.byte : 0;
        apply_format(target, review, {{from, first}, {from, last}}, {{to, at}, {to, at + last - first}});
        if (!same_look(target[to], review[from]))
            target.set_kind(to, review[from].kind, review[from].level, review[from].info);
    }
}

// Applies one accepted change to the original's Document, as the user could have written it, and says
// how many bytes it added there (a deletion counts negative) for the changes after it.
std::ptrdiff_t apply_change(Document& target, const Document& review, const Review::Change& change,
                            const std::vector<review_detail::Piece>& pieces, std::ptrdiff_t shift) {
    const auto begin = static_cast<std::ptrdiff_t>(
                           review_detail::original_offset(pieces, review.offset_of(change.range.begin))) +
                       shift;
    const auto end = static_cast<std::ptrdiff_t>(
                         review_detail::original_offset(pieces, review.offset_of(change.range.end))) +
                     shift;
    // Never negative: every change lies after the ones this shift counts.
    const auto from = static_cast<std::size_t>(begin);
    const auto to = static_cast<std::size_t>(end);
    switch (change.kind) {
        case Review::Kind::inserted: {
            const std::string text = review.text(change.range);
            const Position at = target.position_at(from);
            const Position end = target.insert(at, text);
            format_inserted(target, review, change.range, {at, end});
            return static_cast<std::ptrdiff_t>(text.size());
        }
        case Review::Kind::deleted:
            target.erase({target.position_at(from), target.position_at(to)});
            return -static_cast<std::ptrdiff_t>(to - from);
        case Review::Kind::formatted:
            apply_format(target, review, change.range, {target.position_at(from), target.position_at(to)});
            return 0;
    }
    return 0;
}

} // namespace

namespace review_detail {

ItemId id_of(const ycpp::ID& id) { return {id.client, id.clock}; }

Built build(const std::vector<ycpp::TextRun>& merged, const std::vector<ycpp::TextRun>& original,
            const std::set<ItemId>& settled) {
    const std::vector<Shown> shown = shown_runs(merged, settled);
    const std::vector<Segment> before = segments_of(original);

    std::vector<ycpp::TextRun> display;
    std::vector<Piece> pieces;
    std::size_t at = 0;   // a byte of the review's text
    for (const Shown& entry : shown) {
        const std::string_view text = rich_detail::run_text(entry.run);
        if (text.empty()) continue;
        display.push_back(entry.run);
        pieces.push_back({at, at + text.size(), entry.mark});
        at += text.size();
    }

    // What the agent's formatting changed is read before settling drops a run back to the original's.
    const std::vector<FormatChange> compared = differing(display, pieces, before);

    // A settled change still shows the original's own look: a removal the user rejected, or a
    // formatting they rejected, reads there as it did before the fork, and stops being a change.
    std::size_t original_at = 0;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const bool shifted = pieces[i].mark != Mark::added;
        if (shifted && shown[i].settled) {
            if (const ycpp::AnyMap* attributes = attributes_at(before, original_at))
                display[i].attributes = *attributes;
            pieces[i].mark = Mark::none;
        }
        if (shifted) original_at += pieces[i].end - pieces[i].begin;
    }

    std::vector<FormatChange> formats;
    for (const FormatChange& change : compared)
        if (!shown[change.run].settled) formats.push_back(change);

    std::vector<Block> blocks = rich_detail::blocks_in(display);
    for (const Piece& piece : pieces) {
        if (piece.mark == Mark::added) mark_range(blocks, piece.begin, piece.end, Style::inserted);
        if (piece.mark == Mark::removed) mark_range(blocks, piece.begin, piece.end, Style::deleted);
    }
    for (const FormatChange& change : formats)
        mark_range(blocks, change.begin, change.end, Style::inserted);

    Built built;
    built.document = Document{std::move(blocks)};

    std::vector<std::pair<Review::Change, std::vector<ItemId>>> found;
    std::size_t marked_end = 0;   // where the change being built ends, in review bytes
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        if (pieces[i].mark == Mark::none) continue;
        const Review::Kind kind =
            pieces[i].mark == Mark::added ? Review::Kind::inserted : Review::Kind::deleted;
        // Adjacent runs marked alike are one change: an insertion comes back as several runs where
        // their attributes differ (a word, then the newline carrying its block kind), and accepting
        // it once is what the user asked for.
        const bool joins =
            !found.empty() && found.back().first.kind == kind && marked_end == pieces[i].begin;
        if (joins) {
            found.back().first.range.end = built.document.position_at(pieces[i].end);
            found.back().second.push_back(id_of(display[i].id));
        } else {
            found.push_back({{kind,
                              {built.document.position_at(pieces[i].begin),
                               built.document.position_at(pieces[i].end)}},
                             {id_of(display[i].id)}});
        }
        marked_end = pieces[i].end;
    }
    for (const FormatChange& change : formats)
        found.push_back({{Review::Kind::formatted,
                          {built.document.position_at(change.begin),
                           built.document.position_at(change.end)}},
                         {id_of(display[change.run].id)}});

    std::ranges::stable_sort(found, [](const auto& x, const auto& y) {
        return x.first.range.begin < y.first.range.begin;
    });
    for (auto& [change, ids] : found) {
        built.changes.push_back(std::move(change));
        built.ids.push_back(std::move(ids));
    }
    built.pieces = std::move(pieces);
    return built;
}

std::size_t original_offset(const std::vector<Piece>& pieces, std::size_t review_offset) {
    std::size_t mapped = 0;
    for (const Piece& piece : pieces) {
        const std::size_t inside = review_offset <= piece.begin
                                       ? 0
                                       : std::min(review_offset, piece.end) - piece.begin;
        if (piece.mark != Mark::added) mapped += inside;
        if (review_offset <= piece.end) break;
    }
    return mapped;
}

} // namespace review_detail

Review::Review(const Doc& original, const Doc& fork, std::string_view key)
    : impl_(std::make_unique<Impl>()) {
    impl_->original = &original;
    impl_->fork = &fork;
    impl_->key = std::string(key);
}

Review::Review(Review&&) noexcept = default;
Review& Review::operator=(Review&&) noexcept = default;
Review::~Review() = default;

const prism::text::Document& Review::document() const { return impl_->document; }

const std::vector<Review::Change>& Review::changes() const { return impl_->changes; }

std::size_t Review::size() const { return impl_->changes.size(); }

void Review::accept(std::size_t index) {
    prism::text::Document* target = impl_->original->bound_text(impl_->key);
    if (target == nullptr || index >= impl_->changes.size()) return;
    apply_change(*target, impl_->document, impl_->changes[index], impl_->pieces, 0);
    settle(index);
    rebuild();
}

void Review::reject(std::size_t index) {
    if (index >= impl_->ids.size()) return;
    settle(index);
    rebuild();
}

void Review::accept_all() {
    prism::text::Document* target = impl_->original->bound_text(impl_->key);
    if (target == nullptr) return;
    std::ptrdiff_t shift = 0;
    for (const Change& change : impl_->changes)
        shift += apply_change(*target, impl_->document, change, impl_->pieces, shift);
    settle_all();
    rebuild();
}

void Review::reject_all() {
    settle_all();
    rebuild();
}

// A change goes by every run it came from: an insertion that arrived as a word and a newline leaves
// nothing behind when it settles.
void Review::settle(std::size_t index) {
    impl_->settled.insert(impl_->ids[index].begin(), impl_->ids[index].end());
}

void Review::settle_all() {
    for (const std::vector<review_detail::ItemId>& ids : impl_->ids)
        impl_->settled.insert(ids.begin(), ids.end());
}

// simplify: one action rebuilds the whole review, the walk included; upgrade: track the runs an
// action touched and re-walk only those.
void Review::rebuild() { impl_->original->build_review(*this, *impl_->fork); }

Review Doc::review(const Doc& fork, std::string_view key) const {
    Review review(*this, fork, key);
    build_review(review, fork);
    return review;
}

} // namespace prism::crdt
