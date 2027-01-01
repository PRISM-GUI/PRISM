#pragma once

#include <prism/core/connection.hpp>
#include <prism/core/field.hpp>
#include <prism/core/sum_tree.hpp>
#include <prism/core/types.hpp>
#include <prism/core/visibility.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/text/document.hpp>
#include <prism/text/highlight.hpp>
#include <prism/text/layout.hpp>
#include <prism/ui/access.hpp>
#include <prism/ui/context.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// A document drawn into a rectangle (doc/design/text-stack.md): only the blocks in sight are laid
// out, each once per version, and a height map (a SumTree of block heights, estimated until a block
// is laid out) finds the block at any scroll offset in O(log n). What `vb.text_view(doc)` shows.
namespace prism::text {

struct ViewOptions {
    float size = 14.f;
    render::FontRole family = render::FontRole::Ui;   // Ui: prose with spaced paragraphs. Mono: code
    bool wrap = true;
    float padding = 8.f;
    const Highlighter* highlighter = nullptr;   // code: its colors (text/highlight.hpp)
    bool line_numbers = false;                  // a gutter numbering the blocks
    bool current_line = false;                  // the caret's line shaded
    bool minimap = false;                       // the whole document shrunk in a column on the right
    std::string placeholder{};                  // shown, muted, while the document is empty
    bool tinted = false;                        // on the theme's code background: set apart from the page around it
    bool follow_tail = false;                   // a log: lines appended while at the bottom keep it there
};

// Another peer's caret and selection in a shared text (crdt::Presence fills these).
struct PeerMark {
    Range selection;   // begin is the peer's anchor, end its caret: backwards when begin > end
    render::Color color;
    std::string name;
    bool operator==(const PeerMark&) const = default;
};

// A word of a phantom header under a point: the header's tag, the word's index in its rows and its text.
struct PhantomHit {
    std::int64_t tag;
    std::size_t word;
    std::string text;
};

// How strongly the line of a jump is lit, 1 to 0, this long after it was first drawn.
[[nodiscard]] float jump_glow(std::chrono::steady_clock::duration since);

class PRISM_SHARED_TYPE View {
public:
    PRISM_SHARED_TYPE_TAG
    explicit View(Document& doc, ViewOptions options = {});
    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // Draws what is in sight at the scroll offset into a `size` rectangle at (0, 0).
    void draw(render::DrawList& dl, core::Size size, const ui::Theme& theme);
    void draw(render::DrawList&, core::Size, const ui::Theme&&) = delete;   // the view lays lines out with it later

    // The scroll state, in the shape the widget tree scrolls by (app/widget_tree_layout.hpp).
    core::DY scroll{0};
    core::Height viewport_h{0};
    core::Height content_h{0};
    std::uint8_t show_ticks = 0;
    // Sideways, without wrapping: how far the text is scrolled left, within the widest line laid
    // out so far. The gutter does not move.
    core::DX scroll_x{0};
    void scroll_sideways(float dx);

    // The minimap: each block a strip 2 px tall, its words bars in their colors, a band over what is
    // in sight. On a document taller than the column it scrolls along with the view.
    void show_minimap(bool on) { options_.minimap = on; }
    void tint(bool on) { options_.tinted = on; }
    void number_lines(bool on) { options_.line_numbers = on; }
    [[nodiscard]] float minimap_left() const { return minimap_left_; }
    [[nodiscard]] std::size_t minimap_first() const { return minimap_first_; }   // the block at its top
    [[nodiscard]] std::size_t minimap_rows() const { return minimap_rows_; }
    [[nodiscard]] bool in_minimap(core::Point p) const { return options_.minimap && p.x.raw() >= minimap_left_; }
    void minimap_scroll(core::Point p);              // the block under p into the middle of the view
    [[nodiscard]] float minimap_band_top() const { return band_top_; }
    // A press grabs the band where it is pressed (or, outside it, jumps there first); a drag then
    // moves it with the pointer: line for line while the whole file fits in the minimap, across
    // the whole file otherwise (as a scrollbar's thumb).
    void minimap_press(core::Point p);
    void minimap_drag(core::Point p);
    static render::Color minimap_tint(render::Color c) { return render::Color::rgba(c.r, c.g, c.b, 150); }

