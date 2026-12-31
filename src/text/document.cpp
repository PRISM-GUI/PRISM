#include <prism/text/document.hpp>
#include <prism/core/utf8.hpp>

#include "sections.hpp"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <string_view>
#include <utility>

namespace prism::text {

namespace {

// The same block but for its version: what an assign keeps, so its layout is not done again.
bool same_block(const Block& a, const Block& b) {
    const auto same_columns = a.columns == b.columns || (a.columns && b.columns && *a.columns == *b.columns);
    return a.text == b.text && a.spans == b.spans && a.kind == b.kind && a.level == b.level && a.info == b.info
        && a.source_line == b.source_line && a.inside == b.inside && a.loose == b.loose && a.align == b.align
        && a.space_after == b.space_after && a.tone == b.tone && a.bubble == b.bubble && same_columns;
}

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    for (std::size_t nl; (nl = text.find('\n', start)) != std::string_view::npos; start = nl + 1)
        lines.push_back(text.substr(start, nl - start));
    lines.push_back(text.substr(start));
    return lines;
}

// The columns a text takes, roughly: a character past the alphabets (CJK, emoji) counts for two.
int characters(std::string_view text) {
    int n = 0;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte & 0xC0) != 0x80) n += byte >= 0xE2 ? 2 : 1;
    }
    return n;
}

// `n` bytes inserted at `at`: spans after it move, a span around it grows, and a span ending
// right there grows only if its style does.
void spans_after_insert(std::vector<Span>& spans, std::size_t at, std::size_t n) {
    for (auto& s : spans) {
        if (s.begin >= at) { s.begin += n; s.end += n; }
        else if (s.end > at || (s.end == at && grows_at_end(s.style))) s.end += n;
    }
}

// Bytes [a, b) erased: a span loses what was inside, and one left empty goes.
void spans_after_erase(std::vector<Span>& spans, std::size_t a, std::size_t b) {
    auto map = [&](std::size_t x) { return x <= a ? x : x >= b ? x - (b - a) : a; };
    for (auto& s : spans) { s.begin = map(s.begin); s.end = map(s.end); }
    std::erase_if(spans, [](const Span& s) { return s.begin >= s.end; });
}

// The spans of a block cut at `at`: the part before it, and the part after it moved to start at 0.
std::vector<Span> spans_before(const std::vector<Span>& spans, std::size_t at) {
    std::vector<Span> out;
    for (auto s : spans)
        if (s.begin < at) { s.end = std::min(s.end, at); out.push_back(std::move(s)); }
    return out;
}
std::vector<Span> spans_from(const std::vector<Span>& spans, std::size_t at, std::size_t new_start) {
    std::vector<Span> out;
    for (auto s : spans)
        if (s.end > at) {
            s.begin = std::max(s.begin, at) - at + new_start;
            s.end = s.end - at + new_start;
            out.push_back(std::move(s));
        }
    return out;
}

// Sorted, and spans of one style and target that touch or overlap made one.
void normalize(std::vector<Span>& spans) {
    std::ranges::sort(spans, [](const Span& x, const Span& y) {
        return std::tie(x.style, x.target, x.begin) < std::tie(y.style, y.target, y.begin);
    });
    std::vector<Span> out;
    for (auto& s : spans) {
        if (!out.empty() && out.back().style == s.style && out.back().target == s.target && s.begin <= out.back().end
            && s.style != Style::image)   // two images side by side are two
            out.back().end = std::max(out.back().end, s.end);
        else
            out.push_back(std::move(s));
    }
    std::ranges::sort(out, [](const Span& x, const Span& y) { return std::tie(x.begin, x.end) < std::tie(y.begin, y.end); });
    spans = std::move(out);
}

// The bytes of block `i` a range covers.
std::pair<std::size_t, std::size_t> bytes_in(const Range& r, std::size_t i, std::size_t length) {
    return {i == r.begin.block ? r.begin.byte : 0, i == r.end.block ? r.end.byte : length};
}

Block like(const Block& b, std::string text) {
    Block out;
    out.text = std::move(text);
    out.kind = b.kind;
    out.level = b.level;
    out.info = b.info;
    out.inside = b.inside;
    out.loose = b.loose;
    out.columns = b.columns;
    out.align = b.align;
    out.tone = b.tone;
    return out;
}

bool same_columns(const Block& a, const Block& b) {
    return a.columns == b.columns || (a.columns && b.columns && *a.columns == *b.columns);
}

// Two blocks saying the same thing: a version differs at every write and says nothing.
bool same_format(const Block& a, const Block& b) {
    return a.spans == b.spans && a.kind == b.kind && a.level == b.level && a.info == b.info
        && a.inside == b.inside && a.loose == b.loose && a.align == b.align && a.space_after == b.space_after && same_columns(a, b);
}

// Blocks [first, first + removed) replaced by `inserted` blocks: a mark on a later block moves
// with it; a mark the edit touches goes, since where its range now falls is a parser's guess.
// simplify: block granularity, so an edit in a marked block clears its marks; refine when an
// editor is expected to keep its diagnostics through typing.
std::vector<Mark> shifted_marks(std::vector<Mark> marks, std::size_t first, std::size_t removed,
                                std::size_t inserted) {
    std::erase_if(marks, [&](const Mark& m) {
        return m.range.begin.block < first + removed && m.range.end.block >= first;
    });
    const auto delta = static_cast<std::ptrdiff_t>(inserted) - static_cast<std::ptrdiff_t>(removed);
    for (Mark& m : marks) {
        if (m.range.begin.block < first + removed) continue;   // entirely before the edit: unchanged
        m.range.begin.block = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(m.range.begin.block) + delta);
        m.range.end.block = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(m.range.end.block) + delta);
    }
    return marks;
}

// Blocks [first, first + removed) replaced by `inserted`: a later block moves with the count, one
// in the replaced range stays while the edit has a block for it (typing in a line rewrites it).
// Several blocks joined into one (`inserted == 1`): the one at offset `survivor` gives the line its
// mark, the others lose theirs. One block split into several (`removed == 1`, `inserted > 1`): the
// mark goes to the inserted block at offset `survivor`, the one holding the old line's first character.
std::optional<std::size_t> shifted_block(std::size_t block, std::size_t first, std::size_t removed,
                                         std::size_t inserted, std::size_t survivor) {
    if (block < first) return block;
    if (block < first + removed) {
        if (removed > 1 && inserted == 1) return block - first == survivor ? std::optional{first} : std::nullopt;
        if (removed == 1 && inserted > 1) return first + survivor;
        return block - first < inserted ? std::optional{block} : std::nullopt;
    }
    return block - removed + inserted;
}

std::vector<GutterMark> shifted_gutter_marks(std::vector<GutterMark> marks, std::size_t first,
                                             std::size_t removed, std::size_t inserted, std::size_t survivor) {
    std::vector<GutterMark> out;
    for (GutterMark m : marks)
        if (auto b = shifted_block(m.block, first, removed, inserted, survivor)) out.push_back({*b, m.kind, m.tag});
    return out;
}

std::vector<std::size_t> shifted_blocks(const std::vector<std::size_t>& blocks, std::size_t first, std::size_t removed,
                                        std::size_t inserted, std::size_t survivor) {
    std::vector<std::size_t> out;
    for (std::size_t block : blocks)
        if (const auto b = shifted_block(block, first, removed, inserted, survivor)) out.push_back(*b);
    return out;
}

