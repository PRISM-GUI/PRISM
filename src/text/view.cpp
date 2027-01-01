#include <prism/text/view.hpp>
#include <prism/render/moving_picture.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::text {

namespace {
using core::DX;
using core::DY;
using core::Height;
using core::Point;
using core::Rect;
using core::Size;
using core::Width;
using core::X;
using core::Y;

// simplify: the cache is dropped whole when it holds this many layouts (a long scroll), not
// trimmed least-recently-used first. Upgrade when scrolling back shows the cost.
constexpr std::size_t cache_cap = 4096;

// Pale enough that the text on it keeps its contrast.
constexpr std::uint8_t change_tint_alpha = 40;
constexpr std::uint8_t word_tint_alpha = 90;   // over it, the words that changed
// Where, down a line's height, an underline sits and a strike-through runs.
constexpr float underline_at = 0.85f;
constexpr float strike_at = 0.5f;

// The highlights lying on block i, found by bisection: they are sorted by where they begin and each
// lies within one block (brackets, search hits), so a frame costs O(log n + hits on the line)
// rather than a pass over every hit in the document.
std::span<const Range> highlights_on(const std::vector<Range>& sorted, std::size_t i) {
    const auto block = [](const Range& r) { return r.begin.block; };
    const auto first = std::ranges::lower_bound(sorted, i, {}, block);
    const auto last = std::ranges::upper_bound(first, sorted.end(), i, {}, block);
    return {first, last};
}

// Colours a line, unless it is longer than any that is read: a minified file's only one would be coloured anew at each
// key. The lines after it start as if it was not there. VS Code stops at as many characters.
constexpr std::size_t longest_coloured = 20'000;

Highlighter::State coloured(const Highlighter& language, std::string_view line, Highlighter::State before, std::vector<Span>& out) {
    return line.size() > longest_coloured ? before : language.highlight(line, before, out);
}

constexpr std::uint8_t use_alpha = 60;   // of the wash behind the other uses of a name
constexpr float minimap_width = 84.f;   // the column, its left margin included
constexpr float minimap_margin = 4.f;
constexpr float minimap_line = 2.f;     // px per block
constexpr float minimap_char = 1.f;     // px per character (a tab: four)

// What a span is drawn as in the minimap: its syntax or link color; nullopt for plain text.
std::optional<render::Color> minimap_color(Style s, const ui::Theme& t) {
    switch (s) {
    case Style::keyword: return t.syntax_keyword;
    case Style::type: return t.syntax_type;
    case Style::string: return t.syntax_string;
    case Style::number: return t.syntax_number;
    case Style::comment: return t.syntax_comment;
    case Style::preprocessor: return t.syntax_preprocessor;
    case Style::function: return t.syntax_function;
    case Style::property: return t.syntax_property;
    case Style::variable: return t.syntax_variable;
    case Style::operator_: return t.syntax_operator;
    case Style::link: return t.link;
    default:
        if (const auto i = terminal_index(s)) return t.terminal[static_cast<std::size_t>(*i)];
        return std::nullopt;
    }
}

// A peer's selection: its own colour as a wash over the text.
render::Color peer_tint(render::Color c) { return render::Color::rgba(c.r, c.g, c.b, 60); }

// A peer's name, read on its colour's flag: dark on a light one, light on a dark one.
render::Color text_on(render::Color c) {
    const float luma = 0.299f * static_cast<float>(c.r) + 0.587f * static_cast<float>(c.g) +
                       0.114f * static_cast<float>(c.b);
    return luma > 140.f ? render::Color::rgba(24, 24, 24) : render::Color::rgba(255, 255, 255);
}

// A diagnostic's colour, from the theme's own.
render::Color mark_color(const ui::Theme& theme, MarkKind kind) {
    switch (kind) {
    case MarkKind::error: return theme.error;
    case MarkKind::warning: return theme.warning;
    case MarkKind::info: return theme.info;
    }
    return theme.error;
}

std::size_t phantom_row_count(const PhantomLine& p) {
    return p.kind == PhantomKind::header ? 1 : p.rows.size();
}

// simplify: the phantoms are scanned at each call; an app shows a few dozen at most. Upgrade to
// a prefix table over the sorted blocks when a review shows thousands.
// The row of a fold counts as one, after the phantoms of its first block; those further in are hidden.
bool inside_fold(const Document& doc, std::size_t block) {
    const Fold* f = doc.fold_at(block);
    return f && f->first != block;
}

const Fold* fold_row(const Document& doc, std::size_t block) {
    const Fold* f = doc.fold_at(block);
    return f && f->first == block && !f->of_section ? f : nullptr;
}

std::size_t rows_before(const Document& doc, std::size_t block) {
    const auto folds = std::ranges::count_if(doc.folds(), [&](const Fold& f) { return f.first < block && !f.of_section; });
    return std::ranges::fold_left(doc.phantom_lines(), static_cast<std::size_t>(folds), [&](std::size_t n, const PhantomLine& p) {
        return n + (p.block < block && !inside_fold(doc, p.block) ? phantom_row_count(p) : 0);
    });
}

std::size_t rows_on(const Document& doc, std::size_t block) {
    if (inside_fold(doc, block)) return 0;
    return std::ranges::fold_left(doc.phantom_lines(), std::size_t{fold_row(doc, block) ? 1u : 0u},
                                  [&](std::size_t n, const PhantomLine& p) {
        return n + (p.block == block ? phantom_row_count(p) : 0);
    });
}

// One row of a phantom: which phantom, and which of its rows.
struct PhantomRow {
    const PhantomLine* line;
    std::size_t row;
};

std::vector<PhantomRow> phantom_rows_at(const Document& doc, std::size_t block) {
    std::vector<PhantomRow> rows;
    if (inside_fold(doc, block)) return rows;
    for (const PhantomLine& p : doc.phantom_lines())
        if (p.block == block)
            for (std::size_t r = 0; r < phantom_row_count(p); ++r) rows.push_back({&p, r});
    return rows;
}

constexpr std::string_view header_separator = "  \u00b7  ";
} // namespace

float View::phantom_line_h() const { return ui::line_height(style_.measurer, style_.size, style_.family); }

float View::block_top(std::size_t i) const {
    return heights_.prefix(i).height + phantom_line_h() * static_cast<float>(rows_before(doc_, i));
}

float View::text_top(std::size_t i) const {
    return block_top(i) + phantom_line_h() * static_cast<float>(rows_on(doc_, i));
}

float View::total_height() const { return text_top(doc_.size()); }

std::size_t View::block_at(float y) const {
    const auto blocks = std::views::iota(std::size_t{0}, doc_.size() + 1);
    const auto after = std::ranges::partition_point(blocks, [&](std::size_t i) { return block_top(i) <= y; });
    const auto past = static_cast<std::size_t>(after - blocks.begin());
    return past == 0 ? 0 : past - 1;
}

View::View(Document& doc, ViewOptions options) : doc_(doc), options_(options) {
    style_ = {.size = options_.size, .width = 0.f, .family = options_.family, .wrap = options_.wrap, .pictures = &doc_.pictures(), .dark_images = &doc_.dark_images(), .tab = doc_.indent().width};
    reset_heights();
    highlighter_ = resolve_highlighter();
    if (highlighter_) ends_.assign(doc_.size(), unknown);
    follow_ = doc_.on_change().connect([this](const Change& c) { follow(c); });
    paused_ = doc_.on_paused_reveal().connect([this](std::size_t block) { reveal_centred({block, 0}); });
    language_ = doc_.on_language_change().connect([this] { follow_language(); });
    folds_ = doc_.on_folds_change().connect([this] { follow_folds(); });
    definitions_ = highlighters_changed().connect([this] { follow_language(); });
}

const Highlighter* View::resolve_highlighter() const {
    return doc_.language().empty() ? options_.highlighter : text::highlighter(doc_.language());
}

// A new language invalidates every cached layout (its colors are part of them) and every state.
void View::follow_language() {
    style_.tab = doc_.indent().width;
    highlighter_ = resolve_highlighter();
    code_.reset();
    ends_.assign(doc_.size(), unknown);
    valid_ = 0;
    edit_end_ = 0;
    cache_.clear();
    widest_ = 0.f;
}

namespace {
float tallest_picture(const Block& b, const LayoutStyle& st) {
    float tallest = 0.f;
    for (const Span& s : b.spans) {
        const Picture* p = picture_of(s, st);
        if (!p) continue;
        const float w = static_cast<float>(p->image->width()) / p->scale;
        const float h = static_cast<float>(p->image->height()) / p->scale;
        const float shown = s.size.width > 0.f ? s.size.width : w;
        tallest = std::max(tallest, h / w * (st.width > 0.f ? std::min(shown, st.width) : shown));
    }
    return tallest;
}
} // namespace

// A block's height before it is laid out: its lines at an average glyph width. Cheap on purpose:
// every block of a large document gets one when the width changes.
float View::estimate(const Block& b) const {
    const float line = ui::line_height(style_.measurer, style_.size, style_.family);
    float lines = 1.f;
    if (style_.wrap && style_.width > 0.f)
        lines = std::max(1.f, std::ceil(0.55f * style_.size * static_cast<float>(b.text.size()) / style_.width));
    const float gap = style_.family == render::FontRole::Ui && (b.kind == BlockKind::paragraph || b.loose || b.space_after) ? paragraph_gap * style_.size : 0.f;
    const float scale = b.kind == BlockKind::heading ? 1.6f : 1.f;
    return std::max(lines * line * scale, tallest_picture(b, style_)) + gap;
}

float View::shown_height(std::size_t i) const { return doc_.fold_at(i) ? 0.f : estimate(doc_[i]); }

// Heights of 0 where a fold hides, and none elsewhere.
// simplify: a pass over the whole document, and with folds at every edit; upgrade: the ranges that
// changed only, when a file of 100 000 lines is folded and typed in.
void View::follow_folds() {
    folded_ = !doc_.folds().empty();
    for (std::size_t i = 0; i < doc_.size(); ++i) {
        const bool hidden = doc_.fold_at(i) != nullptr;
        if (hidden != (heights_[i] == 0.f)) heights_.modify(i, [&](float& h) { h = shown_height(i); });
    }
}

void View::reset_heights() {
    folded_ = !doc_.folds().empty();
    std::vector<float> all;
    all.reserve(doc_.size());
    for (std::size_t i = 0; i < doc_.size(); ++i) all.push_back(shown_height(i));
    heights_.clear();
    heights_.insert(0, all.begin(), all.end());
}

// Where a log's scroll goes after a change: down with the end when it was at the end; for blocks
// removed above its top, up by what they took (and down by what replaced them) so the same text
// stays in sight. When the text in sight was among them, where it is still, in what replaced them
// (a paragraph streamed again, a little longer), else where they began.
float View::tail_scroll(const Removed& r, float inserted_h, bool at_end) const {
    if (at_end) return total_height();
    if (r.count == 0 || r.top >= scroll.raw()) return scroll.raw();
    if (r.bottom > scroll.raw()) return std::min(scroll.raw(), r.top + inserted_h);
    return std::max(0.f, scroll.raw() - (r.bottom - r.top) + inserted_h);
}

void View::follow(const Change& c) {
    glow_.reset();   // its line may be another now
    code_.reset();
    bubble_known_.reset();
    const Tail tail = options_.follow_tail ? tail_before(c) : Tail{};
    const std::size_t top = block_at(scroll.raw());
    const bool above = !options_.follow_tail && c.first < top && c.first + c.removed <= top;   // what is in sight stays there
    const float top_was = above ? block_top(top) : 0.f;
    heights_.erase(c.first, c.first + c.removed);
    std::vector<float> fresh;
    for (std::size_t i = c.first; i < c.first + c.inserted; ++i) fresh.push_back(shown_height(i));
    heights_.insert(c.first, fresh.begin(), fresh.end());
    if (folded_) follow_folds();   // the edit may have opened one
    if (above) scroll = DY{scroll.raw() + block_top(top - c.removed + c.inserted) - top_was};
    if (options_.follow_tail) {
        scroll = DY{tail_scroll(tail.removed, std::accumulate(fresh.begin(), fresh.end(), 0.f), tail.at_end)};
        pin_ = pin_ || tail.at_end;
    }
    if (highlighter_) follow_states(c);
}