    // Brings up to `lines` more blocks' highlighting states up to date, past what is in sight:
    // what a view does between frames, so a jump far down does not wait for every line above.
    // Returns whether any are left.
    bool highlight_ahead(std::size_t lines);

    // The rules this view highlights by: the document's language when it has one (set_language),
    // the options' otherwise.
    [[nodiscard]] const Highlighter* highlighter() const { return highlighter_; }

    // What an editor shows over the text: the caret, and the selection between it and the anchor.
    struct Marks {
        Position caret;
        Position anchor;
        std::vector<Range> highlights{};   // drawn behind the text: matching brackets, search hits; sorted by
                                           // where they begin, each within one block (Editor keeps them so)
        std::string preedit{};             // an input method's composition, not yet text
        std::size_t preedit_caret = 0;     // the input method's caret in it, in bytes
        std::string suggestion{};          // greyed after the caret (Document::suggest)
        std::vector<Range> others{};       // more carets, each {anchor, caret}
        bool caret_shown = true;           // false on a page to read: only what is selected shows
    };
    std::optional<Marks> marks;
    // The web address Ctrl+click would open, under the pointer: underlined while Ctrl is held.
    std::optional<Range> underlined;
    // Ranges the app highlights, shown focused or not: a SQL error's token, search matches.
    const core::Field<std::vector<Range>>* decorations = nullptr;

    // Another peer's presence, drawn over the text: its selection tinted, its caret a 2 px bar in
    // its colour with its name on a flag above, white or black by contrast. Read-only: an editor's
    // own caret and selection are `marks`, and an editor shows these whether it is focused or not.
    const core::Field<std::vector<PeerMark>>* peers = nullptr;

    // Geometry, in the view's coordinates ((0, 0) is its corner). Each lays out what it needs.
    [[nodiscard]] Position hit(core::Point p);                      // the position nearest a point
    [[nodiscard]] float gutter_width() const { return gutter_; }   // 0 without line numbers
    [[nodiscard]] bool in_gutter(core::Point p) const { return gutter_ > 0.f && p.x.raw() < options_.padding + gutter_; }
    // Of the gutter, the column of Document::set_margin_texts; and the text of the line under p there, when it has one.
    [[nodiscard]] bool in_margin(core::Point p) const { return in_gutter(p) && p.x.raw() < options_.padding + margin_; }
    [[nodiscard]] const MarginText* margin_text_under(core::Point p);
    // What the pointer resting on block i's margin text shows: its tooltip, or a text that is cut in full.
    [[nodiscard]] std::string margin_tip(std::size_t i) const;
    [[nodiscard]] bool below_text(core::Point p) const { return p.y.raw() - options_.padding + scroll.raw() >= content_h.raw(); }
    [[nodiscard]] core::Rect caret_rect(Position p);
    // For a view as tall as its text: the height to give it, and whether it is another one since asked.
    float ask_whole_height();
    [[nodiscard]] bool whole_height_changed() const;
    // For assistive technologies: the links and pictures of the lines last drawn, the lines that open and close
    // (sections), and what stands for hidden ones (folds).
    [[nodiscard]] std::vector<ui::AccessPart> access_parts();
    // The header word under p, when p is on a phantom header row (Document::set_phantom_lines).
    [[nodiscard]] std::optional<PhantomHit> phantom_at(core::Point p);
    // Whether the character at p is in a comment or a string, as the language colours them.
    [[nodiscard]] bool in_comment_or_string(Position p);
    // Whether a comment or a string (or another of the language's multi-line parts) runs from the block before into block i.
    [[nodiscard]] bool continues(std::size_t i) { return state_before(i) != 0; }
    // The fold whose row is under p (Document::set_folds): its first block.
    [[nodiscard]] std::optional<std::size_t> fold_row_at(core::Point p) const;
    // The first line of the section (Document::set_sections) that a press at p opens or closes: on its
    // triangle, or on what stands for its lines; without a gutter, anywhere on that line.
    [[nodiscard]] std::optional<std::size_t> section_under(core::Point p);