std::vector<LineCoverage> shifted_coverage(std::vector<LineCoverage> lines, std::size_t first,
                                           std::size_t removed, std::size_t inserted) {
    std::erase_if(lines, [&](const LineCoverage& c) { return c.block >= first && c.block < first + removed; });
    for (LineCoverage& c : lines)
        if (c.block >= first) c.block = c.block - removed + inserted;
    return lines;
}

std::vector<PhantomLine> shifted_phantom_lines(std::vector<PhantomLine> phantoms, std::size_t first,
                                               std::size_t removed, std::size_t inserted, std::size_t survivor) {
    for (PhantomLine& p : phantoms)
        p.block = shifted_block(p.block, first, removed, inserted, survivor).value_or(first);
    return phantoms;
}

// Those that touch and say the same are one, so that a file edited all day keeps few.
void add_margin_text(std::vector<MarginText>& out, MarginText t) {
    if (t.count == 0) return;
    if (!out.empty() && out.back().first + out.back().count == t.first && out.back().text == t.text && out.back().tooltip == t.tooltip)
        out.back().count += t.count;
    else
        out.push_back(std::move(t));
}

// Apart and by block: where two overlap, the one that begins later goes on.
std::vector<MarginText> margin_texts_apart(std::vector<MarginText> texts) {
    std::ranges::stable_sort(texts, {}, &MarginText::first);
    for (std::size_t i = 0; i + 1 < texts.size(); ++i)
        texts[i].count = std::min(texts[i].count, texts[i + 1].first - texts[i].first);
    std::vector<MarginText> out;
    for (MarginText& t : texts) add_margin_text(out, std::move(t));
    return out;
}

std::vector<MarginText> shifted_margin_texts(std::vector<MarginText> texts, std::size_t first, std::size_t removed,
                                             std::size_t inserted, std::size_t survivor) {
    if (removed == inserted) return texts;
    std::vector<MarginText> out;
    const std::size_t past = first + removed;
    for (MarginText& t : texts) {
        const std::size_t end = t.first + t.count;
        if (end <= first) {
            add_margin_text(out, std::move(t));
        } else if (t.first >= past) {
            t.first = t.first - removed + inserted;
            add_margin_text(out, std::move(t));
        } else {
            const auto part = [&](std::size_t from, std::size_t count) { add_margin_text(out, {from, count, t.text, t.tooltip}); };
            if (t.first < first) part(t.first, first - t.first);
            for (std::size_t b = std::max(t.first, first); b < std::min(end, past); ++b)
                if (const auto to = shifted_block(b, first, removed, inserted, survivor)) part(*to, 1);
            if (end > past) part(first + inserted, end - past);
        }
    }
    return out;
}

// `member` becomes `shifted`; whether that moved it.
template <class T> bool shifted_in_place(T& member, T shifted) {
    const bool moved = shifted != member;
    member = std::move(shifted);
    return moved;
}

std::vector<Section> closed_as(std::vector<Section> sections, const std::vector<Section>& before) {
    for (Section& s : sections) {
        const auto same = std::ranges::lower_bound(before, s.head, {}, &Section::head);
        s.closed = s.closed || (same != before.end() && same->head == s.head && same->closed);
    }
    return sections;
}

// What a section is known by from one text to the next: its key, or else its first line.
std::string carried_as(const Section& s, const Document& doc) { return s.key.empty() ? doc[s.head].text : "\x1f" + s.key; }

// A whole new text, of a page shown again: a section is as the one of the same key, or whose first line read the same.
std::vector<Section> closed_as_text(std::vector<Section> sections, std::vector<std::pair<std::string, bool>> before,
                                    const Document& doc) {
    for (Section& s : sections) {
        const auto same = std::ranges::find(before, carried_as(s, doc), &std::pair<std::string, bool>::first);
        if (same == before.end()) continue;
        s.closed = same->second;
        before.erase(same);
    }
    return sections;
}

// An edit inside a fold, or over one of its ends, opens it.
std::vector<Fold> shifted_folds(std::vector<Fold> folds, std::size_t first, std::size_t removed, std::size_t inserted) {
    std::erase_if(folds, [&](const Fold& f) { return f.first < first + removed && first < f.first + f.count; });
    for (Fold& f : folds)
        if (f.first >= first + removed) f.first = f.first - removed + inserted;
    return folds;
}

std::vector<Range> shifted_words(std::vector<Range> words, std::size_t first, std::size_t removed, std::size_t inserted) {
    std::erase_if(words, [&](const Range& r) { return r.begin.block >= first && r.begin.block < first + removed; });
    for (Range& r : words)
        if (r.begin.block >= first) r.begin.block = r.end.block = r.begin.block - removed + inserted;
    return words;
}

// What an edit that does not say it changed between two texts that start at block `first`: all but what is the same at both ends.
// simplify: one stretch, so of several replacements in the same blocks, what lies between them counts as changed.
Replaced difference(std::string_view before, std::string_view now, std::size_t first) {
    const auto shorter = std::min(before.size(), now.size());
    const auto front = static_cast<std::size_t>(std::ranges::mismatch(before, now).in1 - before.begin());
    std::size_t back = 0;
    while (back < shorter - front && before[before.size() - 1 - back] == now[now.size() - 1 - back]) ++back;
    const Position begin = after_bytes({first, 0}, before.substr(0, front));
    return {begin, after_bytes(begin, before.substr(front, before.size() - back - front)), after_bytes(begin, now.substr(front, now.size() - back - front)), false};
}

std::string joined_text(const std::vector<Block>& blocks) {
    std::string out;
    for (const Block& b : blocks) out += b.text + '\n';
    return out;
}

std::vector<InlayHint> shifted_hints(std::vector<InlayHint> hints, const Replaced& edit) {
    std::erase_if(hints, [&](const InlayHint& h) { return edit.begin < h.at && h.at < edit.old_end; });
    for (InlayHint& h : hints) h.at = moved_by(edit, h.at, true);
    return hints;
}

// Those before the edit stay as they are; when it leaves as many lines, those of the lines below too.
void shift_spans(std::vector<SemanticSpan>& spans, const Replaced& edit) {
    const auto first = std::ranges::lower_bound(spans, edit.begin.block, {}, &SemanticSpan::block);
    const auto last = edit.old_end.block == edit.new_end.block
                          ? std::ranges::upper_bound(first, spans.end(), edit.old_end.block, {}, &SemanticSpan::block)
                          : spans.end();
    const auto kept = std::remove_if(first, last, [&](const SemanticSpan& s) {
        return edit.begin < Position{s.block, s.end} && Position{s.block, s.begin} < edit.old_end;
    });
    for (auto s = first; s != kept; ++s) {
        if (Position{s->block, s->end} <= edit.begin) continue;
        const Position begin = moved_by(edit, {s->block, s->begin}, true);
        *s = {begin.block, begin.byte, begin.byte + (s->end - s->begin), s->style};
    }
    spans.erase(kept, last);
}