View::Tail View::tail_before(const Change& c) const {
    const float old_total = total_height();
    return {Removed{c.removed, block_top(c.first), block_top(c.first + c.removed)},
            viewport_h.raw() <= 0.f || scroll.raw() >= old_total - viewport_h.raw() - 0.5f};
}

// The changed blocks' states are unknown, and so is everything after the first of them until a
// block past the edit is found to end as it did.
void View::follow_states(const Change& c) {
    const bool top_drop = c.first == 0 && c.inserted == 0 && c.removed > 0;
    const bool dropped_start_was_clear = top_drop && c.removed <= valid_ && ends_[c.removed - 1] == 0;
    ends_.erase(ends_.begin() + static_cast<std::ptrdiff_t>(c.first),
                ends_.begin() + static_cast<std::ptrdiff_t>(c.first + c.removed));
    ends_.insert(ends_.begin() + static_cast<std::ptrdiff_t>(c.first), c.inserted, unknown);
    if (edit_end_ > c.first + c.removed) edit_end_ = edit_end_ + c.inserted - c.removed;
    else if (edit_end_ > c.first) edit_end_ = c.first + c.inserted;
    edit_end_ = std::max(edit_end_, c.first + c.inserted);
    valid_ = dropped_start_was_clear ? valid_ - c.removed : std::min(valid_, c.first);
}

// The state block i's highlighting starts in. Brings the end states up to date from the first
// one an edit made unknown; stops early once a block past the edit ends as it did before.
// Between frames highlight_ahead() moves the valid states on by batches, as VS Code's tokenizer
// does in idle time, so this rarely has far to go.
Highlighter::State View::state_before(std::size_t i) {
    if (!highlighter_ || i == 0) return 0;
    std::vector<Span> scratch;
    while (valid_ < i) {
        const std::size_t k = valid_;
        scratch.clear();
        const Highlighter::State end = coloured(*highlighter_, doc_[k].text, k == 0 ? 0 : ends_[k - 1], scratch);
        if (k >= edit_end_ && end == ends_[k]) { valid_ = ends_.size(); break; }
        ends_[k] = end;
        valid_ = k + 1;
    }
    if (valid_ >= ends_.size()) edit_end_ = 0;
    return ends_[i - 1];
}

std::pair<const Highlighter*, Highlighter::State> View::coloured_by(std::size_t i) {
    const Block& b = doc_[i];
    if (highlighter_) return {highlighter_, state_before(i)};
    if (b.kind != BlockKind::code || b.info.empty()) return {nullptr, 0};
    std::size_t first = i;   // two blocks of one language, one after the other, have the lines of their fences between
    const auto goes_on = [&](const Block& above, const Block& below) {
        return above.kind == BlockKind::code && above.info == below.info
            && (below.source_line < 0 || above.source_line + 1 == below.source_line);
    };
    while (first > 0 && goes_on(doc_[first - 1], doc_[first])) --first;
    if (!code_ || code_->first != first) code_ = CodeLines{first, text::highlighter(b.info.substr(0, b.info.find_first_of(" \t,{"))), {}};
    std::vector<Span> scratch;
    while (code_->first + code_->ends.size() < i) {
        const std::size_t k = code_->ends.size();
        code_->ends.push_back(coloured(*code_->language, doc_[first + k].text, k == 0 ? 0 : code_->ends[k - 1], scratch));
        scratch.clear();
    }
    return {code_->language, i == first ? 0 : code_->ends[i - first - 1]};
}

bool View::in_comment_or_string(Position p) {
    if (!highlighter_) return false;
    const Block& b = doc_[p.block];
    const Key key{b.version, state_before(p.block)};
    if (!quoted_ || quoted_->key != key) {
        std::vector<Span> spans;
        coloured(*highlighter_, b.text, key.before, spans);
        quoted_ = Quoted{key, {}};
        for (const Span& s : spans)
            if (s.style == Style::comment || s.style == Style::string)
                quoted_->ranges.push_back({s.begin, s.end});
    }
    return std::ranges::any_of(quoted_->ranges, [&](const Word& r) { return r.begin <= p.byte && p.byte < r.end; });
}

// A composition goes before the hints at its byte, as the caret does.
std::vector<View::Insertion> View::insertions(std::size_t i) const {
    std::vector<Insertion> out;
    for (const InlayHint& h : doc_.inlay_hints_on(i))
        if (h.at.byte <= doc_[i].text.size()) out.push_back({core::utf8::snap(doc_[i].text, h.at.byte), h.text, Style::hint});
    if (const auto* c = composed(i))
        out.insert(std::ranges::lower_bound(out, c->at, {}, &Insertion::at), {c->at, c->text, c->suggested ? Style::suggested : Style::underline});
    return out;
}

std::size_t View::shown_byte(Position p, bool begins) const {
    std::size_t shown = p.byte;
    for (const Insertion& in : insertions(p.block))
        if (in.at < p.byte || (begins && in.at == p.byte)) shown += in.text.size();
    return shown;
}

std::size_t View::document_byte(std::size_t i, std::size_t shown) const {
    for (const Insertion& in : insertions(i)) {
        if (shown <= in.at) break;
        shown -= std::min(shown - in.at, in.text.size());
    }
    return std::min(shown, doc_[i].text.size());   // past it: the other lines of a suggestion
}

BlockLayout View::layout_with(const Block& b, std::vector<Span> colors, const std::vector<Insertion>& inserted) const {
    if (inserted.empty()) return layout_block(b, colors, style_);
    auto with = std::make_shared<Block>(b);
    std::size_t before = 0;
    for (const Insertion& in : inserted) {
        const std::size_t at = in.at + before, size = in.text.size();
        with->text.insert(at, in.text);
        for (std::vector<Span>* spans : {&colors, &with->spans})
            for (Span& s : *spans) {
                if (s.begin >= at) s.begin += size;
                if (s.end > at) s.end += size;
            }
        before += size;
        colors.push_back({at, at + size, in.style});
    }
    BlockLayout out = layout_block(*with, colors, style_);
    out.shown = std::move(with);
    return out;
}

std::vector<Span> View::colours(std::size_t i, const Highlighter* language, Highlighter::State before, std::size_t most) const {
    const std::string& text = doc_[i].text;
    std::vector<Span> out;
    if (language && text.size() <= longest_coloured)
        language->highlight(std::string_view(text).substr(0, core::utf8::snap(text, std::min(most, text.size()))), before, out);
    for (const SemanticSpan& s : doc_.semantic_spans_on(i))   // given for an older text, it may end past the line or in a letter
        if (s.begin < most)
            out.push_back({core::utf8::snap(text, std::min(s.begin, text.size())), core::utf8::snap(text, std::min(s.end, text.size())), s.style});
    return out;
}

void View::compose() {
    composed_.reset();
    if (!marks || (marks->preedit.empty() && marks->suggestion.empty())) return;
    if (marks->caret.block >= doc_.size() || doc_.fold_at(marks->caret.block)) return;
    const std::size_t i = marks->caret.block;
    auto colors = colours(i, highlighter_, highlighter_ ? state_before(i) : 0);
    const bool suggested = marks->preedit.empty();
    const std::string_view text = suggested ? marks->suggestion : marks->preedit;
    const std::string_view first = suggested ? text.substr(0, text.find('\n')) : text;
    composed_ = Composed{i, marks->caret.byte, doc_[i].version, std::string(first), suggested, {}};
    composed_->layout = layout_with(doc_[i], std::move(colors), insertions(i));
    if (first.size() < text.size()) add_rows(composed_->layout, text.substr(first.size() + 1));
}

// Under the block's own rows, greyed: the other lines of a suggestion. No position of the document is on them.
void View::add_rows(BlockLayout& l, std::string_view text) const {
    auto with = std::make_shared<Block>(*l.shown);
    for (const auto part : std::views::split(text, '\n')) {
        const Block line{.text = std::string(std::string_view(part))};
        const std::vector<Span> grey{{0, line.text.size(), Style::suggested}};
        BlockLayout under = layout_block(line, grey, style_);
        const std::size_t before = with->text.size() + 1;
        with->text += "\n" + line.text;
        for (Line& row : under.lines) {
            row.y += l.height;
            row.begin += before;
            row.end += before;
            for (Run& r : row.runs) { r.begin += before; r.end += before; }
            l.lines.push_back(std::move(row));
        }
        l.height += under.height;
    }
    l.shown = std::move(with);
}

const BlockLayout& View::layout(std::size_t i) {
    if (const auto* c = composed(i)) {
        if (heights_[i] != c->layout.height && !doc_.fold_at(i)) heights_.modify(i, [&](float& h) { h = c->layout.height; });
        return c->layout;
    }
    if (doc_[i].bubble.side == BubbleSide::none) {
        const BlockLayout& l = laid_out_alone(i);
        if (heights_[i] != l.height && !doc_.fold_at(i)) heights_.modify(i, [&](float& h) { h = l.height; });
        return l;
    }
    float widest = 0.f;   // the others' first: making one may empty the cache, and a reference to i's with it
    const auto [first, last] = bubble_of(i);
    for (std::size_t j = first; j <= last; ++j)
        if (j != i) widest = std::max(widest, laid_out_alone(j).bubble_natural);
    BlockLayout& l = laid_out_alone(i);
    l.bubble_w = std::max(widest, l.bubble_natural);
    place_bubble(i, l);
    if (heights_[i] != l.height && !doc_.fold_at(i)) heights_.modify(i, [&](float& h) { h = l.height; });
    return l;
}

// simplify: a bubble of more blocks than this is cut into boxes of as many; a chat's message is a few paragraphs.
// Keep each bubble's width in the view if long ones come.
constexpr std::size_t longest_bubble = 64;

std::pair<std::size_t, std::size_t> View::bubble_of(std::size_t i) {
    const BubbleSide side = doc_[i].bubble.side;
    const std::size_t start = bubble_start(i);
    const std::size_t first = start + (i - start) / longest_bubble * longest_bubble;
    std::size_t last = i;
    while (last + 1 < doc_.size() && last + 1 - first < longest_bubble && !doc_[last].bubble.ends && doc_[last + 1].bubble.side == side) ++last;
    return {first, last};
}

std::size_t View::bubble_start(std::size_t i) {
    const auto known = [&](std::size_t block) { return bubble_known_ && bubble_known_->first <= block && block <= bubble_known_->second; };
    if (known(i)) return bubble_known_->first;
    const BubbleSide side = doc_[i].bubble.side;
    std::size_t start = i;
    while (start > 0 && doc_[start - 1].bubble.side == side && !doc_[start - 1].bubble.ends)
        if (known(--start)) start = bubble_known_->first;
    bubble_known_ = {start, i};
    return start;
}

// On its side: the text moves with the box. Its width is the bubble's (bubble_w).
void View::place_bubble(std::size_t i, BlockLayout& l) {
    const float room = style_.width > 0.f ? style_.width - l.margin : l.bubble_w;
    const float x = l.margin + (doc_[i].bubble.side == BubbleSide::right ? std::max(0.f, room - l.bubble_w) : 0.f);
    l.indent += x - l.bubble_x;
    l.bubble_x = x;
}