    // The heads kept at the top at the last draw (Document::set_kept_heads), one row each.
    [[nodiscard]] const std::vector<std::size_t>& kept_heads() const { return kept_; }
    // Where a point on one of them is on its own line, scrolled away above; any other point as it is.
    [[nodiscard]] core::Point on_its_line(core::Point p) const;
    [[nodiscard]] Position step_lines(Position from, int lines, float x);   // up or down, at x
    [[nodiscard]] float caret_x(Position p);                        // from the text's left edge
    [[nodiscard]] Range visual_line(Position p);                    // the wrapped line holding p
    void reveal(Position p);                                        // scrolls p into sight
    void reveal_centred(Position p);                                // the same, but a line out of sight lands in the middle
    // Brings p's line to the middle, unless it is in the middle half already, and lights it.
    void show_jump(Position p);
    [[nodiscard]] bool glowing() const { return glow_.has_value(); }   // draw again soon: the light fades
    // When a picture that moves, among those just drawn, shows its next one.
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> moves_at() const { return moves_at_; }
    // The scroll as a line: the block at the view's top and how far into it (12.5: halfway down
    // block 12), and back. What a preview following an editor goes by (preview_line).
    [[nodiscard]] float height_of_rows(int n, const ui::Theme& theme) const;   // of n lines, nothing left to scroll
    [[nodiscard]] double line_at_top();
    void scroll_to_line(double line);
    [[nodiscard]] std::pair<std::size_t, std::size_t> visible_lines() const;   // those wholly in sight, not under a kept head: the first, how many
    void place_line(std::size_t block, LinePlace place);

    [[nodiscard]] Document& document() { return doc_; }
    [[nodiscard]] const ViewOptions& options() const { return options_; }
    [[nodiscard]] std::size_t first_drawn() const { return first_drawn_; }
    [[nodiscard]] std::size_t last_drawn() const { return last_drawn_; }
    [[nodiscard]] std::size_t laid_out() const { return cache_.size(); }      // blocks in the cache
    [[nodiscard]] std::uint64_t layouts_made() const { return layouts_made_; }  // ever, for tests

private:
    void add_span_parts(std::vector<ui::AccessPart>& out, std::size_t block);
    [[nodiscard]] ui::AccessPart section_part(const Section& s);
    struct Heights {
        std::size_t count = 0;
        float height = 0.f;
        friend Heights operator+(Heights a, Heights b) { return {a.count + b.count, a.height + b.height}; }
    };
    struct HeightOf {
        Heights operator()(float h) const { return {1, h}; }
    };
    // A layout depends on the block, on the state its highlighting starts in and on its inlay hints.
    struct Key {
        std::uint64_t version;
        Highlighter::State before;
        std::uint64_t hints = 0;   // Document::overlay_version
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const { return std::hash<std::uint64_t>{}((k.version * 31 + k.before) * 31 + k.hints); }
    };
    // An input method's composition, or a suggestion, shown in the caret's block, which is laid out again with it.
    struct Composed {
        std::size_t block = 0, at = 0;
        std::uint64_t version = 0;   // the document's block it was made from
        std::string text{};          // on the block's own line
        bool suggested = false;
        BlockLayout layout{};
    };
    std::optional<Composed> composed_;
    void compose();
    void add_rows(BlockLayout& l, std::string_view text) const;
    const Composed* composed(std::size_t i) const {
        const bool stands = composed_ && composed_->block == i && i < doc_.size() && composed_->version == doc_[i].version
                            && (!composed_->suggested || (marks && !marks->suggestion.empty()));
        return stands ? &*composed_ : nullptr;
    }
    // What is shown within a block's text and is not part of it, in order: the inlay hints and the composition.
    struct Insertion {
        std::size_t at;
        std::string_view text;
        Style style;
    };
    std::vector<Insertion> insertions(std::size_t i) const;
    // Of the language, then of Document::semantic_spans, which win.
    // Of block i's first `most` bytes.
    std::vector<Span> colours(std::size_t i, const Highlighter* language, Highlighter::State before,
                              std::size_t most = std::string::npos) const;
    BlockLayout layout_with(const Block& b, std::vector<Span> colors, const std::vector<Insertion>& inserted) const;
    // Block i as laid out and drawn, and its bytes to and from the document's. `begins`: the byte starts a range or is the
    // character's own, so it is after what is inserted there; a caret is before.
    const Block& shown_block(std::size_t i, const BlockLayout& l) const { return l.shown ? *l.shown : doc_[i]; }
    std::size_t shown_byte(Position p, bool begins = false) const;
    std::size_t document_byte(std::size_t i, std::size_t shown) const;
    core::Rect rect_of(std::size_t block, std::size_t shown);
    static constexpr Highlighter::State unknown = ~Highlighter::State{0};