// The survivor of a step once an edit (first, removed, inserted, survivor) lands inside it, or none
// when the carried mark's line is gone, which starts a step of its own. A step names a survivor on
// its several-block side only: after, when it replaced one block; before, when it left one.
// simplify: a step with several blocks on both sides (a multi-line replace) has no side to name,
// so its survivor is 0 and a mark on it stays by position; upgrade: carry one survivor per side.
std::optional<std::size_t> merged_survivor(std::size_t step_first, std::size_t step_before, std::size_t step_after,
                                           std::size_t step_survivor, std::size_t first, std::size_t removed,
                                           std::size_t inserted, std::size_t survivor) {
    const std::size_t merged_after = step_after - removed + inserted;
    if (step_before == 1) {
        const std::size_t carried = step_first + (step_after > 1 ? step_survivor : 0);
        const auto at = shifted_block(carried, first, removed, inserted, survivor);
        if (!at) return std::nullopt;
        return merged_after > 1 ? *at - step_first : 0;
    }
    return merged_after == 1 ? step_survivor : 0;
}

} // namespace

Position after_bytes(Position from, std::string_view text) {
    const auto breaks = static_cast<std::size_t>(std::ranges::count(text, '\n'));
    return breaks == 0 ? Position{from.block, from.byte + text.size()} : Position{from.block + breaks, text.size() - text.rfind('\n') - 1};
}

Position moved_by(const Replaced& e, Position p, bool after) {
    if (p < e.begin || (p == e.begin && !(after && e.begin == e.old_end))) return p;
    if (p < e.old_end) return e.begin;
    if (p.block == e.old_end.block) return {e.new_end.block, e.new_end.byte + p.byte - e.old_end.byte};
    return {p.block - e.old_end.block + e.new_end.block, p.byte};
}

Position moved_by(const Change& c, Position p) {
    if (c.inserted == 0 && p.block >= c.first && p.block < c.first + c.removed) return {c.first, 0};
    return p.block >= c.first + c.removed ? Position{p.block + c.inserted - c.removed, p.byte} : p;
}

// Blocks [first, first + after) are there where `before` was.
void Document::follow_text(std::size_t first, const std::vector<Block>& before, std::size_t after) {
    const auto said = std::exchange(replacing_, std::nullopt);
    if (inlay_hints_.empty() && semantic_spans_.empty() && replaced_.empty() && !suggestion_) return;
    const Replaced edit = said ? *said : difference(joined_text(before), joined_text(take(first, after)), first);
    inlay_hints_ = shifted_hints(std::move(inlay_hints_), edit);
    shift_spans(semantic_spans_, edit);
    follow_suggestion(edit);
    replaced_.emit(edit);
}

// Its next letters typed: the rest of it stays.
void Document::follow_suggestion(const Replaced& edit) {
    if (!suggestion_) return;
    const std::string typed = edit.begin == suggestion_->at && edit.begin == edit.old_end ? text(Range{edit.begin, edit.new_end}) : std::string{};
    if (typed.empty() || typed.size() >= suggestion_->text.size() || !suggestion_->text.starts_with(typed)) return suggestion_.reset();
    suggestion_ = {edit.new_end, suggestion_->text.substr(typed.size())};
}

// The views follow with the edit itself: nothing is told.
void Document::follow_edit_sections(std::size_t first, std::size_t removed, std::size_t inserted, bool same_indent) {
    if (!sections_.empty() || sections_by_indent_) {
        sections_ = shifted_sections(std::move(sections_), first, removed, inserted);
        if (sections_by_indent_ && !same_indent) sections_ = closed_as(text::sections_by_indent(*this), sections_);
    }
    folds_ = folds_with(shifted_folds(std::move(folds_), first, removed, inserted), sections_);
}

void Document::follow_edit_marks(std::size_t first, std::size_t removed, std::size_t inserted, std::size_t survivor) {
    uses_.clear();
    changed_words_ = shifted_words(std::move(changed_words_), first, removed, inserted);
    auto gutter = shifted_gutter_marks(gutter_marks_, first, removed, inserted, survivor);
    const auto paused = paused_line_ ? shifted_block(*paused_line_, first, removed, inserted, survivor) : std::nullopt;
    const bool gutter_moved = gutter != gutter_marks_;
    const bool phantoms_moved = shifted_in_place(phantom_lines_, shifted_phantom_lines(phantom_lines_, first, removed, inserted, survivor));
    const bool lit_moved = shifted_in_place(lit_lines_, shifted_blocks(lit_lines_, first, removed, inserted, survivor));
    const bool coverage_moved = shifted_in_place(line_coverage_, shifted_coverage(line_coverage_, first, removed, inserted));
    const bool margin_moved = shifted_in_place(margin_texts_, shifted_margin_texts(margin_texts_, first, removed, inserted, survivor));
    if (!gutter_moved && paused == paused_line_) {
        if (phantoms_moved || coverage_moved || lit_moved || margin_moved) marks_changed_.emit();
        return;
    }
    gutter_marks_ = std::move(gutter);
    paused_line_ = paused;
    marks_changed_.emit();
    if (gutter_moved) gutter_marks_edited_.emit(gutter_marks_);
}

Document::Document(std::string_view text) {
    std::vector<Block> blocks;
    for (auto line : split_lines(text)) blocks.push_back(Block{.text = std::string(line), .version = next_version_++});
    blocks_.insert(0, std::make_move_iterator(blocks.begin()), std::make_move_iterator(blocks.end()));
}

Document::Document(std::vector<Block> blocks) {
    if (blocks.empty()) blocks.emplace_back();
    for (auto& b : blocks) b.version = next_version_++;
    blocks_.insert(0, std::make_move_iterator(blocks.begin()), std::make_move_iterator(blocks.end()));
}

Position Document::position_at(std::size_t offset) const {
    auto at = blocks_.seek([](std::size_t s) { return s; }, offset);
    if (at.index >= size()) return end();
    return {at.index, offset - at.before};
}

std::string Document::text(Range r) const {
    std::string out;
    for (std::size_t i = r.begin.block; i <= r.end.block && i < size(); ++i) {
        const auto& t = blocks_[i].text;
        auto [a, b] = bytes_in(r, i, t.size());
        out.append(t, a, b - a);
        if (i != r.end.block) out += '\n';
    }
    return out;
}

Position Document::insert(Position at, std::string_view text) {
    const Block& b = blocks_[at.block];
    const auto lines = split_lines(text);
    if (lines.size() == 1) {
        Block one = b;
        one.text.insert(at.byte, text);
        spans_after_insert(one.spans, at.byte, text.size());
        carets(at, {at.block, at.byte + text.size()});
        replacing_ = Replaced{at, at, {at.block, at.byte + text.size()}};
        splice(at.block, 1, {std::move(one)});
        return {at.block, at.byte + text.size()};
    }
    std::vector<Block> out;
    Block head = like(b, b.text.substr(0, at.byte) + std::string(lines.front()));
    head.spans = spans_before(b.spans, at.byte);
    out.push_back(std::move(head));
    for (std::size_t k = 1; k + 1 < lines.size(); ++k) out.push_back(like(b, std::string(lines[k])));
    Block tail = like(b, std::string(lines.back()) + b.text.substr(at.byte));
    tail.spans = spans_from(b.spans, at.byte, lines.back().size());
    tail.space_after = b.space_after;
    out.push_back(std::move(tail));
    const Position end_at{at.block + lines.size() - 1, lines.back().size()};
    carets(at, end_at);
    replacing_ = Replaced{at, at, end_at};
    const bool old_text_follows = at.byte == 0 && !b.text.empty();
    splice(at.block, 1, std::move(out), old_text_follows ? lines.size() - 1 : 0);
    return end_at;
}