BlockLayout& View::laid_out_alone(std::size_t i) {
    const Block& b = doc_[i];
    const auto [language, before] = coloured_by(i);
    const Key key{b.version, before, doc_.overlay_version(i)};
    auto it = cache_.find(key);
    if (it == cache_.end()) {
        if (cache_.size() >= cache_cap) { cache_.clear(); widest_ = 0.f; }
        it = cache_.emplace(key, layout_with(b, colours(i, language, before), insertions(i))).first;
        ++layouts_made_;
        if (!style_.wrap)
            for (const Line& line : it->second.lines)
                if (!line.runs.empty())
                    widest_ = std::max(widest_, it->second.indent + line.runs.back().x + line.runs.back().width);
    }
    return it->second;
}

void View::draw(render::DrawList& dl, Size size, const ui::Theme& theme) {
    moves_at_.reset();
    const float pad = options_.padding;
    digit_ = ui::text_width(theme.measurer, "0", options_.size, render::FontRole::Mono);
    gutter_ = triangles_ = margin_ = 0.f;
    if (options_.line_numbers) {
        // the numbers, then three characters' room: before the divider, the divider, after it
        triangles_ = doc_.sections().empty() ? 0.f : 1.25f * digit_;
        if (const int columns = doc_.margin_columns())   // the texts, and a character and a half before the numbers
            margin_ = (static_cast<float>(columns) + 1.5f) * ui::text_width(theme.measurer, "0", margin_text_size(), render::FontRole::Mono);
        gutter_ = (static_cast<float>(std::to_string(doc_.size()).size()) + 3.f) * digit_ + triangles_ + margin_;
    }
    const float map = options_.minimap ? minimap_width : 0.f;
    minimap_left_ = size.w.raw() - pad - map + minimap_margin;
    const float width = size.w.raw() - 2.f * pad - gutter_ - map;
    if (const bool wrap = doc_.wrap().value_or(options_.wrap);
        width != style_.width || wrap != style_.wrap || &theme != style_.theme || theme.taken != theme_taken_ || theme.measurer != style_.measurer) {
        const std::size_t first = block_at(scroll.raw());
        const float above = scroll.raw() - block_top(first);
        const bool shown = style_.theme != nullptr;   // before, a scroll offset was meant for the heights to come
        style_.width = width;
        style_.wrap = wrap;
        style_.theme = &theme;
        theme_taken_ = theme.taken;
        style_.measurer = theme.measurer;
        cache_.clear();
        widest_ = 0.f;
        reset_heights();
        if (shown) keep_first_line(first, above);
    }
    compose();
    text_w_ = width;
    const Height was_h = std::exchange(viewport_h, Height{std::max(0.f, size.h.raw() - 2.f * pad)});
    // A window that opens is laid out at a height or two before its own: brought into sight again
    // at the next one, unless the user scrolled meanwhile.
    if (!reveal_at_draw_ && revealed_ && revealed_h_ != viewport_h && scroll.raw() == drawn_scroll_) reveal_at_draw_ = revealed_;
    // A panel opened under it: what the user looked at stays in sight.
    if (!reveal_at_draw_ && viewport_h < was_h && scroll.raw() == drawn_scroll_) reveal_at_draw_ = lost_below(was_h);
    if (viewport_h.raw() > 0.f) {   // without a height nothing is in sight: it waits
        revealed_ = std::exchange(reveal_at_draw_, std::nullopt);
        revealed_h_ = viewport_h;
        if (revealed_ && revealed_->at.block < doc_.size()) {
            reveal(revealed_->at);
            if (revealed_->centred) centre(revealed_->at);
        }
    }
    age_glow();
    const auto clamp_scroll = [&] {
        content_h = Height{total_height()};
        // As tall as its room but for a rounding (grows()): all of it shows, nothing scrolls.
        if (std::abs(content_h.raw() - viewport_h.raw()) < 0.5f) content_h = viewport_h;
        scroll = DY{std::clamp(scroll.raw(), 0.f, std::max(0.f, content_h.raw() - viewport_h.raw()))};
    };
    if (options_.follow_tail && (pin_ || (at_bottom_ && scroll.raw() == drawn_scroll_))) pin_to_bottom();
    clamp_scroll();

    dl.clip_push(Point{X{0}, Y{0}}, size);
    if (options_.tinted) dl.filled_rect(Rect{Point{X{0}, Y{0}}, size}, theme.code_bg);
    if (options_.line_numbers) {   // the gutter: tinted, and a line between it and the text
        const float edge = pad + gutter_ - digit_;
        dl.filled_rect(Rect{Point{X{0}, Y{0}}, Size{Width{edge}, size.h}}, theme.gutter);
        dl.filled_rect(Rect{Point{X{edge}, Y{0}}, Size{Width{1.f}, size.h}}, theme.divider);
    }
    if (!options_.placeholder.empty() && doc_.size() == 1 && doc_[0].text.empty())
        dl.text(options_.placeholder, Point{X{pad + gutter_}, Y{pad}}, options_.size, theme.text_placeholder, 0.f,
                render::TextAnchor::TopLeft, render::FontStyle{options_.family});
    std::size_t i = block_at(scroll.raw());
    float y = block_top(i);
    first_drawn_ = std::min(i, doc_.size() - 1);
    last_drawn_ = first_drawn_;
    // Without wrapping the text column scrolls sideways under a fixed gutter: it is drawn in a
    // clip of its own, whose origin (DrawList::clip_push translates) dx takes back out.
    const float column = pad + gutter_;
    const float dx = style_.wrap ? 0.f : -column;
    if (!style_.wrap) dl.clip_push(Point{X{column}, Y{0}}, Size{Width{width}, size.h});
    std::vector<std::pair<std::size_t, float>> drawn;   // the blocks drawn, and their tops
    for (; i <= doc_.size() && y < scroll.raw() + viewport_h.raw(); ++i) {
        draw_phantoms(dl, i, pad + y - scroll.raw(), width, theme, dx);
        y = text_top(i);
        if (i == doc_.size()) break;
        if (const Fold* f = doc_.fold_at(i)) {
            if (fold_row(doc_, i)) draw_fold(dl, *f, pad + y - phantom_line_h() - scroll.raw(), width, theme, dx);
            i = f->first + f->count - 1;
            continue;
        }
        const BlockLayout& l = layout(i);
        draw_block(dl, i, l, pad + y - scroll.raw(), width, theme, dx);
        drawn.emplace_back(i, pad + y - scroll.raw());
        last_drawn_ = i;
        y += l.height;
    }
    if (!style_.wrap) dl.clip_pop();
    if (options_.line_numbers) {
        for (const auto& [k, top] : drawn) {
            draw_number(dl, k, layout(k), top, theme);
            draw_line_changes(dl, k, layout(k), top, theme);
        }
        draw_margin_texts(dl, drawn, theme);
    } else {
        for (const auto& [k, top] : drawn) draw_triangle(dl, k, layout(k), top, theme);
    }
    if (marks && marks->caret_shown && marks->caret.block < doc_.size()) {
        const std::size_t in_composition = composed(marks->caret.block) ? std::min(marks->preedit_caret, marks->preedit.size()) : 0;
        const Rect r = rect_of(marks->caret.block, shown_byte(marks->caret) + in_composition);
        if (r.origin.y.raw() + r.extent.h.raw() > 0.f && r.origin.y.raw() < size.h.raw())
            draw_caret(dl, r, marks->caret, theme);
    }
    if (marks)
        for (const Range& other : marks->others)
            if (std::ranges::binary_search(drawn, other.end.block, {}, [](const auto& d) { return d.first; }))
                draw_caret(dl, caret_rect(other.end), other.end, theme);
    if (peers)
        for (const PeerMark& mark : peers->get()) draw_peer(dl, mark);
    kept_ = heads_to_keep();
    if (!kept_.empty()) draw_kept_heads(dl, width, theme);
    if (options_.minimap) draw_minimap(dl, theme);
    dl.clip_pop();
    clamp_scroll();   // the blocks just laid out replaced their estimates
    clamp_sideways();
    pin_ = false;
    at_bottom_ = scroll.raw() >= content_h.raw() - viewport_h.raw() - 0.5f;
    drawn_scroll_ = scroll.raw();
}

// Never more than a third of what is in sight.
std::size_t View::most_heads() const {
    return std::min(doc_.kept_heads(), static_cast<std::size_t>(viewport_h.raw() / phantom_line_h() / 3.f));
}

// One more while the line that shows right under the rows kept so far, or would without the next, is in a section further in.
std::vector<std::size_t> View::heads_to_keep() const {
    std::vector<std::size_t> kept;
    for (const std::size_t most = most_heads(); kept.size() < most;) {
        const std::size_t under = block_at(scroll.raw() + static_cast<float>(kept.size() + 1) * phantom_line_h() - 0.5f);
        const auto heads = doc_.heads_over(under);
        if (heads.size() <= kept.size() || !std::ranges::equal(kept, heads | std::views::take(kept.size()))) break;
        kept.push_back(heads[kept.size()]);
    }
    return kept;
}

float View::room_of_heads(std::size_t block) const {
    const std::size_t most = most_heads();
    return most == 0 ? 0.f : static_cast<float>(std::min(most, doc_.heads_over(block).size())) * phantom_line_h();
}

Point View::on_its_line(Point p) const {
    const float row = phantom_line_h(), y = p.y.raw() - options_.padding;
    if (y < 0.f || y >= static_cast<float>(kept_.size()) * row || in_minimap(p)) return p;
    const auto i = static_cast<std::size_t>(y / row);
    return {p.x, Y{options_.padding + text_top(kept_[i]) - scroll.raw() + y - static_cast<float>(i) * row}};
}

void View::draw_kept_heads(render::DrawList& dl, float width, const ui::Theme& theme) {
    const float pad = options_.padding, row = phantom_line_h(), column = pad + gutter_;
    const float bottom = pad + static_cast<float>(kept_.size()) * row, whole = column + width;
    dl.filled_rect(Rect{Point{X{0}, Y{0}}, Size{Width{whole}, Height{bottom}}}, options_.tinted ? theme.code_bg : theme.canvas_bg);
    if (options_.line_numbers) {
        const float edge = column - digit_;
        dl.filled_rect(Rect{Point{X{0}, Y{0}}, Size{Width{edge}, Height{bottom}}}, theme.gutter);
        dl.filled_rect(Rect{Point{X{edge}, Y{0}}, Size{Width{1.f}, Height{bottom}}}, theme.divider);
    }
    for (std::size_t k = 0; k < kept_.size(); ++k) {
        const float top = pad + static_cast<float>(k) * row;
        dl.clip_push(Point{X{column}, Y{top}}, Size{Width{width}, Height{row}});   // of a wrapped one, the first line
        draw_block(dl, kept_[k], layout(kept_[k]), 0.f, width, theme, -column);
        dl.clip_pop();
        if (options_.line_numbers) draw_number(dl, kept_[k], layout(kept_[k]), top, theme);
    }
    dl.filled_rect(Rect{Point{X{0}, Y{bottom}}, Size{Width{whole}, Height{1.f}}}, theme.divider);
}

void View::pin_to_bottom() {
    float measured = 0.f;
    for (std::size_t i = doc_.size(); i-- > 0 && measured < viewport_h.raw();) measured += layout(i).height;
    scroll = DY{total_height()};   // clamp_scroll takes it back to the last screenful
}

namespace {
const LineCoverage* coverage_of(const Document& doc, std::size_t block) {
    const auto& lines = doc.line_coverage();
    const auto at = std::ranges::lower_bound(lines, block, {}, &LineCoverage::block);
    return at != lines.end() && at->block == block ? &*at : nullptr;
}
} // namespace