    Document& doc_;
    ViewOptions options_;
    const Highlighter* highlighter_ = nullptr;
    LayoutStyle style_{};        // what the cache and the estimates were made with
    unsigned theme_taken_ = 0;   // of style_.theme: the tree writes a new one at the same address
    core::SumTree<float, Heights, HeightOf> heights_;
    std::unordered_map<Key, BlockLayout, KeyHash> cache_;
    // Highlighting: each block's end state, right for blocks before valid_. Past an edit (blocks
    // before edit_end_), a block ending as it did before means every later one does too.
    std::vector<Highlighter::State> ends_;
    std::size_t valid_ = 0;
    std::size_t edit_end_ = 0;
    float digit_ = 0.f;
    float gutter_ = 0.f;
    float margin_ = 0.f;      // of the gutter, the column of margin texts
    float triangles_ = 0.f;   // of the gutter, the column of the sections' triangles
    float widest_ = 0.f;   // the widest line laid out (no wrapping): how far scroll_x goes
    float minimap_left_ = 0.f;
    std::size_t minimap_first_ = 0, minimap_rows_ = 0;
    float band_top_ = 0.f, band_h_ = 0.f;   // the band over what is in sight, at the last draw
    float grab_ = 0.f;                      // where in the band the pointer holds it
    std::size_t last_drawn_ = 0;
    float text_w_ = 0.f;   // the text's column at the last draw
    std::size_t first_drawn_ = 0;
    std::vector<std::size_t> kept_;
    struct Pending {
        Position at;
        bool centred = false;
    };
    std::optional<Pending> reveal_at_draw_;   // asked before the view had a size
    std::optional<Pending> revealed_;   // at the last draw, whose height was revealed_h_
    core::Height revealed_h_{0};
    std::optional<Pending> lost_below(core::Height was);
    struct Glow {
        std::size_t block;
        std::optional<std::chrono::steady_clock::time_point> since{};   // its first draw
        float strength = 1.f;
    };
    std::optional<Glow> glow_;
    std::shared_ptr<const render::Image> play(render::MovingPicture& picture) const;
    mutable std::optional<std::chrono::steady_clock::time_point> moves_at_;   // set by the drawing, which changes nothing else
    struct Quoted {
        Key key;
        std::vector<Word> ranges;
    };
    std::optional<Quoted> quoted_;   // the last block in_comment_or_string looked at
    void centre(Position p);
    void draw_caret(render::DrawList& dl, core::Rect at, Position p, const ui::Theme& theme);
    void age_glow();
    // follow_tail: the bottom was in sight at the last draw (drawn_scroll_), or an append wants it.
    // Unmoved since, the next draw measures the last screenful and pins it to the bottom: wrapped
    // blocks are taller than their estimates, and a resize re-estimates them all.
    bool at_bottom_ = false;
    bool pin_ = false;
    std::optional<float> asked_height_;   // ask_whole_height's last
    float drawn_scroll_ = -1.f;
    std::uint64_t layouts_made_ = 0;
    core::Connection follow_;
    core::Connection language_;
    core::Connection folds_;
    bool folded_ = false;   // heights_ holds the 0 of a fold
    core::Connection paused_;
    core::Connection definitions_;   // highlighters_changed: a definition may have arrived for this language