void Document::erase(Range r) {
    if (r.empty()) return;
    carets(r.end, r.begin);
    replacing_ = Replaced{r.begin, r.end, r.begin};
    const Block& first = blocks_[r.begin.block];
    if (r.begin.block == r.end.block) {
        Block one = first;
        one.text.erase(r.begin.byte, r.end.byte - r.begin.byte);
        spans_after_erase(one.spans, r.begin.byte, r.end.byte);
        splice(r.begin.block, 1, {std::move(one)});
        return;
    }
    const Block& last = blocks_[r.end.block];
    Block joined = like(first, first.text.substr(0, r.begin.byte) + last.text.substr(r.end.byte));
    joined.spans = spans_before(first.spans, r.begin.byte);
    joined.space_after = last.space_after;
    auto rest = spans_from(last.spans, r.end.byte, r.begin.byte);
    joined.spans.insert(joined.spans.end(), rest.begin(), rest.end());
    normalize(joined.spans);
    const std::size_t blocks = r.end.block - r.begin.block + 1;
    const bool first_text_gone = r.begin.byte == 0;
    splice(r.begin.block, blocks, {std::move(joined)}, first_text_gone ? blocks - 1 : 0);
}

// The new text takes the styles of the text it replaces, where that starts (a word retyped in
// bold stays bold), as editors do.
Position Document::replace(Range r, std::string_view text) {
    std::vector<Span> kept;
    if (!r.empty())
        for (const Span& s : blocks_[r.begin.block].spans)
            if (s.begin <= r.begin.byte && r.begin.byte < s.end) kept.push_back(s);
    erase(r);
    const Position end = insert(r.begin, text);
    for (const Span& s : kept)
        if (!text.empty()) style({r.begin, end}, s.style, s.target);
    return end;
}

// A peer's edit. The steps it records are thrown away with the rest of the history: a step holds
// block indexes that this edit invalidates, so replaying one would corrupt the text. The emission
// is replace's own, so a view and the editor follow it like any edit.
//
// With a history delegate the history lives in the shared document, keyed on what each peer wrote,
// so it survives this edit; the caret goes to the end of what changed.
Position Document::replace_from_peer(Range r, std::string_view text) {
    break_undo_group();
    const bool shared = static_cast<bool>(history_.undo);
    if (!shared) {
        undo_.clear();
        redo_.clear();
    }
    const Position end = replace(r, text);
    if (shared) {
        replayed_at_ = end;
    } else {
        undo_.clear();   // the step replace() just recorded: replaying it would corrupt the text
        redo_.clear();
    }
    return end;
}

// A peer's formatting for one block. The spans replace the block's, the kind, level and info too;
// the text stays as it is, no step is recorded, and the history (local or delegated) is kept: what
// another peer wrote says nothing about what this one edited. A span past the end, or empty, is
// dropped, since a peer may write anything; the styles a shared text does not carry stay, because
// they are this replica's own reading of the text.
void Document::format_from_peer(std::size_t block, std::vector<Span> spans, BlockKind kind, int level,
                                std::string info) {
    if (block >= size()) return;
    Block next = blocks_[block];
    const std::size_t length = next.text.size();
    for (Span& s : spans) {
        s.begin = std::min(s.begin, length);
        s.end = std::min(s.end, length);
    }
    for (const Span& s : next.spans)
        if (!is_inline(s.style)) spans.push_back(s);
    normalize(spans);
    next.spans = std::move(spans);
    next.kind = kind;
    next.level = level;
    next.info = std::move(info);
    if (same_format(next, blocks_[block])) return;
    break_undo_group();
    untracked_ = true;
    rewrite(block, {std::move(next)});
    untracked_ = false;
}

void Document::replace_each(const std::vector<Range>& ranges, std::string_view with) {
    if (ranges.empty()) return;
    assert(with.find('\n') == std::string_view::npos && "replace_each: a line break goes through replace");
    const std::size_t first = ranges.front().begin.block, last = ranges.back().begin.block;
    auto blocks = take(first, last - first + 1);
    for (auto r = ranges.rbegin(); r != ranges.rend(); ++r) {   // from the end: earlier offsets stay put
        Block& b = blocks[r->begin.block - first];
        std::vector<Span> kept;   // styles where the match starts: the replacement takes them
        for (const Span& s : b.spans)
            if (s.begin <= r->begin.byte && r->begin.byte < s.end) kept.push_back(s);
        b.text.replace(r->begin.byte, r->end.byte - r->begin.byte, with);
        spans_after_erase(b.spans, r->begin.byte, r->end.byte);
        spans_after_insert(b.spans, r->begin.byte, with.size());
        for (Span s : kept) {
            s.begin = r->begin.byte;
            s.end = r->begin.byte + with.size();
            if (s.end > s.begin) b.spans.push_back(std::move(s));
        }
        normalize(b.spans);
    }
    const Range& end = ranges.back();
    std::size_t shift = 0;   // the last range's end moved by the replacements before it in its block
    for (const Range& r : ranges)
        if (r.begin.block == end.begin.block && r.begin.byte < end.begin.byte) shift += with.size() - (r.end.byte - r.begin.byte);
    break_undo_group();
    carets(ranges.front().begin, {end.begin.block, end.begin.byte + shift + with.size()});
    rewrite(first, std::move(blocks));
    break_undo_group();
}

void Document::style(Range r, Style s, std::string target) {
    carets(r.end, r.end);
    auto blocks = take(r.begin.block, r.end.block - r.begin.block + 1);
    for (std::size_t k = 0; k < blocks.size(); ++k) {
        auto [a, b] = bytes_in(r, r.begin.block + k, blocks[k].text.size());
        if (a >= b) continue;
        blocks[k].spans.push_back({a, b, s, target});
        normalize(blocks[k].spans);
    }
    rewrite(r.begin.block, std::move(blocks));
}

void Document::unstyle(Range r, Style s) {
    carets(r.end, r.end);
    auto blocks = take(r.begin.block, r.end.block - r.begin.block + 1);
    for (std::size_t k = 0; k < blocks.size(); ++k) {
        auto [a, b] = bytes_in(r, r.begin.block + k, blocks[k].text.size());
        std::vector<Span> kept;
        for (auto& sp : blocks[k].spans) {
            if (sp.style != s || sp.end <= a || sp.begin >= b) { kept.push_back(sp); continue; }
            if (sp.begin < a) kept.push_back({sp.begin, a, sp.style, sp.target});
            if (sp.end > b) kept.push_back({b, sp.end, sp.style, sp.target});
        }
        blocks[k].spans = std::move(kept);
        normalize(blocks[k].spans);
    }
    rewrite(r.begin.block, std::move(blocks));
}

void Document::set_kind(std::size_t block, BlockKind kind, int level, std::string info) {
    carets({block, 0}, {block, 0});
    auto blocks = take(block, 1);
    blocks[0].kind = kind;
    blocks[0].level = level;
    blocks[0].info = std::move(info);
    blocks[0].inside = 0;
    blocks[0].loose = false;
    blocks[0].space_after = false;
    blocks[0].columns = nullptr;
    rewrite(block, std::move(blocks));
}

void Document::reset(Document other) {
    assign(std::move(other));
    undo_.clear();
    redo_.clear();
}