// A block's number in the gutter, right-aligned against the text column; the caret's brighter, a
// covered or missed line's in that colour, with a stripe at the gutter's edge for a missed one.
void View::draw_number(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme) const {
    const std::string number = std::to_string(i + 1);
    const float left = options_.padding + gutter_;
    const float w = ui::text_width(style_.measurer, number, style_.size, render::FontRole::Mono);
    const bool caret_here = marks && marks->caret.block == i;
    const LineCoverage* coverage = coverage_of(doc_, i);
    const render::Color plain = caret_here ? theme.text : theme.text_muted;
    const render::Color color = !coverage ? plain : coverage->covered ? theme.line_added : theme.line_deleted;
    if (coverage && !coverage->covered)
        dl.filled_rect(Rect{Point{X{options_.padding + margin_}, Y{top}}, Size{Width{3.f}, Height{l.height}}}, color);
    dl.text(number, Point{X{left - 1.75f * digit_ - triangles_ - w}, Y{top + l.lines.front().y}}, style_.size,
            color, 0.f, render::TextAnchor::TopLeft,
            render::FontStyle{render::FontRole::Mono});
    draw_gutter_marks(dl, i, l, top, theme);
    draw_triangle(dl, i, l, top, theme);
}

namespace {
// `text` within `columns` characters, the last one an ellipsis when it is longer.
std::string cut_to(const std::string& text, int columns) {
    const auto most = static_cast<std::size_t>(columns);
    if (core::utf8::count(text) <= most) return text;
    return text.substr(0, core::utf8::offset(text, most - 1)) + "\u2026";
}
} // namespace

// Those of a run whose first lines are scrolled away stay at the top, as long as the run goes on.
void View::draw_margin_texts(render::DrawList& dl, const std::vector<std::pair<std::size_t, float>>& drawn, const ui::Theme& theme) {
    if (margin_ <= 0.f) return;
    const float size = margin_text_size();
    const render::FontStyle font{render::FontRole::Mono};
    const float text_h = ui::line_height(style_.measurer, size, font);
    dl.clip_push(Point{X{options_.padding}, Y{0}}, Size{Width{margin_}, Height{viewport_h.raw() + 2.f * options_.padding}});
    const std::string* above = nullptr;
    for (const auto& [i, top] : drawn) {
        const MarginText* t = doc_.margin_text_at(i);
        if (t && (!above || *above != t->text)) {
            const Line& line = layout(i).lines.front();
            const float wanted = top + line.y + line.height - text_h;   // on the line of the text beside it
            const MarginText* next = doc_.margin_text_at(i + 1);
            const bool goes_on = next && next->text == t->text;
            const float y = goes_on ? std::max(wanted, options_.padding) : wanted;
            dl.text(cut_to(t->text, doc_.margin_columns()), Point{X{0}, Y{y}}, size, theme.text_muted, 0.f, render::TextAnchor::TopLeft, font);
        }
        above = t ? &t->text : nullptr;
    }
    dl.clip_pop();
}

const MarginText* View::margin_text_under(Point p) {
    return in_margin(p) && !below_text(p) ? doc_.margin_text_at(hit(p).block) : nullptr;
}

std::string View::margin_tip(std::size_t i) const {
    const MarginText* t = doc_.margin_text_at(i);
    if (!t) return {};
    return t->tooltip.empty() && cut_to(t->text, doc_.margin_columns()) != t->text ? t->text : t->tooltip;
}

void View::draw_triangle(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme) const {
    const Section* s = doc_.section_at(i);
    if (!s) return;
    const Line& line = options_.line_numbers ? l.lines.front() : l.lines.back();
    const float in_gutter = options_.padding + gutter_ - 1.25f * digit_ - 0.5f * triangles_;
    const float x = options_.line_numbers ? in_gutter : text_left(l) + text_end(l) + style_.size;
    const float y = top + line.y + 0.5f * line.height, half = 0.32f * style_.size, tip = 0.6f * half;
    if (s->closed)
        dl.filled_polygon({Point{X{x - tip}, Y{y - half}}, Point{X{x + tip}, Y{y}}, Point{X{x - tip}, Y{y + half}}}, theme.text_muted);
    else
        dl.filled_polygon({Point{X{x - half}, Y{y - tip}}, Point{X{x + half}, Y{y - tip}}, Point{X{x}, Y{y + tip}}}, theme.text_muted);
}

float View::text_end(const BlockLayout& l) const {
    const Line& last = l.lines.back();
    return last.runs.empty() ? 0.f : last.runs.back().x + last.runs.back().width;
}

std::optional<std::size_t> View::section_under(Point p) {
    const float y = p.y.raw() - options_.padding + scroll.raw();
    if (y < 0.f) return std::nullopt;
    const std::size_t i = block_at(y);
    const Section* s = i < doc_.size() && !doc_.fold_at(i) && y >= text_top(i) ? doc_.section_at(i) : nullptr;
    if (!s) return std::nullopt;
    if (!options_.line_numbers) return i;
    const float divider = options_.padding + gutter_ - digit_, x = p.x.raw();
    if (x < divider) return x >= divider - triangles_ - 0.5f * digit_ ? std::optional{i} : std::nullopt;
    const BlockLayout& l = layout(i);
    const float dots = text_left(l) + text_end(l) + digit_;   // two characters of gap, then "…"
    const bool on_last_line = y - text_top(i) >= l.lines.back().y;
    return s->closed && on_last_line && x >= dots && x < dots + 4.f * digit_ ? std::optional{i} : std::nullopt;
}

namespace {
// A dot, hollow, with a white "=" inside, or a diamond: each readable at 1x and unlike the others.
void draw_breakpoint(render::DrawList& dl, Point dot, float radius, GutterMarkKind kind, const ui::Theme& theme) {
    const float r = radius * 1.5f, x = std::round(dot.x.raw()), y = std::round(dot.y.raw());
    switch (kind) {
    case GutterMarkKind::breakpoint: dl.circle(dot, r, theme.breakpoint); break;
    case GutterMarkKind::breakpoint_disabled: dl.circle(dot, radius * 1.4f, theme.breakpoint, 1.5f); break;
    case GutterMarkKind::breakpoint_conditional: {
        // Whole pixels: a bar between two rows is a grey smear at 1x. Three rows apart, because the SDL
        // backend draws a rect one row taller than asked, and the bars must stay two.
        const float half = std::max(2.f, std::round(0.55f * r));
        const render::Color white = render::Color::rgba(255, 255, 255);
        dl.circle(Point{X{x}, Y{y}}, r, theme.breakpoint);
        dl.filled_rect(Rect{Point{X{x - half}, Y{y - 3.f}}, Size{Width{2.f * half}, Height{1.f}}}, white);
        dl.filled_rect(Rect{Point{X{x - half}, Y{y}}, Size{Width{2.f * half}, Height{1.f}}}, white);
        break;
    }
    case GutterMarkKind::logpoint: {
        const float h = 1.25f * r;
        // Two triangles, not one strip: the software rasterizer fills a polygon's points as an outline.
        dl.filled_polygon({Point{X{x}, Y{y - h}}, Point{X{x - h}, Y{y}}, Point{X{x + h}, Y{y}}}, theme.breakpoint);
        dl.filled_polygon({Point{X{x - h}, Y{y}}, Point{X{x + h}, Y{y}}, Point{X{x}, Y{y + h}}}, theme.breakpoint);
        break;
    }
    case GutterMarkKind::bookmark: break;   // drawn elsewhere: draw_bookmark
    }
}
} // namespace

// A ribbon, its end cut in a V. The room left of the widest number is 1.25 characters, and a missed line's stripe takes 3 px.
void View::draw_bookmark(render::DrawList& dl, const BlockLayout& l, float top, const ui::Theme& theme) const {
    const float half = std::max(2.f, std::round(0.35f * digit_)), height = std::round(1.1f * digit_);
    const float x = std::round(options_.padding + margin_ + 3.f), y = std::round(top + l.lines.front().y + 0.5f * l.lines.front().height - 0.5f * (height + half));
    const auto at = [&](float dx, float dy) { return Point{X{x + dx}, Y{y + dy}}; };
    dl.filled_rect(Rect{at(0.f, 0.f), Size{Width{2.f * half}, Height{height}}}, theme.accent);
    dl.filled_polygon({at(0.f, height), at(half, height), at(0.f, height + half)}, theme.accent);
    dl.filled_polygon({at(half, height), at(2.f * half, height), at(2.f * half, height + half)}, theme.accent);
}

void View::draw_gutter_marks(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top,
                             const ui::Theme& theme) const {
    const float left = options_.padding + gutter_;
    const float radius = std::max(2.f, 0.28f * digit_);
    const float middle = top + l.lines.front().y + 0.5f * l.lines.front().height;
    const Point dot{X{left - 0.5f * digit_}, Y{middle}};
    const auto here = [&](bool bookmark) {
        return std::ranges::find_if(doc_.gutter_marks(), [&](const GutterMark& m) {
            return m.block == i && (m.kind == GutterMarkKind::bookmark) == bookmark;
        });
    };
    if (here(true) != doc_.gutter_marks().end()) draw_bookmark(dl, l, top, theme);
    const auto breakpoint = here(false);
    if (breakpoint != doc_.gutter_marks().end()) {
        draw_breakpoint(dl, dot, radius, breakpoint->kind, theme);
    } else {
        for (const Mark& m : doc_.marks())
            if (i >= m.range.begin.block && i <= m.range.end.block) dl.circle(dot, radius, mark_color(theme, m.kind));
    }
    if (doc_.paused_line() == i) {
        const float tip = left - 0.15f * digit_, tail = left - 1.0f * digit_, half = 0.4f * digit_;
        dl.line(Point{X{tail}, Y{middle}}, Point{X{tip}, Y{middle}}, theme.text, 2.f);
        dl.polyline({Point{X{tip - half}, Y{middle - half}}, Point{X{tip}, Y{middle}}, Point{X{tip - half}, Y{middle + half}}},
                    theme.text, 2.f);
    }
}

namespace {
// A block's notes in one, two spaces apart, in the most severe of their tones.
struct JoinedNotes {
    std::string text;
    ui::Tone tone = ui::Tone::muted;
};

int severity(ui::Tone tone) {
    switch (tone) {
        case ui::Tone::error: return 4;
        case ui::Tone::warning: return 3;
        case ui::Tone::info:
        case ui::Tone::added:
        case ui::Tone::modified:
        case ui::Tone::deleted: return 2;
        case ui::Tone::normal: return 1;
        case ui::Tone::muted: break;
    }
    return 0;
}

JoinedNotes notes_of(const std::vector<LineNote>& notes, std::size_t block) {
    JoinedNotes joined;
    for (const LineNote& n : notes) {
        if (n.block != block) continue;
        joined.text += (joined.text.empty() ? "" : "  ") + n.text;
        if (severity(n.tone) > severity(joined.tone)) joined.tone = n.tone;
    }
    return joined;
}

ui::Color note_color(ui::Tone tone, const ui::Theme& theme) {
    return tone == ui::Tone::muted ? theme.line_note : ui::tone_color(tone, theme);
}
} // namespace

// simplify: a note does not count in the widest line, so one on the longest line cannot be
// scrolled into view without wrapping; widen widest_ by notes when an app needs the whole value.
void View::draw_line_notes(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float width,
                           const ui::Theme& theme, float dx) const {
    auto [note, tone] = notes_of(doc_.line_notes(), i);
    if (const Section* s = doc_.section_at(i); s && s->closed && options_.line_numbers)
        note = note.empty() ? "\u2026" : "\u2026  " + note;
    if (note.empty()) return;
    const Line& last = l.lines.back();
    const render::FontStyle font{style_.family};
    const float gap = 2.f * ui::text_width(style_.measurer, "0", style_.size, font);
    const float column = options_.padding + gutter_ + dx;
    const float row_h = ui::line_height(style_.measurer, style_.size, font);
    dl.clip_push(Point{X{column}, Y{top + last.y}}, Size{Width{width}, Height{last.height}});   // origin moves to the clip's
    dl.text(note, Point{X{text_left(l) + dx - column + text_end(l) + gap}, Y{last.height - row_h}}, style_.size,
            note_color(tone, theme), 0.f, render::TextAnchor::TopLeft, font);
    dl.clip_pop();
}