    const Highlighter* resolve_highlighter() const;
    void follow_language();

    float estimate(const Block& b) const;
    void reset_heights();
    void follow(const Change& c);
    struct Removed {
        std::size_t count = 0;
        float top = 0.f, bottom = 0.f;   // the removed blocks' extent, in content coordinates
    };
    struct Tail {
        Removed removed{};
        bool at_end = false;
    };
    void pin_to_bottom();
    Tail tail_before(const Change& c) const;   // what follow_tail needs, read before the heights change
    float tail_scroll(const Removed& r, float inserted_h, bool at_end) const;
    const BlockLayout& layout(std::size_t i);
    BlockLayout& laid_out_alone(std::size_t i);   // block i's layout as made, in the cache, not placed in its bubble
    // The blocks of block i's bubble, first and last; i's widest of them, and where it is placed by it.
    [[nodiscard]] std::pair<std::size_t, std::size_t> bubble_of(std::size_t i);
    std::size_t bubble_start(std::size_t i);
    // Of the bubble last looked at: its first block, and the last one known to be of it. Until the document changes.
    std::optional<std::pair<std::size_t, std::size_t>> bubble_known_;
    void place_bubble(std::size_t i, BlockLayout& l);
    [[nodiscard]] std::pair<float, float> box_across(std::size_t i, const BlockLayout& l, float width) const;
    void draw_table_lines(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float left, float width, float text_x,
                          const ui::Theme& theme) const;
    void draw_box(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float left, float width,
                  const ui::Theme& theme) const;
    void draw_time(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float left, float width,
                   const ui::Theme& theme) const;
    Highlighter::State state_before(std::size_t i);
    void follow_states(const Change& c);
    // A page's code (BlockKind::code, its language in `info`), coloured without a highlighter for the whole
    // document: the lines of the last block looked at, and the state each ends in.
    struct CodeLines {
        std::size_t first = 0;
        const Highlighter* language = nullptr;
        std::vector<Highlighter::State> ends;
    };
    std::optional<CodeLines> code_;
    // How line i is coloured and the state it starts in; no highlighter for what is no code.
    std::pair<const Highlighter*, Highlighter::State> coloured_by(std::size_t i);
    float text_left(const BlockLayout& l) const {
        return options_.padding + gutter_ + l.indent - (style_.wrap ? 0.f : scroll_x.raw());
    }
    // Whether a line shows, of a block drawn at `top`; one more on each side counts, for what reaches over a line's edge.
    bool in_sight(const Line& line, float top) const {
        const float y = top + line.y;
        return y + 2.f * line.height >= 0.f && y - line.height <= viewport_h.raw() + 2.f * options_.padding;
    }
    void clamp_sideways();
    void keep_first_line(std::size_t block, float above);
    void draw_minimap(render::DrawList& dl, const ui::Theme& theme);
    std::vector<std::size_t> heads_to_keep() const;
    float room_of_heads(std::size_t block) const;   // what those over it cover, once it is at the top
    std::size_t most_heads() const;
    void draw_kept_heads(render::DrawList& dl, float width, const ui::Theme& theme);
    // In content coordinates: where block i's phantom rows begin (its text follows them); block_top
    // of the block count is where the phantom rows after the last block begin.
    float block_top(std::size_t i) const;
    float text_top(std::size_t i) const;
    float total_height() const;
    std::size_t block_at(float y) const;   // the block whose rows (phantoms included) hold y
    float phantom_line_h() const;
    float shown_height(std::size_t i) const;   // before it is laid out; 0 in a fold
    void follow_folds();
    void draw_fold(render::DrawList& dl, const Fold& f, float top, float width, const ui::Theme& theme, float dx) const;
    [[nodiscard]] std::size_t indent_columns(std::size_t i) const;
    void draw_indent_guides(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme, float dx) const;
    void draw_spaces(render::DrawList& dl, const Block& b, const Run& r, float x, float middle, const ui::Theme& theme) const;
    void draw_changed_words(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme,
                            float dx) const;
    float phantom_left() const { return style_.wrap ? 0.f : -scroll_x.raw(); }   // phantom rows move with the text
    static constexpr float phantom_header_scale = 0.85f;   // header words: smaller than the text, so they read as a label
    float phantom_small() const { return phantom_header_scale * style_.size; }
    std::vector<float> header_starts(const PhantomLine& header) const;   // each word's left, in the row
    void draw_phantoms(render::DrawList& dl, std::size_t i, float top, float width, const ui::Theme& theme, float dx) const;
    void draw_phantom_row(render::DrawList& dl, const PhantomLine& p, std::size_t row, float y, float width,
                          const ui::Theme& theme) const;
    static std::size_t line_of(const BlockLayout& l, std::size_t byte);
    // dx: what to add to x inside a clip whose origin is not the view's (the text column's).
    void draw_block(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float width,
                    const ui::Theme& theme, float dx) const;
    void draw_number(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme) const;
    float margin_text_size() const { return 0.85f * style_.size; }
    // The margin texts of the blocks drawn, each once: beside its first line in sight.
    void draw_margin_texts(render::DrawList& dl, const std::vector<std::pair<std::size_t, float>>& drawn, const ui::Theme& theme);
    // A section's triangle: in its column of the gutter, else after its first line.
    void draw_triangle(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme) const;
    [[nodiscard]] float text_end(const BlockLayout& l) const;   // of its last line, from its left
    // The gutter's dot (a breakpoint, else a diagnostic) and the paused line's arrow.
    void draw_bookmark(render::DrawList& dl, const BlockLayout& l, float top, const ui::Theme& theme) const;
    void draw_gutter_marks(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme) const;
    // A note after the last row of its line, clipped at the text column's right edge.
    void draw_line_notes(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, float width,
                         const ui::Theme& theme, float dx) const;
    std::optional<render::Color> change_tint(std::size_t i, const ui::Theme& theme) const;
    void draw_line_changes(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const ui::Theme& theme) const;
    // A peer's caret and name flag, and the flag on its own (a caret at the view's top edge).
    void draw_peer(render::DrawList& dl, const PeerMark& mark);
    void draw_peer_name(render::DrawList& dl, const PeerMark& mark, const core::Rect& bar);
    template <typename F>
    void for_each_span(std::size_t i, const BlockLayout& l, float top, const Range& r, float dx, float newline, F&& fn) const;
    void draw_range(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, Range r,
                    render::Color color, bool with_newline, float dx) const;
    // A mark's underline under its range, and its dot in the gutter (draw_number).
    void draw_mark(render::DrawList& dl, std::size_t i, const BlockLayout& l, float top, const Range& r,
                   render::Color color, float dx) const;
};

// Where source line `line` (12.5: halfway down line 12) is in `preview`, a document made from
// that source (text::markdown): the block holding it and how far into it, by the blocks'
// source_line. A document with none is the source itself: the same line.
// simplify: scans the blocks at each call; fine for a page, an index for a huge document.
[[nodiscard]] double preview_line(const Document& preview, double line);

} // namespace prism::text