// Only the blocks between those the two texts start and end with are replaced: a reply streamed into a
// transcript lays out its last paragraph again, not the whole of it, and a selection or a view above stays.
void Document::assign(Document other) {
    break_undo_group();
    carets({0, 0}, {0, 0});
    const auto before = closed_by_text();
    dark_images_ = std::move(other.dark_images_);
    const std::size_t shorter = std::min(size(), other.size());
    std::size_t head = 0;
    while (head < shorter && same_block(blocks_[head], other.blocks_[head])) ++head;
    std::size_t tail = 0;
    while (tail < shorter - head && same_block(blocks_[size() - 1 - tail], other.blocks_[other.size() - 1 - tail])) ++tail;
    if (head < size() - tail || head < other.size() - tail)
        splice(head, size() - tail - head, other.take(head, other.size() - tail - head));
    sections_changed(closed_as_text(sections_by_indent_ ? sections_ : other.sections_, before, *this));
    break_undo_group();
}

void Document::splice_untracked(std::size_t first, std::size_t removed, std::vector<Block> blocks) {
    untracked_ = true;
    splice(first, removed, std::move(blocks));
    untracked_ = false;
}

std::vector<std::string> Document::images() const {
    std::vector<std::string> out;
    const auto add = [&](const std::string& address) {
        if (!address.empty() && std::ranges::find(out, address) == out.end()) out.push_back(address);
    };
    for (std::size_t i = 0; i < size(); ++i)
        for (const Span& s : blocks_[i].spans) {
            if (s.style != Style::image) continue;
            add(s.target);
            if (const auto twin = dark_images_.find(s.target); twin != dark_images_.end()) add(twin->second);
        }
    return out;
}

// The blocks that show it are replaced by themselves: they get a new version, so views lay them out again.
void Document::set_picture(std::string address, Picture picture) {
    const auto twin_is_it = [&](const Span& s) {
        const auto twin = dark_images_.find(s.target);
        return twin != dark_images_.end() && twin->second == address;
    };
    const auto shows_it = [&](const Span& s) { return s.style == Style::image && (s.target == address || twin_is_it(s)); };
    const auto any_shows_it = [&](const std::vector<Span>& spans) { return std::ranges::any_of(spans, shows_it); };
    const auto in_column = [&](const Column& c) { return std::ranges::any_of(c.images, any_shows_it); };
    pictures_.insert_or_assign(address, std::move(picture));
    for (std::size_t i = 0; i < size(); ++i)
        if (any_shows_it(blocks_[i].spans) || (blocks_[i].columns && std::ranges::any_of(*blocks_[i].columns, in_column)))   // its column widens
            splice_untracked(i, 1, take(i, 1));
}

void Document::append(std::vector<AnsiLine> lines, std::size_t max_lines) {
    if (lines.empty()) return;
    if (max_lines > 0 && lines.size() > max_lines) lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(max_lines));
    std::vector<Block> blocks;
    blocks.reserve(lines.size());
    for (auto& l : lines) blocks.push_back(Block{.text = std::move(l.text), .spans = std::move(l.spans)});
    const bool was_empty = size() == 1 && blocks_[0].text.empty();
    const std::size_t fresh = was_empty ? 0 : size();
    if (was_empty) drop_local_history();
    splice_untracked(fresh, was_empty ? 1 : 0, std::move(blocks));
    if (max_lines == 0 || size() <= max_lines) return;
    drop_local_history();
    splice_untracked(0, size() - max_lines, {});
}

void Document::clear() {
    drop_local_history();
    splice_untracked(0, size(), {Block{}});
}

std::vector<Block> Document::take(std::size_t first, std::size_t count) const {
    std::vector<Block> out;
    out.reserve(count);
    for (std::size_t i = first; i < first + count; ++i) out.push_back(blocks_[i]);
    return out;
}

// Blocks [first, first + n) replaced by n new ones: a style, a kind, replacements within blocks.
void Document::rewrite(std::size_t first, std::vector<Block> blocks) {
    const std::size_t n = blocks.size();   // first: argument order is unspecified, and the vector moves
    splice(first, n, std::move(blocks));
}

void Document::splice(std::size_t first, std::size_t removed, std::vector<Block> blocks, std::size_t survivor) {
    auto before = take(first, removed);
    const std::size_t inserted = blocks.size();
    const bool as_far_in = same_indent(before, blocks, static_cast<std::size_t>(indent_.width));
    for (auto& b : blocks) b.version = next_version_++;
    blocks_.erase(first, first + removed);
    blocks_.insert(first, std::make_move_iterator(blocks.begin()), std::make_move_iterator(blocks.end()));
    if (auto marks = shifted_marks(marks_, first, removed, inserted); marks != marks_) {
        marks_ = std::move(marks);
        marks_changed_.emit();
    }
    follow_edit_sections(first, removed, inserted, as_far_in);
    follow_edit_marks(first, removed, inserted, survivor);
    auto told = replacing_;
    follow_text(first, before, inserted);
    record(first, std::move(before), inserted, survivor);
    if (!untracked_) redo_.clear();
    told.swap(told_);   // an observer may edit in its turn
    changed_.emit(Change{first, removed, inserted});
    told.swap(told_);
}

// An edit inside the blocks the last step produced joins that step: typing is one undo, unless the
// step could no longer say where a gutter mark goes. With a history delegate the shared document
// keeps the steps, and the local stack stays empty.
void Document::record(std::size_t first, std::vector<Block> before, std::size_t after, std::size_t survivor) {
    if (untracked_) return;
    if (together_) together_->recorded = true;
    if (history_.undo) return;
    const std::size_t removed = before.size();
    if (grouping_ && !undo_.empty()) {
        Step& last = undo_.back();
        const bool inside = first >= last.first && first + removed <= last.first + last.after;
        if (const auto merged = inside ? merged_survivor(last.first, last.before.size(), last.after, last.survivor, first, removed, after, survivor) : std::nullopt) {
            last.after = last.after - removed + after;
            last.survivor = *merged;
            last.redo_caret = redo_caret_;
            return;
        }
    }
    const bool joined = together_ && grouping_ && !undo_.empty();
    undo_.push_back({first, std::move(before), after, undo_caret_, redo_caret_, survivor, joined});
    if (together_ && !joined) undo_.back().undo_carets = together_->carets;
    grouping_ = true;
}


// Undo and redo are one move: put a step's blocks back, and keep what they replaced as the step
// that goes the other way.
bool Document::replay(std::vector<Step>& from, std::vector<Step>& to, bool undoing) {
    if (from.empty()) return false;
    Step step = std::move(from.back());
    from.pop_back();
    auto now = take(step.first, step.after);
    const std::size_t restored = step.before.size();
    for (auto& b : step.before) b.version = next_version_++;
    blocks_.erase(step.first, step.first + step.after);
    blocks_.insert(step.first, std::make_move_iterator(step.before.begin()), std::make_move_iterator(step.before.end()));
    if (auto marks = shifted_marks(marks_, step.first, step.after, restored); marks != marks_) {
        marks_ = std::move(marks);
        marks_changed_.emit();
    }
    follow_edit_sections(step.first, step.after, restored, false);
    follow_edit_marks(step.first, step.after, restored, step.survivor);
    follow_text(step.first, now, restored);
    replayed_at_ = undoing ? step.undo_caret : step.redo_caret;
    to.push_back({step.first, std::move(now), restored, step.undo_caret, step.redo_caret, step.survivor, step.joined,
                  std::move(step.undo_carets), std::move(step.redo_carets)});
    grouping_ = false;
    changed_.emit(Change{step.first, step.after, restored});
    return true;
}

bool Document::replay_joined(std::vector<Step>& from, std::vector<Step>& to, bool undoing) {
    if (!replay(from, to, undoing)) return false;
    while (!from.empty() && !to.empty() && (undoing ? to : from).back().joined) replay(from, to, undoing);
    if (!to.empty()) replayed_carets_ = undoing ? to.back().undo_carets : to.back().redo_carets;
    return true;
}