// Changed lines: a bar against the gutter's edge beside an added or modified block, a notch across
// it above a block where lines were deleted (below the last block, for lines deleted at the end).
// simplify: every change is looked at for each drawn block; a gutter shows a few dozen at most.
void View::draw_line_changes(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top,
                             const ui::Theme& theme) const {
    constexpr float bar = 3.f;
    const float edge = options_.padding + gutter_ - digit_;
    const float height = l.height;
    const bool last = i + 1 == doc_.size();
    for (const LineChange& c : doc_.line_changes()) {
        if (c.kind == LineChangeKind::deleted) {
            const bool above = c.first == i, below = last && c.first >= doc_.size();
            if (above || below)
                dl.filled_rect(Rect{Point{X{edge - 2.f * bar}, Y{(above ? top : top + height) - 1.f}},
                                    Size{Width{3.f * bar}, Height{2.f}}},
                               theme.line_deleted);
        } else if (c.first <= i && i < c.first + c.count) {
            dl.filled_rect(Rect{Point{X{edge - bar}, Y{top}}, Size{Width{bar}, Height{height}}},
                           c.kind == LineChangeKind::added ? theme.line_added : theme.line_modified);
        }
    }
}

// simplify: every change is scanned for each drawn block, so drawing costs blocks x changes; a
// review shows a few dozen changes at most. Upgrade to a binary search over the changes sorted by
// first line when a file has thousands.
std::optional<render::Color> View::change_tint(std::size_t i, const ui::Theme& theme) const {
    if (!doc_.line_changes_tinted()) return std::nullopt;
    for (const LineChange& c : doc_.line_changes()) {
        if (c.kind == LineChangeKind::deleted || i < c.first || i >= c.first + c.count) continue;
        const render::Color bar = c.kind == LineChangeKind::added ? theme.line_added : theme.line_modified;
        return render::Color::rgba(bar.r, bar.g, bar.b, change_tint_alpha);
    }
    return std::nullopt;
}

void View::draw_changed_words(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top,
                              const ui::Theme& theme, float dx) const {
    const auto words = highlights_on(doc_.changed_words(), i);
    const render::Color green = theme.line_added;
    for (const Range& word : words) draw_range(dl, i, l, top, word, render::Color::rgba(green.r, green.g, green.b, word_tint_alpha), false, dx);
}

std::vector<float> View::header_starts(const PhantomLine& header) const {
    const float size = phantom_small();
    const float gap = ui::text_width(style_.measurer, header_separator, size, render::FontRole::Ui);
    std::vector<float> starts;
    float x = 0.f;
    for (const std::string& word : header.rows) {
        starts.push_back(x);
        x += ui::text_width(style_.measurer, word, size, render::FontRole::Ui) + gap;
    }
    return starts;
}

void View::draw_phantom_row(render::DrawList& dl, const PhantomLine& p, std::size_t row, float y, float width,
                            const ui::Theme& theme) const {
    const float h = phantom_line_h();
    const float left = phantom_left();
    if (p.kind == PhantomKind::removed) {
        const render::Color red = theme.line_deleted;
        dl.filled_rect(Rect{Point{X{0.f}, Y{y}}, Size{Width{width}, Height{h}}}, render::Color::rgba(red.r, red.g, red.b, change_tint_alpha));
        const std::string& text = p.rows[row];
        const auto x_of = [&](std::size_t byte) {
            return left + ui::text_width(style_.measurer, std::string_view(text).substr(0, byte), style_.size, style_.family);
        };
        if (row < p.words.size())
            for (const Word& w : p.words[row])
                dl.filled_rect(Rect{Point{X{x_of(w.begin)}, Y{y}}, Size{Width{x_of(w.end) - x_of(w.begin)}, Height{h}}},
                               render::Color::rgba(red.r, red.g, red.b, word_tint_alpha));
        dl.text(text, Point{X{left}, Y{y}}, style_.size, theme.text_muted, 0.f, render::TextAnchor::TopLeft, render::FontStyle{style_.family});
        return;
    }
    const float size = phantom_small();
    const float text_y = y + 0.5f * (h - ui::line_height(style_.measurer, size, render::FontRole::Ui));
    const std::vector<float> starts = header_starts(p);
    for (std::size_t k = 0; k < p.rows.size(); ++k) {
        dl.text(p.rows[k], Point{X{left + starts[k]}, Y{text_y}}, size, theme.line_note, 0.f, render::TextAnchor::TopLeft,
                render::FontStyle{render::FontRole::Ui});
        if (k + 1 == p.rows.size()) break;
        const float word_w = ui::text_width(style_.measurer, p.rows[k], size, render::FontRole::Ui);
        dl.text(std::string{header_separator}, Point{X{left + starts[k] + word_w}, Y{text_y}}, size, theme.line_note, 0.f,
                render::TextAnchor::TopLeft, render::FontStyle{render::FontRole::Ui});
    }
}

// The rows above block i, clipped at the text column's right edge (no wrapping).
void View::draw_phantoms(render::DrawList& dl, std::size_t i, float top, float width, const ui::Theme& theme,
                         float dx) const {
    const auto rows = phantom_rows_at(doc_, i);
    if (rows.empty()) return;
    const float h = phantom_line_h();
    const float column = options_.padding + gutter_ + dx;
    dl.clip_push(Point{X{column}, Y{top}}, Size{Width{width}, Height{h * static_cast<float>(rows.size())}});
    for (std::size_t k = 0; k < rows.size(); ++k)
        draw_phantom_row(dl, *rows[k].line, rows[k].row, static_cast<float>(k) * h, width, theme);
    dl.clip_pop();
}

namespace {
std::string lines_said(std::size_t count) { return std::to_string(count) + (count == 1 ? " line" : " lines"); }
} // namespace

void View::draw_fold(render::DrawList& dl, const Fold& f, float top, float width, const ui::Theme& theme, float dx) const {
    const float h = phantom_line_h(), size = phantom_small(), left = options_.padding + gutter_ + dx;
    dl.filled_rect(Rect{Point{X{left}, Y{top}}, Size{Width{width}, Height{h}}}, theme.gutter);
    const std::string label = f.label.empty() ? lines_said(f.count) : f.label;
    const float text_y = top + 0.5f * (h - ui::line_height(style_.measurer, size, render::FontRole::Ui));
    dl.text("\u2026  " + label, Point{X{left}, Y{text_y}}, size, theme.text_muted, 0.f, render::TextAnchor::TopLeft,
            render::FontStyle{render::FontRole::Ui});
}

std::optional<std::size_t> View::fold_row_at(Point p) const {
    const float y = p.y.raw() - options_.padding + scroll.raw();
    if (y < 0.f) return std::nullopt;
    const std::size_t i = block_at(y);
    const Fold* f = fold_row(doc_, i);
    if (!f || y < text_top(i) - phantom_line_h() || y >= text_top(i)) return std::nullopt;
    return f->first;
}

std::optional<PhantomHit> View::phantom_at(Point p) {
    const float y = p.y.raw() - options_.padding + scroll.raw();
    const std::size_t i = block_at(y);
    const auto rows = phantom_rows_at(doc_, i);
    const float row = (y - block_top(i)) / phantom_line_h();
    if (row < 0.f || row >= static_cast<float>(rows.size())) return std::nullopt;
    const PhantomRow& at = rows[static_cast<std::size_t>(row)];
    if (at.line->kind != PhantomKind::header) return std::nullopt;
    const float x = p.x.raw() - options_.padding - gutter_ - phantom_left();
    const std::vector<float> starts = header_starts(*at.line);
    for (std::size_t k = 0; k < starts.size(); ++k) {
        const float w = ui::text_width(style_.measurer, at.line->rows[k], phantom_small(), render::FontRole::Ui);
        if (x >= starts[k] && x < starts[k] + w) return PhantomHit{at.line->tag, k, at.line->rows[k]};
    }
    return std::nullopt;
}

namespace {
// On the first picture of an animation, when it has the room.
void draw_still_note(render::DrawList& dl, Rect picture, const ui::TextMeasurer* measurer) {
    constexpr std::string_view note = "Animated: only its first picture is shown";
    constexpr float size = 11.f, pad = 5.f;
    const Size card{Width{ui::text_width(measurer, note, size) + 2.f * pad}, Height{ui::line_height(measurer, size) + pad}};
    if (card.w.raw() > picture.extent.w.raw() || 2.f * card.h.raw() > picture.extent.h.raw()) return;
    dl.rounded_rect(Rect{picture.origin, card}, render::Color::rgba(0, 0, 0, 160), 3.f);
    dl.text(std::string{note}, picture.origin + core::Offset{DX{pad}, DY{pad / 2.f}}, size, render::Color::rgba(255, 255, 255));
}
} // namespace

std::shared_ptr<const render::Image> View::play(render::MovingPicture& picture) const {
    auto image = picture.at(std::chrono::steady_clock::now());
    if (const auto next = picture.next()) moves_at_ = moves_at_ ? std::min(*moves_at_, *next) : *next;
    return image;
}

namespace {
// Whether block a and the block b after it are drawn in one box: of one bubble, or of one tone outside bubbles.
bool same_box(const Block& a, const Block& b) {
    if (a.bubble.side != b.bubble.side) return false;
    if (a.bubble.side != BubbleSide::none) return !a.bubble.ends;
    return a.tone == b.tone && a.tone != ui::Tone::normal;
}
} // namespace

// The line under a row, the header's stronger, and those between its cells. A bubble's last row has none under it, unless it is the header.
void View::draw_table_lines(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float left, float width, float text_x,
                            const ui::Theme& theme) const {
    const bool last = doc_[i].bubble.ends && !l.columns.empty() && !l.header_rule;
    const float down = last ? l.ground : l.height - l.after;
    const auto [x, w] = box_across(i, l, width);
    const auto d = theme.divider;
    const auto under = l.header_rule ? d : render::Color::rgba(d.r, d.g, d.b, static_cast<std::uint8_t>(d.a / 2));
    if (!last) dl.filled_rect(Rect{Point{X{left + x}, Y{top + down - 1.f}}, Size{Width{w}, Height{1.f}}}, under);
    for (std::size_t c = 1; c < l.columns.size(); ++c)
        dl.filled_rect(Rect{Point{X{text_x + l.columns[c] - 0.5f * style_.size}, Y{top}}, Size{Width{1.f}, Height{down}}}, d);
}

// Where block i's part of its box lies across: its bubble's, or the column from its margin.
std::pair<float, float> View::box_across(std::size_t i, const BlockLayout& l, float width) const {
    if (doc_[i].bubble.side != BubbleSide::none) return {l.bubble_x, l.bubble_w};
    return {l.margin, width - l.margin};
}

// Block i's part of its box (a bubble, a toned run): rounded at the top on its first block, at the bottom on its last,
// square between them, so that its blocks are one box. Of the tone over the view's background, opaque: the parts meet
// without a seam.
void View::draw_box(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float left, float width,
                    const ui::Theme& theme) const {
    const Block& b = doc_[i];
    const bool first = i == 0 || !same_box(doc_[i - 1], b);
    const bool last = i + 1 == doc_.size() || !same_box(b, doc_[i + 1]);
    const float h = last ? l.height - l.after : l.height;
    const auto back = options_.tinted ? theme.code_bg : theme.canvas_bg;
    constexpr float pale = 40.f / 255.f;   // the text stays readable over any tone
    const auto fill = b.tone == ui::Tone::normal ? theme.surface : ui::mix(back, ui::tone_color(b.tone, theme), pale);
    const auto [x, w] = box_across(i, l, width);
    const Rect box{Point{X{left + x}, Y{top}}, Size{Width{w}, Height{h}}};
    const float radius = std::min(box_radius * style_.size, 0.5f * std::min(w, h));
    dl.rounded_rect(box, fill, radius);
    const float square = std::min(radius, h);
    if (!first) dl.filled_rect(Rect{box.origin, Size{box.extent.w, Height{square}}}, fill);
    if (!last) dl.filled_rect(Rect{Point{box.origin.x, Y{top + h - square}}, Size{box.extent.w, Height{square}}}, fill);
}