bool Document::undo() {
    replayed_carets_.clear();
    return history_.undo ? history_.undo() : replay_joined(undo_, redo_, true);
}

bool Document::redo() {
    replayed_carets_.clear();
    return history_.redo ? history_.redo() : replay_joined(redo_, undo_, false);
}

bool Document::can_undo() const { return history_.can_undo ? history_.can_undo() : !undo_.empty(); }
bool Document::can_redo() const { return history_.can_redo ? history_.can_redo() : !redo_.empty(); }

void Document::together(std::vector<Range> carets, const std::function<std::vector<Range>()>& edits) {
    if (together_) {   // within another: part of its step
        edits();
        return;
    }
    together_ = Together{std::move(carets)};
    struct End {
        std::optional<Together>& on;
        ~End() { on.reset(); }
    };
    bool breaks = false;
    {
        const End end{together_};
        auto after = edits();
        breaks = together_->breaks;
        if (together_->recorded && !history_.undo && !undo_.empty()) undo_.back().redo_carets = std::move(after);
    }
    if (breaks) break_undo_group();
}

void Document::break_undo_group() {
    if (together_ && together_->recorded) {
        together_->breaks = true;
        return;
    }
    grouping_ = false;
    if (history_.break_group) history_.break_group();
}

void Document::set_history(History history) {
    undo_.clear();
    redo_.clear();
    grouping_ = false;
    history_ = std::move(history);
}

void Document::set_indent(Indent indent) {
    indent.width = std::clamp(indent.width, 1, 16);
    if (indent == indent_) return;
    indent_ = indent;
    language_changed_.emit();
}

void Document::set_wrap(bool on) {
    if (std::exchange(wrap_, on) != on) marks_changed_.emit();
}

void Document::set_indent_guides(bool on) {
    if (std::exchange(indent_guides_, on) != on) marks_changed_.emit();
}

void Document::set_spaces_shown(bool on) {
    if (std::exchange(spaces_shown_, on) != on) marks_changed_.emit();
}

void Document::edit_lines(LineEdit what) {
    if (auto* host = find_host()) host->edit_lines(what);
}

void Document::set_language(std::string name) {
    if (name == language_) return;
    language_ = std::move(name);
    language_changed_.emit();
}

Document::WaitingCaret Document::waiting_for(std::vector<Range> all) {
    const Range main = all.back();
    all.pop_back();
    return {.anchor = main.begin, .caret = main.end, .others = std::move(all)};
}

std::vector<Range> Document::all_of(const WaitingCaret& waiting) {
    std::vector<Range> all = waiting.others;
    all.push_back({waiting.anchor, waiting.caret});
    return all;
}

void Document::add_caret_host(CaretHost* host) {
    if (!host || std::ranges::find(caret_hosts_, host) != caret_hosts_.end()) return;
    caret_hosts_.push_back(host);
    if (auto waiting = std::exchange(waiting_caret_, std::nullopt)) {
        if (waiting->jump) return host->jump_to({waiting->caret, waiting->anchor});
        if (!waiting->others.empty()) return host->set_selections(all_of(*waiting));
        host->set_caret(waiting->anchor, false);
        if (waiting->caret != waiting->anchor) host->set_caret(waiting->caret, true);
    }
}

void Document::remove_caret_host(CaretHost* host) {
    if (active_host_ == host) active_host_ = nullptr;
    // Asked in its last frame, it had no time to have the keyboard: the view that comes in its place gets it.
    if (asked_host_ == host) {
        asked_host_ = nullptr;
        focus_wanted_ = focus_ask_;
    }
    if (std::erase(caret_hosts_, host) && caret_hosts_.empty()) {
        waiting_caret_ = waiting_for(host->selections());
    }
}

std::optional<Position> Document::caret() const {
    if (caret_hosts_.empty()) return waiting_caret_ ? std::optional{waiting_caret_->caret} : std::nullopt;
    return caret_hosts_.front()->caret();
}

std::optional<Range> Document::selection() const {
    if (caret_hosts_.empty() && !waiting_caret_) return std::nullopt;
    const auto [anchor, at] = caret_hosts_.empty()
                                  ? std::pair{waiting_caret_->anchor, waiting_caret_->caret}
                                  : std::pair{caret_hosts_.front()->anchor(), caret_hosts_.front()->caret()};
    return Range{std::min(anchor, at), std::max(anchor, at)};
}

std::vector<Range> Document::selections() const {
    if (const auto* host = find_host()) return host->selections();
    return waiting_caret_ ? all_of(*waiting_caret_) : std::vector<Range>{};
}

void Document::insert_snippet(std::string_view source) {
    auto* host = find_host();
    if (!host) return;
    host->insert_snippet(source);
    marks_changed_.emit();   // the first stop is selected after the last edit: drawn again
}

void Document::add_carets(AddCaret where) {
    auto* host = find_host();
    if (!host) return;
    host->add_carets(where);
    marks_changed_.emit();   // the main caret may stay where it is: drawn again all the same
}

void Document::set_selections(const std::vector<Range>& all) {
    if (auto* host = find_host()) {
        host->set_selections(all);
        marks_changed_.emit();
    } else if (!all.empty()) {
        waiting_caret_ = waiting_for(all);
    }
}

void Document::set_caret_shape(CaretShape shape) {
    if (std::exchange(caret_shape_, shape) != shape) marks_changed_.emit();
}

std::pair<std::size_t, std::size_t> Document::visible_lines() const {
    const auto* host = find_host();
    return host ? host->visible_lines() : std::pair<std::size_t, std::size_t>{};
}

void Document::scroll_to(std::size_t block, LinePlace place) {
    auto* host = find_host();
    if (!host) return;
    host->scroll_to(std::min(block, size() - 1), place);
    marks_changed_.emit();
}

void Document::go_to_bracket(bool select) {
    if (auto* host = find_host()) host->go_to_bracket(select);
}

void Document::complete(bool asked) {
    auto* host = find_host();
    if (!host) return;
    host->complete(asked);
    marks_changed_.emit();
}

void Document::set_caret(Position at, bool extend) {
    if (caret_hosts_.empty()) {
        const Position anchor = extend && waiting_caret_ ? waiting_caret_->anchor : at;
        waiting_caret_ = WaitingCaret{anchor, at};
        return;
    }
    auto hosts = caret_hosts_;   // a host may leave, or join, while it moves
    for (CaretHost* host : hosts) host->set_caret(at, extend);
}

void Document::jump_to(Range target) {
    if (caret_hosts_.empty()) {
        waiting_caret_ = WaitingCaret{target.end, target.begin, true};
        return;
    }
    auto hosts = caret_hosts_;   // a host may leave, or join, while it moves
    for (CaretHost* host : hosts) host->jump_to(target);
    marks_changed_.emit();   // the caret may have been there already: the light is drawn all the same
}

void Document::focus() {
    if (const auto* host = find_host()) return ask_focus(host);
    focus_wanted_ = focus_ask_ = ui::next_focus_ask();
}

void Document::ask_focus(const CaretHost* host) {
    asked_host_ = host;
    focus_ask_ = ui::next_focus_ask();
    focus_requested_.emit(host);
}

CaretHost* Document::find_host() const {
    if (active_host_) return active_host_;
    return caret_hosts_.empty() ? nullptr : caret_hosts_.front();
}

void Document::open_find(std::optional<std::string> query, bool replace) {
    auto* host = find_host();
    if (!host) return;
    host->open_find(std::move(query), replace);
    ask_focus(host);
}

void Document::step_find(int direction) {
    auto* host = find_host();
    if (!host) return;
    host->step_find(direction);
    ask_focus(host);
}

void Document::close_find() {
    find_memory_.open = false;
    auto hosts = caret_hosts_;   // a host may leave as its bar closes
    for (CaretHost* host : hosts) host->close_find();
}

void Document::set_completer(Completer source) { completer_ = std::move(source); }

void Document::refresh_completion() {
    if (completer_) completion_refresh_.emit();
}

void Document::set_completion_about(CompletionAbout source, HoverFormat format) {
    completion_about_ = std::move(source);
    completion_about_format_ = std::move(format);
}

void Document::set_hover(HoverSource source) { hover_ = std::move(source); }

void Document::refresh_hover() {
    if (hover_ || gutter_hover_) hover_refresh_.emit();
}

void Document::set_marks(std::vector<Mark> marks) {
    if (marks == marks_) return;
    marks_ = std::move(marks);
    marks_changed_.emit();
}

void Document::set_gutter_marks(std::vector<GutterMark> marks) {
    if (marks == gutter_marks_) return;
    gutter_marks_ = std::move(marks);
    marks_changed_.emit();
}

void Document::set_margin_texts(std::vector<MarginText> texts, int limit) {
    auto apart = margin_texts_apart(std::move(texts));
    int columns = 0;
    for (const MarginText& t : apart) columns = std::max(columns, characters(t.text));
    columns = std::min(columns, std::max(1, limit));
    if (apart == margin_texts_ && columns == margin_columns_) return;
    margin_texts_ = std::move(apart);
    margin_columns_ = columns;
    marks_changed_.emit();
}

const MarginText* Document::margin_text_at(std::size_t block) const {
    const auto after = std::ranges::upper_bound(margin_texts_, block, {}, &MarginText::first);
    if (after == margin_texts_.begin()) return nullptr;
    const MarginText& t = *std::prev(after);
    return block < t.first + t.count ? &t : nullptr;
}

void Document::set_line_notes(std::vector<LineNote> notes) {
    if (notes == line_notes_) return;
    line_notes_ = std::move(notes);
    marks_changed_.emit();
}

void Document::set_inlay_hints(std::vector<InlayHint> hints) {
    std::ranges::stable_sort(hints, {}, &InlayHint::at);
    std::erase_if(hints, [](const InlayHint& h) { return h.text.empty(); });
    for (InlayHint& h : hints) std::ranges::replace_if(h.text, [](char c) { return static_cast<unsigned char>(c) < ' '; }, ' ');
    if (hints == inlay_hints_) return;
    inlay_hints_ = std::move(hints);
    ++overlay_version_;
    marks_changed_.emit();
}

void Document::suggest(Position at, std::string text) {
    text = core::utf8::sanitize(text);
    const auto next = text.empty() || at.block >= size() || at.byte > (*this)[at.block].text.size() ? std::nullopt
                                                                                                   : std::optional{Suggestion{at, std::move(text)}};
    if (next == suggestion_) return;
    suggestion_ = next;
    marks_changed_.emit();
}

std::span<const InlayHint> Document::inlay_hints_on(std::size_t block) const {
    const auto on = std::ranges::equal_range(inlay_hints_, block, {}, [](const InlayHint& h) { return h.at.block; });
    return {on.begin(), on.end()};
}

void Document::set_semantic_spans(std::vector<SemanticSpan> spans) {
    std::erase_if(spans, [](const SemanticSpan& s) { return s.begin >= s.end || s.style == Style::hint || s.style == Style::image; });
    std::ranges::stable_sort(spans, {}, [](const SemanticSpan& s) { return Position{s.block, s.begin}; });
    if (spans == semantic_spans_) return;
    semantic_spans_ = std::move(spans);
    ++overlay_version_;
    marks_changed_.emit();
}

std::span<const SemanticSpan> Document::semantic_spans_on(std::size_t block) const {
    const auto on = std::ranges::equal_range(semantic_spans_, block, {}, &SemanticSpan::block);
    return {on.begin(), on.end()};
}

std::uint64_t Document::overlay_version(std::size_t block) const {
    return inlay_hints_on(block).empty() && semantic_spans_on(block).empty() ? 0 : overlay_version_;
}

void Document::set_phantom_lines(std::vector<PhantomLine> phantoms) {
    if (phantoms == phantom_lines_) return;
    phantom_lines_ = std::move(phantoms);
    marks_changed_.emit();
}

void Document::set_folds(std::vector<Fold> folds) {
    std::erase_if(folds, [&](const Fold& f) { return f.count == 0 || f.first >= size(); });
    for (Fold& f : folds) {
        f.count = std::min(f.count, size() - f.first);
        f.of_section = false;
    }
    auto apart = folds_with(std::move(folds), sections_);
    if (apart == folds_) return;
    folds_ = std::move(apart);
    folds_changed_.emit();
    marks_changed_.emit();
}

const Fold* Document::fold_at(std::size_t block) const {
    const auto after = std::ranges::upper_bound(folds_, block, {}, &Fold::first);
    if (after == folds_.begin()) return nullptr;
    const Fold& f = *std::prev(after);
    return block < f.first + f.count ? &f : nullptr;
}

void Document::open_fold(std::size_t block) {
    const Fold* f = fold_at(block);
    if (!f) return;
    if (!f->of_section) folds_.erase(folds_.begin() + (f - folds_.data()));
    auto sections = sections_;
    for (Section& s : sections)
        if (block > s.head && block <= s.head + s.count) s.closed = false;
    sections_ = std::move(sections);
    folds_ = folds_with(std::move(folds_), sections_);
    folds_changed_.emit();
    marks_changed_.emit();
}

void Document::sections_changed(std::vector<Section> sections) {
    if (sections == sections_) return;
    sections_ = std::move(sections);
    auto folds = folds_with(folds_, sections_);
    if (folds != folds_) {
        folds_ = std::move(folds);
        folds_changed_.emit();
    }
    marks_changed_.emit();
}

void Document::set_sections(std::vector<Section> sections) {
    std::erase_if(sections, [&](const Section& s) { return s.count == 0 || s.head + 1 >= size(); });
    std::ranges::sort(sections, {}, &Section::head);
    const auto twice = std::ranges::unique(sections, {}, &Section::head);
    sections.erase(twice.begin(), twice.end());
    for (Section& s : sections) s.count = std::min(s.count, size() - s.head - 1);
    sections_changed(closed_as(std::move(sections), sections_));
}

void Document::set_sections_by_indent(bool on) {
    sections_by_indent_ = on;
    if (on) sections_changed(closed_as(text::sections_by_indent(*this), sections_));
    else sections_changed({});
}

void Document::set_kept_heads(std::size_t most) {
    if (std::exchange(kept_heads_, most) != most) marks_changed_.emit();
}

std::vector<std::size_t> Document::heads_over(std::size_t block) const {
    std::vector<std::size_t> heads;
    for (const Section& s : sections_) {
        if (s.head >= block + furthest_name) break;   // even its name would be under `block`
        if (s.closed || block > s.head + s.count) continue;
        const auto name = sections_by_indent_ ? named_by(*this, s.head) : std::optional{s.head};
        if (name && *name < block && (heads.empty() || *name > heads.back())) heads.push_back(*name);
    }
    return heads;
}