// A bubble's time, in its last block's bottom right corner.
void View::draw_time(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float left, float width,
                     const ui::Theme& theme) const {
    if (l.time_w <= 0.f) return;
    const Block& b = doc_[i];
    const float h = l.height - l.after;
    const auto [x, w] = box_across(i, l, width);
    const float size = bubble_time_scale * style_.size;
    const float time_h = ui::line_height(style_.measurer, size, style_.family);
    dl.text(b.bubble.time, Point{X{left + x + w - l.inset - l.time_w}, Y{top + h - bubble_pad * style_.size - time_h}},
            size, theme.text_muted, 0.f, render::TextAnchor::TopLeft, render::FontStyle{style_.family});
}

void View::draw_block(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float width,
                      const ui::Theme& theme, float dx) const {
    const Block& b = shown_block(i, l);
    const float left = options_.padding + gutter_ + dx;
    const float text_x = text_left(l) + dx;
    const bool caret_here = marks && marks->caret.block == i;
    if (l.shade) draw_box(dl, i, l, top, left, width, theme);   // first: opaque, under the lines' highlights
    if (options_.current_line && caret_here)
        dl.filled_rect(Rect{Point{X{left}, Y{top}}, Size{Width{width}, Height{l.height}}}, theme.current_line);
    if (std::ranges::binary_search(doc_.lit_lines(), i))
        dl.filled_rect(Rect{Point{X{left}, Y{top}}, Size{Width{width}, Height{l.height}}}, theme.lit_line);
    if (doc_.paused_line() == i)
        dl.filled_rect(Rect{Point{X{left}, Y{top}}, Size{Width{width}, Height{l.height}}}, theme.paused_line);
    if (glow_ && glow_->block == i) {
        constexpr float strongest = 90.f;   // of 255: the text stays readable over it
        const auto k = theme.primary;
        dl.filled_rect(Rect{Point{X{left}, Y{top}}, Size{Width{width}, Height{l.height}}},
                       render::Color::rgba(k.r, k.g, k.b, static_cast<std::uint8_t>(strongest * glow_->strength)));
    }
    const float box = l.height - l.after;
    if (l.background) {   // a code block's, in its box when it has one, tinted by the box's tone
        const auto [x, w] = box_across(i, l, width);
        const float down = l.inset > 0.f && doc_[i].bubble.ends ? l.ground : box;   // not over the bubble's bottom room
        const Rect ground{Point{X{left + x + l.inset}, Y{top}}, Size{Width{std::max(0.f, w - 2.f * l.inset)}, Height{down}}};
        dl.filled_rect(ground, *l.background);
        if (l.shade && l.shade->a > 0) dl.filled_rect(ground, *l.shade);
    }
    if (l.shade) draw_time(dl, i, l, top, left, width, theme);
    if (const auto tint = change_tint(i, theme))
        dl.filled_rect(Rect{Point{X{left}, Y{top}}, Size{Width{width}, Height{box}}}, *tint);
    draw_changed_words(dl, i, l, top, theme, dx);
    if (l.quote_bar) dl.filled_rect(Rect{Point{X{left + l.margin}, Y{top}}, Size{Width{3.f}, Height{box}}}, theme.divider);
    if (l.rule) dl.filled_rect(Rect{Point{X{left + l.margin}, Y{top + box / 2.f}}, Size{Width{width - l.margin}, Height{1.f}}}, theme.divider);
    if (l.header_rule || !l.columns.empty()) draw_table_lines(dl, i, l, top, left, width, text_x, theme);
    if (!l.marker.empty()) {
        const float w = ui::text_width(style_.measurer, l.marker, style_.size, style_.family);
        dl.text(l.marker, Point{X{text_x - w - 0.4f * style_.size}, Y{top + l.lines.front().y}}, style_.size,
                theme.text_muted, 0.f, render::TextAnchor::TopLeft, render::FontStyle{style_.family});
    }
    if (doc_.indent_guides()) draw_indent_guides(dl, i, l, top, theme, dx);
    for (const Range& use : doc_.uses())
        draw_range(dl, i, l, top, use, render::Color::rgba(theme.text_muted.r, theme.text_muted.g, theme.text_muted.b, use_alpha), false, dx);
    if (decorations)
        for (const Range& h : decorations->get()) draw_range(dl, i, l, top, h, theme.text_match, false, dx);
    if (peers)
        for (const PeerMark& mark : peers->get()) {
            const Range selection = Range::spanning(mark.selection.begin, mark.selection.end);
            if (!selection.empty()) draw_range(dl, i, l, top, selection, peer_tint(mark.color), true, dx);
        }
    if (marks) {
        for (const Range& h : highlights_on(marks->highlights, i)) draw_range(dl, i, l, top, h, theme.text_match, false, dx);
        draw_range(dl, i, l, top, Range::spanning(marks->caret, marks->anchor), theme.text_selection, true, dx);
        for (const Range& other : marks->others)
            draw_range(dl, i, l, top, Range::spanning(other.begin, other.end), theme.text_selection, true, dx);
    }
    for (const Mark& m : doc_.marks()) draw_mark(dl, i, l, top, m.range, mark_color(theme, m.kind), dx);
    if (underlined) draw_mark(dl, i, l, top, *underlined, theme.primary, dx);
    for (const Line& line : l.lines) {
        if (!in_sight(line, top)) continue;
        const float line_top = top + line.y, text_bottom = line_top + line.height - line.below;
        for (const Run& r : line.runs) {
            if (r.image) {
                const Rect at{Point{X{text_x + r.x}, Y{text_bottom + r.image_below - r.image_height}}, Size{Width{r.width}, Height{r.image_height}}};
                dl.image(r.moving ? play(*r.moving) : r.image, at);
                if (r.first_of_many) draw_still_note(dl, at, style_.measurer);
                continue;
            }
            const float run_h = ui::line_height(style_.measurer, r.look.size, r.look.font);
            const float run_top = text_bottom - run_h;   // bottoms aligned: mixed sizes share a line
            const X x{text_x + r.x};
            if (!style_.wrap && (x.raw() + r.width < left || x.raw() > left + width)) continue;
            if (r.look.background) dl.filled_rect(Rect{Point{x, Y{line_top}}, Size{Width{r.width}, Height{line.height}}}, *r.look.background);
            if (!r.tab) dl.text(b.text.substr(r.begin, r.end - r.begin), Point{x, Y{run_top}}, r.look.size, r.look.color, 0.f,
                    render::TextAnchor::TopLeft, r.look.font);
            if (r.look.underline) dl.filled_rect(Rect{Point{x, Y{run_top + underline_at * run_h}}, Size{Width{r.width}, Height{1.f}}}, r.look.color);
            if (r.look.strike) dl.filled_rect(Rect{Point{x, Y{run_top + strike_at * run_h}}, Size{Width{r.width}, Height{1.f}}}, r.look.color);
            if (doc_.spaces_shown()) draw_spaces(dl, b, r, x.raw(), text_bottom - 0.5f * run_h, theme);
        }
    }
    draw_line_notes(dl, i, l, top, width, theme, dx);
}

// How far in block i's words start, in columns, its tabs at the document's stops; an empty line as the less indented of
// those around it.
std::size_t View::indent_columns(std::size_t i) const {
    constexpr std::size_t most_empty = 200;
    const auto columns = [&](std::size_t k) -> std::optional<std::size_t> {
        const std::string_view text = doc_[k].text;
        const auto stop = static_cast<std::size_t>(doc_.indent().width);
        std::size_t at = 0;
        for (const char c : text) {
            if (c == '\t') at = (at / stop + 1) * stop;
            else if (c == ' ') ++at;
            else return at;
        }
        return std::nullopt;
    };
    if (const auto own = columns(i)) return *own;
    const auto next_written = [&](std::size_t k, int step) -> std::size_t {
        for (std::size_t n = 0; n < most_empty; ++n) {
            if (step < 0 ? k == 0 : k + 1 >= doc_.size()) return 0;
            k = step < 0 ? k - 1 : k + 1;
            if (const auto own = columns(k)) return *own;
        }
        return 0;
    };
    return std::min(next_written(i, -1), next_written(i, 1));
}

void View::draw_indent_guides(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme,
                              float dx) const {
    const auto step = static_cast<std::size_t>(doc_.indent().width);
    const float column = ui::text_width(style_.measurer, " ", style_.size, render::FontStyle{style_.family});
    const float height = l.lines.size() == 1 ? l.height : l.lines.front().height;   // the rows a long line goes on in start at the left
    for (std::size_t at = 0, end = indent_columns(i); at < end; at += step)
        dl.filled_rect(Rect{Point{X{text_left(l) + dx + static_cast<float>(at) * column}, Y{top}}, Size{Width{1.f}, Height{height}}}, theme.divider);
}

// A dot for each space of the run, at half its height; an arrow for a tab; a low line for a space that breaks no line,
// which looks like one and is another character.
void View::draw_spaces(render::DrawList& dl, const Block& b, const Run& r, float x, float middle, const ui::Theme& theme) const {
    constexpr float dot = 2.f;
    const render::Color color = render::Color::rgba(theme.text_muted.r, theme.text_muted.g, theme.text_muted.b, 150);
    if (r.tab) {
        const float head = 0.2f * style_.size, end = x + r.width - 2.f;
        dl.line(Point{X{x + 2.f}, Y{middle}}, Point{X{end}, Y{middle}}, color);
        dl.polyline({Point{X{end - head}, Y{middle - head}}, Point{X{end}, Y{middle}}, Point{X{end - head}, Y{middle + head}}}, color);
        return;
    }
    const std::string_view words = std::string_view(b.text).substr(r.begin, r.end - r.begin);
    const auto width_to = [&](std::size_t byte) { return ui::text_width(style_.measurer, words.substr(0, byte), r.look.size, r.look.font); };
    for (std::size_t k = words.find(' '); k != std::string_view::npos;) {
        const std::size_t end = std::min(words.find_first_not_of(' ', k), words.size());
        const float from = width_to(k), space = (width_to(end) - from) / static_cast<float>(end - k);
        for (std::size_t n = 0; n < end - k; ++n)
            dl.filled_rect(Rect{Point{X{x + from + (static_cast<float>(n) + 0.5f) * space - 0.5f * dot}, Y{middle}}, Size{Width{dot}, Height{dot}}}, color);
        k = words.find(' ', end);
    }
    constexpr std::string_view unbreaking = "\xC2\xA0";
    for (std::size_t k = words.find(unbreaking); k != std::string_view::npos; k = words.find(unbreaking, k + unbreaking.size())) {
        const float from = width_to(k), to = width_to(k + unbreaking.size());
        dl.filled_rect(Rect{Point{X{x + from + 1.f}, Y{middle + 0.3f * style_.size}}, Size{Width{to - from - 2.f}, Height{dot}}}, theme.error);
    }
}

template <typename F>
void View::for_each_span(std::size_t i, const BlockLayout& l, float top, const Range& r, float dx, float newline, F&& fn) const {
    const Block& b = shown_block(i, l);
    const std::size_t a = i == r.begin.block ? shown_byte(r.begin, true) : 0;
    const std::size_t z = i == r.end.block ? shown_byte(r.end) : b.text.size();
    const float text_x = text_left(l) + dx;
    for (std::size_t k = 0; k < l.lines.size(); ++k) {
        const Line& line = l.lines[k];
        if (!in_sight(line, top)) continue;
        const bool last = k + 1 == l.lines.size();
        const std::size_t la = std::max(a, line.begin), lz = std::min(z, line.end);
        if (la > lz || (la == lz && !(last && newline > 0.f && la == b.text.size()))) continue;
        const float x0 = text::x_of(b, line, la, style_), x1 = text::x_of(b, line, lz, style_) + (last ? newline : 0.f);
        fn(line, text_x + x0, text_x + x1);
    }
}