const Section* Document::section_at(std::size_t head) const {
    const auto at = std::ranges::lower_bound(sections_, head, {}, &Section::head);
    return at != sections_.end() && at->head == head ? &*at : nullptr;
}

std::vector<std::pair<std::string, bool>> Document::closed_by_text() const {
    std::vector<std::pair<std::string, bool>> out;
    for (const Section& s : sections_) out.emplace_back(carried_as(s, *this), s.closed);
    return out;
}

void Document::toggle_section(std::size_t head) {
    auto sections = sections_;
    for (Section& s : sections)
        if (s.head == head) s.closed = !s.closed;
    sections_changed(std::move(sections));
}

bool Document::close_section(std::size_t block) {
    const auto open_around = [&](const Section& s) { return !s.closed && block >= s.head && block <= s.head + s.count; };
    const auto innermost = std::ranges::find_last_if(sections_, open_around);   // by head: the last begins last
    if (innermost.empty()) return false;
    toggle_section(innermost.begin()->head);
    return true;
}

bool Document::open_section(std::size_t block) {
    if (const Section* s = section_at(block); s && s->closed) {
        toggle_section(block);
        return true;
    }
    const bool hidden = fold_at(block) != nullptr;
    open_fold(block);
    return hidden;
}

void Document::close_sections() {
    auto sections = sections_;
    for (Section& s : sections) s.closed = true;
    sections_changed(std::move(sections));
}

void Document::open_sections() {
    auto sections = sections_;
    for (Section& s : sections) s.closed = false;
    sections_changed(std::move(sections));
}

std::optional<std::size_t> Document::shown_after(std::size_t block) const {
    const Fold* f = fold_at(block + 1);
    const std::size_t next = f ? f->first + f->count : block + 1;
    return next < size() ? std::optional{next} : std::nullopt;
}

std::optional<std::size_t> Document::shown_before(std::size_t block) const {
    if (block == 0) return std::nullopt;
    const Fold* f = fold_at(block - 1);
    if (!f) return block - 1;
    return f->first > 0 ? std::optional{f->first - 1} : std::nullopt;
}

void Document::set_changed_words(std::vector<Range> words) {
    std::ranges::sort(words, {}, &Range::begin);
    if (words == changed_words_) return;
    changed_words_ = std::move(words);
    marks_changed_.emit();
}

void Document::set_lit_lines(std::vector<std::size_t> blocks) {
    std::erase_if(blocks, [this](std::size_t b) { return b >= size(); });
    std::ranges::sort(blocks);
    blocks.erase(std::ranges::unique(blocks).begin(), blocks.end());
    if (blocks == lit_lines_) return;
    lit_lines_ = std::move(blocks);
    marks_changed_.emit();
}

void Document::set_uses(std::vector<Range> uses) {
    if (uses == uses_) return;
    uses_ = std::move(uses);
    marks_changed_.emit();
}

void Document::set_call_hint(std::optional<CallHint> hint) {
    if (hint == call_hint_) return;
    call_hint_ = std::move(hint);
    marks_changed_.emit();
}

void Document::set_paused_line(std::optional<std::size_t> block) {
    if (block && *block >= size()) block.reset();
    const bool changed = block != paused_line_;
    paused_line_ = block;
    if (changed) marks_changed_.emit();
    if (block) paused_reveal_.emit(*block);
}

void Document::set_line_coverage(std::vector<LineCoverage> lines) {
    std::ranges::sort(lines, {}, &LineCoverage::block);
    if (lines == line_coverage_) return;
    line_coverage_ = std::move(lines);
    marks_changed_.emit();
}

void Document::set_line_changes(std::vector<LineChange> changes, bool tint) {
    if (changes == line_changes_ && tint == line_changes_tinted_) return;
    line_changes_ = std::move(changes);
    line_changes_tinted_ = tint;
    marks_changed_.emit();
}

namespace {
// Lets each cell of `row` be the widest of its column; `most`: how many characters each column's widest has.
void widen(std::vector<Column>& columns, std::vector<std::size_t>& most, const Block& b) {
    const std::string_view row = b.text;
    std::vector<Span> images;
    std::ranges::copy_if(b.spans, std::back_inserter(images), [](const Span& s) { return s.style == Style::image; });
    std::ranges::sort(images, {}, &Span::begin);
    auto next = images.begin();
    std::size_t c = 0;
    for (const auto& [from, to] : cells_of(row)) {
        const auto cell = row.substr(from, to - from);
        if (c == columns.size()) {
            columns.emplace_back();
            most.push_back(0);
        }
        if (const std::size_t n = characters(cell); n > most[c]) {
            columns[c].widest = cell;
            most[c] = n;
        }
        const auto end = std::find_if(next, images.end(), [&](const Span& s) { return s.begin >= to; });
        if (next != end) columns[c].images.emplace_back(next, end);
        next = end;
        ++c;
    }
}
}

namespace {
bool in_group(const Block& b) { return b.kind != BlockKind::paragraph && b.kind != BlockKind::heading && b.kind != BlockKind::rule; }

// Two code lines of one fence: the same language, on lines one after the other when they say where they came from.
bool same_fence(const Block& a, const Block& b) {
    return a.info == b.info && (a.source_line < 0 || b.source_line < 0 || a.source_line + 1 == b.source_line);
}

// Whether `b` goes on with what `a` is part of: the same table or code block, or anything inside the same item.
bool goes_on(const Block& a, const Block& b) {
    if (a.kind == BlockKind::code && b.kind == BlockKind::code && !same_fence(a, b)) return false;
    const auto item = [](const Block& x) { return x.kind == BlockKind::bullet || x.kind == BlockKind::ordered; };
    if (item(b) || b.inside > 0) return item(a) || a.inside > 0;
    return a.inside == 0 && a.kind == b.kind;
}
}

void space_groups(std::vector<Block>& blocks) {
    for (std::size_t i = 0; i + 1 < blocks.size(); ++i) {
        Bubble& bubble = blocks[i].bubble;
        bubble.closer = bubble.ends && blocks[i + 1].bubble.side == bubble.side;
        blocks[i].space_after = (in_group(blocks[i]) && !goes_on(blocks[i], blocks[i + 1]))
                             || (blocks[i].tone != ui::Tone::normal && blocks[i + 1].tone != blocks[i].tone)
                             || bubble.ends || (bubble.side != BubbleSide::none && blocks[i + 1].bubble.side != bubble.side);
    }
}

void size_tables(std::vector<Block>& blocks) {
    for (std::size_t first = 0; first < blocks.size();) {
        if (blocks[first].kind != BlockKind::table_row) { ++first; continue; }
        std::vector<Column> columns;
        std::vector<std::size_t> most;
        std::size_t last = first;
        for (; last < blocks.size() && blocks[last].kind == BlockKind::table_row && (last == first || blocks[last].level != 1); ++last)
            widen(columns, most, blocks[last]);
        const auto shared = std::make_shared<const std::vector<Column>>(std::move(columns));
        for (; first < last; ++first) blocks[first].columns = shared;
    }
}

std::vector<std::pair<std::size_t, std::size_t>> cells_of(std::string_view row) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    for (std::size_t start = 0;;) {
        const std::size_t tab = row.find('\t', start);
        out.push_back({start, tab == std::string_view::npos ? row.size() : tab});
        if (tab == std::string_view::npos) return out;
        start = tab + 1;
    }
}

} // namespace prism::text