// The part of range r on block i, line by line, behind the text. With `with_newline`, a range
// that goes on past the block's end covers a space's width there: the newline it holds.
void View::draw_range(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, Range r,
                      render::Color color, bool with_newline, float dx) const {
    if (r.empty() || i < r.begin.block || i > r.end.block) return;
    const float newline = with_newline && i < r.end.block ? 0.5f * style_.size : 0.f;
    for_each_span(i, l, top, r, dx, newline, [&](const Line& line, float x0, float x1) {
        dl.filled_rect(Rect{Point{X{x0}, Y{top + line.y}}, Size{Width{x1 - x0}, Height{line.height}}}, color);
    });
}

// A diagnostic's underline: a 2 px rule under the marked text, line by line.
void View::draw_mark(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const Range& r,
                     render::Color color, float dx) const {
    if (r.empty() || i < r.begin.block || i > r.end.block) return;
    for_each_span(i, l, top, r, dx, 0.f, [&](const Line& line, float x0, float x1) {
        dl.filled_rect(Rect{Point{X{x0}, Y{top + line.y + line.height - line.below - 2.f}}, Size{Width{x1 - x0}, Height{2.f}}}, color);
    });
}

// A peer's caret: a 2 px bar in its colour where it stands, with its name on a flag above. A peer
// whose position names a block that is gone shows nothing, as a Yjs binding does on a stale one.
void View::draw_peer(render::DrawList& dl, const PeerMark& mark) {
    const Position head = mark.selection.end;
    if (head.block >= doc_.size()) return;
    const Rect bar = caret_rect(head);
    const bool in_sight = bar.origin.y.raw() + bar.extent.h.raw() > 0.f &&
                          bar.origin.y.raw() < viewport_h.raw();
    if (!in_sight) return;
    dl.filled_rect(Rect{bar.origin, Size{Width{2.f}, bar.extent.h}}, mark.color);
    draw_peer_name(dl, mark, bar);
}

void View::draw_peer_name(render::DrawList& dl, const PeerMark& mark, const Rect& bar) {
    if (mark.name.empty()) return;
    // The flag is one line box tall, so it fits above its own line and its text stays inside it.
    const float h = bar.extent.h.raw();
    const float size = 0.65f * h;
    const render::FontStyle font{options_.family};
    const float pad = 4.f;
    const float w = ui::text_width(style_.measurer, mark.name, size, font) + 2.f * pad;
    // Above its line, as the bindings draw it; below the line when the view's top is in the way.
    const float top = bar.origin.y.raw() >= h ? bar.origin.y.raw() - h : bar.origin.y.raw() + h;
    const Rect flag{Point{X{bar.origin.x.raw() - 1.f}, Y{top}}, Size{Width{w}, Height{h}}};
    dl.rounded_rect(flag, mark.color, 3.f);
    const float text_top = top + (h - ui::line_height(style_.measurer, size, font)) / 2.f;
    dl.text(mark.name, Point{X{flag.origin.x.raw() + pad}, Y{text_top}}, size, text_on(mark.color), 0.f,
            render::TextAnchor::TopLeft, font);
}

// The line holding `byte`: the last whose start is at or before it, so the caret at a wrap point
// sits at the start of the next line, where typing goes.
std::size_t View::line_of(const BlockLayout& l, std::size_t byte) {
    std::size_t k = 0;
    while (k + 1 < l.lines.size() && l.lines[k + 1].begin <= byte) ++k;
    return k;
}

namespace {
// The line of a block nearest `y` (from the block's top): in a table's row, of the cell at `x`.
std::size_t line_at(const BlockLayout& l, float x, float y, float half_gap) {
    std::size_t cell = 0;
    while (cell + 1 < l.columns.size() && l.columns[cell + 1] - half_gap <= x) ++cell;
    std::size_t k = 0;
    while (l.lines[k].cell < cell) ++k;
    while (k + 1 < l.lines.size() && l.lines[k + 1].cell == cell && l.lines[k + 1].y <= y) ++k;
    return k;
}

constexpr float past_the_end = std::numeric_limits<float>::max();
}

Position View::hit(Point p) {
    const float pad = options_.padding;
    const float y = std::max(0.f, p.y.raw() - pad + scroll.raw());
    const std::size_t i = block_at(y);
    if (i >= doc_.size() || doc_.fold_at(i)) {   // below the text, or on a fold's row: the text beside it
        if (const auto before = doc_.shown_before(std::min(i, doc_.size()))) return {*before, doc_[*before].text.size()};
        return {doc_.shown_after(i).value_or(0), 0};
    }
    if (y < text_top(i)) return {i, 0};
    const BlockLayout& l = layout(i);
    const float local = y - text_top(i);
    const float x = p.x.raw() - text_left(l);
    const std::size_t k = line_at(l, x, local, 0.5f * style_.size);
    return {i, document_byte(i, text::byte_at(shown_block(i, l), l.lines[k], x, style_))};
}

float View::caret_x(Position p) {
    const BlockLayout& l = layout(p.block);
    const std::size_t byte = shown_byte(p);
    return text::x_of(shown_block(p.block, l), l.lines[line_of(l, byte)], byte, style_);
}

Rect View::caret_rect(Position p) { return rect_of(p.block, shown_byte(p)); }

Rect View::rect_of(std::size_t block, std::size_t shown) {
    const BlockLayout& l = layout(block);
    const Line& line = l.lines[line_of(l, shown)];
    const float pad = options_.padding;
    const float x = text_left(l) + text::x_of(shown_block(block, l), line, shown, style_);
    const float y = pad + text_top(block) + line.y - scroll.raw();
    return Rect{Point{X{x}, Y{y}}, Size{Width{0.f}, Height{line.height}}};
}

// A link that goes on to a second line is where its first one is.
void View::add_span_parts(std::vector<ui::AccessPart>& out, std::size_t block) {
    const BlockLayout& l = layout(block);
    const Block& b = shown_block(block, l);
    for (const Span& s : b.spans) {
        if (s.style != Style::link && s.style != Style::image) continue;
        const Line& line = l.lines[line_of(l, s.begin)];
        const Rect from = rect_of(block, s.begin);
        const float left = text_left(l), end = left + text::x_of(b, line, std::min(s.end, line.end), style_);
        out.push_back({.info = {.role = s.style == Style::link ? ui::Role::Link : ui::Role::Image,
                                .name = b.text.substr(s.begin, s.end - s.begin), .value = s.target},
                       .bounds = {from.origin, Size{Width{std::max(0.f, end - from.origin.x.raw())}, from.extent.h}}});
    }
}

ui::AccessPart View::section_part(const Section& s) {
    const std::string& text = doc_[s.head].text;
    const std::size_t words = std::min(text.find_first_not_of(" \t"), text.size());
    const Rect at = rect_of(s.head, 0);
    return {.info = {.role = ui::Role::Button, .name = text.substr(words),
                     .value = s.closed ? lines_said(s.count) + " hidden" : std::string{}, .expanded = !s.closed},
            .bounds = {at.origin, Size{Width{text_w_}, at.extent.h}}};
}

std::vector<ui::AccessPart> View::access_parts() {
    std::vector<ui::AccessPart> out;
    for (std::size_t i = first_drawn_; i <= last_drawn_ && i < doc_.size(); ++i) {
        if (const Fold* f = fold_row(doc_, i)) {
            const Point at{X{options_.padding + gutter_}, Y{options_.padding + text_top(i) - phantom_line_h() - scroll.raw()}};
            out.push_back({.info = {.role = ui::Role::Button, .name = f->label.empty() ? lines_said(f->count) : f->label,
                                    .value = lines_said(f->count) + " hidden", .expanded = false},
                           .bounds = {at, Size{Width{text_w_}, Height{phantom_line_h()}}}});
        }
        if (doc_.fold_at(i)) continue;
        if (const Section* s = doc_.section_at(i)) out.push_back(section_part(*s));
        add_span_parts(out, i);
    }
    return out;
}

Position View::step_lines(Position from, int lines, float x) {
    std::size_t block = from.block;
    std::size_t k = line_of(layout(block), shown_byte(from));
    for (; lines > 0; --lines) {
        const auto& lines_here = layout(block).lines;
        if (k + 1 < lines_here.size() && lines_here[k + 1].cell == lines_here[k].cell) ++k;
        else if (const auto next = doc_.shown_after(block)) { block = *next; k = line_at(layout(block), x, 0.f, 0.5f * style_.size); }
        else return {block, doc_[block].text.size()};
    }
    for (; lines < 0; ++lines) {
        const auto& lines_here = layout(block).lines;
        if (k > 0 && lines_here[k - 1].cell == lines_here[k].cell) --k;
        else if (const auto before = doc_.shown_before(block)) { block = *before; k = line_at(layout(block), x, past_the_end, 0.5f * style_.size); }
        else return {0, 0};
    }
    const BlockLayout& l = layout(block);
    return {block, document_byte(block, text::byte_at(shown_block(block, l), l.lines[k], x, style_))};
}

Range View::visual_line(Position p) {
    const BlockLayout& l = layout(p.block);
    const std::size_t k = line_of(l, shown_byte(p));
    const Line& line = l.lines[k];
    std::size_t end = line.end;
    const std::string& text = shown_block(p.block, l).text;
    if (k + 1 < l.lines.size() && end > line.begin && ui::is_wrap_space(text[end - 1])) --end;   // before the hanging space
    return {{p.block, document_byte(p.block, line.begin)}, {p.block, document_byte(p.block, end)}};
}

// Each block a strip: its words as bars (runs of non-spaces) in the color of the span they are in.
// The band behind marks the blocks drawn. Blocks are highlighted from the states the view keeps.
void View::draw_minimap(render::DrawList& dl, const ui::Theme& theme) {
    const std::size_t n = doc_.size();
    const float top = options_.padding;
    minimap_rows_ = std::max<std::size_t>(1, static_cast<std::size_t>(viewport_h.raw() / minimap_line));
    const float most = std::max(0.f, content_h.raw() - viewport_h.raw());
    const float along = most > 0.f ? std::clamp(scroll.raw() / most, 0.f, 1.f) : 0.f;
    minimap_first_ = n > minimap_rows_ ? static_cast<std::size_t>(std::lround(along * static_cast<float>(n - minimap_rows_))) : 0;
    const float right = minimap_left_ + minimap_width - minimap_margin;
    if (last_drawn_ >= first_drawn_ && last_drawn_ + 1 > minimap_first_) {
        const float a = static_cast<float>(first_drawn_ > minimap_first_ ? first_drawn_ - minimap_first_ : 0);
        const float z = static_cast<float>(last_drawn_ + 1 - minimap_first_);
        band_top_ = top + a * minimap_line;
        band_h_ = (z - a) * minimap_line;
        dl.filled_rect(Rect{Point{X{minimap_left_}, Y{band_top_}}, Size{Width{right - minimap_left_}, Height{band_h_}}},
                       theme.scrollbar_thumb);
    }
    const render::Color plain = minimap_tint(theme.text_muted);
    constexpr auto starts = static_cast<std::size_t>(4.f * minimap_width / minimap_char);   // bytes that fit: at most four a character
    for (std::size_t k = minimap_first_; k < n && k < minimap_first_ + minimap_rows_; ++k) {
        const Block& b = doc_[k];
        auto colors = colours(k, highlighter_, highlighter_ ? state_before(k) : 0, starts);
        std::ranges::copy_if(b.spans, std::back_inserter(colors), [&](const Span& s) { return s.begin < starts; });
        const auto color_at = [&](std::size_t byte) {
            std::optional<render::Color> c;
            for (const Span& s : colors)
                if (s.begin <= byte && byte < s.end)
                    if (auto sc = minimap_color(s.style, theme)) c = minimap_tint(*sc);
            return c.value_or(plain);
        };
        const float y = top + static_cast<float>(k - minimap_first_) * minimap_line;
        float col = 0.f;
        for (std::size_t i = 0; i < b.text.size() && minimap_left_ + col < right;) {
            if (b.text[i] == ' ' || b.text[i] == '\t') { col += b.text[i] == '\t' ? static_cast<float>(doc_.indent().width) : 1.f; ++i; continue; }
            const render::Color c = color_at(i);
            const float start = col;
            while (i < b.text.size() && b.text[i] != ' ' && b.text[i] != '\t' && color_at(i) == c) {
                if ((static_cast<unsigned char>(b.text[i]) & 0xC0) != 0x80) col += minimap_char;   // one per character
                ++i;
            }
            const float w = std::min(col, right - minimap_left_) - start;
            if (w > 0.f)
                dl.filled_rect(Rect{Point{X{minimap_left_ + start}, Y{y}}, Size{Width{w}, Height{minimap_line - 0.5f}}}, c);
        }
    }
}

void View::minimap_scroll(Point p) {
    if (doc_.size() == 0) return;
    const float row = std::max(0.f, (p.y.raw() - options_.padding) / minimap_line);
    const std::size_t block = std::min(doc_.size() - 1, minimap_first_ + static_cast<std::size_t>(row));
    const float most = std::max(0.f, content_h.raw() - viewport_h.raw());
    scroll = DY{std::clamp(block_top(block) - viewport_h.raw() / 2.f, 0.f, most)};
}

void View::minimap_press(Point p) {
    const float y = p.y.raw();
    if (y >= band_top_ && y < band_top_ + band_h_) {
        grab_ = y - band_top_;
        return;
    }
    minimap_scroll(p);   // outside the band: there first, then held by its middle
    grab_ = band_h_ / 2.f;
}

void View::minimap_drag(Point p) {
    const float top = p.y.raw() - grab_ - options_.padding;   // where the band's top is to go
    const float most = std::max(0.f, content_h.raw() - viewport_h.raw());
    const std::size_t n = doc_.size();
    if (n > minimap_rows_) {   // the minimap scrolls too: the band's travel is the whole file
        const float travel = std::max(1.f, static_cast<float>(minimap_rows_) * minimap_line - band_h_);
        scroll = DY{std::clamp(top / travel, 0.f, 1.f) * most};
        return;
    }
    const float line = std::max(0.f, top / minimap_line);   // line for line
    const std::size_t k = std::min(n - 1, static_cast<std::size_t>(line));
    const float frac = line - static_cast<float>(k);
    const float within = (k + 1 < n ? block_top(k + 1) : content_h.raw()) - block_top(k);
    scroll = DY{std::clamp(block_top(k) + frac * within, 0.f, most)};
}

bool View::highlight_ahead(std::size_t lines) {
    if (!highlighter_ || valid_ >= ends_.size()) return false;
    state_before(std::min(valid_ + lines, ends_.size()));
    return valid_ < ends_.size();
}

// The lines have other heights: the first one in sight stays the first.
void View::keep_first_line(std::size_t block, float above) {
    const bool moved_by_hand = scroll.raw() != drawn_scroll_;
    if (scroll.raw() > 0.f) scroll = DY{std::min(block_top(block) + above, block_top(std::min(block + 1, doc_.size())))};
    if (!moved_by_hand) drawn_scroll_ = scroll.raw();
    clamp_sideways();
}

void View::scroll_sideways(float dx) {
    scroll_x = DX{scroll_x.raw() + dx};
    clamp_sideways();
}

void View::clamp_sideways() {
    const float most = style_.wrap ? 0.f : std::max(0.f, widest_ - text_w_);
    scroll_x = DX{std::clamp(scroll_x.raw(), 0.f, most)};
}

void View::reveal(Position p) {
    doc_.open_fold(p.block);
    if (viewport_h.raw() <= 0.f) {   // not drawn yet: the first draw brings it into sight
        reveal_at_draw_ = Pending{p};
        return;
    }
    const BlockLayout& l = layout(p.block);
    const std::size_t byte = shown_byte(p);
    const Line& line = l.lines[line_of(l, byte)];
    if (!style_.wrap) {
        const float x = l.indent + text::x_of(shown_block(p.block, l), line, byte, style_);
        if (x < scroll_x.raw()) scroll_x = DX{x};
        else if (x + 2.f > scroll_x.raw() + text_w_) scroll_x = DX{x + 2.f - text_w_};
    }
    const float top = text_top(p.block) + line.y;
    const bool first_line = &line == &l.lines.front();
    const float room = room_of_heads(p.block);
    if (top < scroll.raw() + room) scroll = DY{std::max(0.f, (first_line ? block_top(p.block) : top) - room)};
    else if (top + line.height > scroll.raw() + viewport_h.raw()) scroll = DY{top + line.height - viewport_h.raw()};
}

// What the user looks at, the line where a program is paused, else the caret's, when a view `was` tall showed it and
// its new height does not.
std::optional<View::Pending> View::lost_below(Height was) {
    const auto paused = doc_.paused_line();
    if (options_.follow_tail || (!paused && !marks)) return std::nullopt;
    const Position at = paused ? Position{*paused, 0} : marks->caret;
    if (at.block >= doc_.size() || doc_.fold_at(at.block)) return std::nullopt;
    const BlockLayout& l = layout(at.block);
    const Line& line = l.lines[line_of(l, shown_byte(at))];
    const float top = text_top(at.block) + line.y - scroll.raw(), bottom = top + line.height;
    return top >= 0.f && bottom <= was.raw() && bottom > viewport_h.raw() ? std::optional{Pending{at}} : std::nullopt;
}

void View::centre(Position p) {
    const BlockLayout& l = layout(p.block);
    const Line& line = l.lines[line_of(l, shown_byte(p))];
    const float middle = text_top(p.block) + line.y + line.height / 2.f;
    const float half = viewport_h.raw() / 2.f;
    if (std::abs(middle - scroll.raw() - half) > half / 2.f) scroll = DY{std::max(0.f, middle - half)};
}

void View::reveal_centred(Position p) {
    const auto before = scroll;
    reveal(p);
    if (reveal_at_draw_) reveal_at_draw_->centred = true;
    else if (scroll != before) centre(p);
}

void View::show_jump(Position p) {
    doc_.open_fold(p.block);
    glow_ = Glow{p.block};
    if (viewport_h.raw() <= 0.f) reveal_at_draw_ = Pending{p, true};
    else centre(p);
}

void View::age_glow() {
    if (!glow_) return;
    const auto now = std::chrono::steady_clock::now();
    if (!glow_->since) glow_->since = now;
    glow_->strength = jump_glow(now - *glow_->since);
    if (glow_->strength <= 0.f) glow_.reset();
}

float jump_glow(std::chrono::steady_clock::duration since) {
    using seconds = std::chrono::duration<float>;
    constexpr float hold = 0.35f, fade = 0.75f;
    return std::clamp(1.f - (seconds(since).count() - hold) / fade, 0.f, 1.f);
}

void View::draw_caret(render::DrawList& dl, Rect at, Position p, const ui::Theme& theme) {
    const CaretShape shape = doc_.caret_shape();
    if (shape == CaretShape::bar || composed(p.block))
        return dl.filled_rect(Rect{at.origin, Size{Width{2.f}, at.extent.h}}, theme.cursor);
    const BlockLayout& l = layout(p.block);
    const std::size_t byte = shown_byte(p, true);   // over the character itself, not a hint before it
    const Line& line = l.lines[line_of(l, byte)];
    const std::string& text = shown_block(p.block, l).text;
    at.origin.x = rect_of(p.block, byte).origin.x;
    const auto run = std::ranges::find_if(line.runs, [&](const Run& r) { return r.begin <= byte && byte < r.end; });
    const bool on_text = run != line.runs.end() && !run->tab && !run->image;
    const std::string under = on_text ? text.substr(byte, core::utf8::next(text, byte) - byte) : std::string{" "};
    const float text_size = on_text ? run->look.size : style_.size;
    const render::FontStyle font = on_text ? run->look.font : render::FontStyle{style_.family};
    const Width width{ui::text_width(style_.measurer, under, text_size, font)};
    if (shape == CaretShape::underline) {
        const Point foot{at.origin.x, at.origin.y + DY{at.extent.h.raw() - 2.f}};
        return dl.filled_rect(Rect{foot, Size{width, Height{2.f}}}, theme.cursor);
    }
    dl.filled_rect(Rect{at.origin, Size{width, at.extent.h}}, theme.cursor);
    const float lower = at.extent.h.raw() - line.below - ui::line_height(style_.measurer, text_size, font);   // as draw_block: bottoms aligned
    if (on_text) dl.text(under, Point{at.origin.x, at.origin.y + DY{lower}}, text_size, theme.surface, 0.f, render::TextAnchor::TopLeft, font);
}

std::pair<std::size_t, std::size_t> View::visible_lines() const {
    const float bottom = scroll.raw() + viewport_h.raw() - options_.padding;
    const float top = scroll.raw() + static_cast<float>(heads_to_keep().size()) * phantom_line_h();
    std::size_t first = std::min(block_at(top), doc_.size() - 1);
    if (block_top(first) < top - 0.5f && first + 1 < doc_.size()) ++first;
    std::size_t last = std::max(first, std::min(block_at(bottom), doc_.size() - 1));
    if (last > first && block_top(last + 1) > bottom + 0.5f) --last;
    return {first, last - first + 1};
}

void View::place_line(std::size_t block, LinePlace place) {
    const float top = block_top(block), bottom = block_top(block + 1);
    const float room = viewport_h.raw() - 2.f * options_.padding;
    const float to = place == LinePlace::top ? top - room_of_heads(block) : place == LinePlace::bottom ? bottom - room : (top + bottom - room) / 2.f;
    scroll = DY{std::max(0.f, to)};
}

float View::height_of_rows(int n, const ui::Theme& theme) const {
    const float gap = options_.family == render::FontRole::Ui ? paragraph_gap * options_.size : 0.f;
    const float line = ui::line_height(theme.measurer, options_.size, options_.family) + gap;
    return static_cast<float>(n) * line + 2.f * options_.padding;
}

float View::ask_whole_height() { return *(asked_height_ = total_height() + 2.f * options_.padding); }

bool View::whole_height_changed() const { return asked_height_ && *asked_height_ != total_height() + 2.f * options_.padding; }

double View::line_at_top() {
    const std::size_t i = block_at(scroll.raw());
    if (i >= doc_.size()) return static_cast<double>(doc_.size());
    const float h = block_top(i + 1) - block_top(i);
    const float into = scroll.raw() - block_top(i);
    return static_cast<double>(i) + (h > 0.f ? std::clamp(into / h, 0.f, 1.f) : 0.f);
}

void View::scroll_to_line(double line) {
    line = std::clamp(line, 0.0, static_cast<double>(doc_.size()));
    const auto i = static_cast<std::size_t>(line);
    if (i >= doc_.size()) {
        scroll = DY{total_height()};   // the draw holds it at the end
        return;
    }
    scroll = DY{block_top(i) + static_cast<float>(line - static_cast<double>(i)) * (block_top(i + 1) - block_top(i))};
}

double preview_line(const Document& preview, double line) {
    std::vector<std::pair<std::size_t, int>> made;   // block, its source line
    for (std::size_t i = 0; i < preview.size(); ++i)
        if (preview[i].source_line >= 0) made.emplace_back(i, preview[i].source_line);
    if (made.empty()) return line;
    auto after = std::ranges::upper_bound(made, line, {}, [](const auto& m) { return static_cast<double>(m.second); });
    if (after == made.begin()) return static_cast<double>(made.front().first);
    auto [block, first] = *std::prev(after);
    const double next = after == made.end() ? first + 1 : after->second;
    const double into = next > first ? (line - first) / (next - first) : 0.0;
    return static_cast<double>(block) + std::clamp(into, 0.0, 1.0);
}

} // namespace prism::text
