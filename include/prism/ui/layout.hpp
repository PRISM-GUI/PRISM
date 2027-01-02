#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/frame.hpp>
#include <prism/render/scene_snapshot.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

#include <utility>
#include <vector>

namespace prism::ui {
using namespace prism::render;


namespace scrollbar {
    inline constexpr Width track_width{6.f};
    inline constexpr Width track_inset{8.f};
    inline constexpr Width strip{10.f};   // what ScrollBarPolicy::Always keeps free beside the content
    inline constexpr Height min_thumb_h{20.f};

    inline Height thumb_height(Height viewport_h, Height content_h) {
        return Height{std::max(min_thumb_h.raw(), viewport_h.raw() * (viewport_h.raw() / content_h.raw()))};
    }

    Rect thumb(Rect viewport, Height content_h, DY scroll_offset);

    // The thumb, drawn as an entry of the scroll view's own, right after its content: whatever
    // lies over the view (a side panel's card, a later layer) covers it, and is hit before it.
    // The entry is the track, under the view's id, so a press on it reaches the view.
    // scrollbar_geometry gets two entries: the thumb first (tests and callers read [0] as the
    // moving thumb), then the full-height track gutter, where a press starts a drag.
    // No-op when the content fits the viewport.
    // `clip`: what the scroll views around this one leave visible. The thumb and its track are
    // cut to it here (both are plain rectangles); a part outside is neither drawn nor grabbable.
    void emit_thumb(SceneSnapshot& snap, WidgetId id, Rect viewport,
                    Height content_h, DY scroll_offset, const Theme& theme,
                    std::optional<Rect> clip = std::nullopt);
}

namespace splitter {
    inline constexpr float thickness_px = 6.f;
    inline constexpr float min_pane_size_px = 24.f;
}

enum class LayoutAxis { Horizontal, Vertical };

struct SizeHint {
    float preferred = 0;
    float min = 0;
    float max = std::numeric_limits<float>::max();
    float cross = 0;
    bool expand = false;
    ExpandAxis expand_axis = ExpandAxis::None;
};

namespace layout_detail {
    // Made on first use, not as a global: a Theme allocates (its node families' names), and a
    // global initializer would run before main -- on a board, before the RAM the heap lives in
    // is up (the STM32F746 hard-faulted there).
    const Theme& layout_default_theme();
}

struct LayoutNode {
    WidgetId id = 0;
    SizeHint hint;
    // Width the content needs when laid out in a row (text plus padding); unset = derive it from
    // the draws, as before. Drawn size can't serve: widgets draw at their last allocation.
    std::optional<float> intrinsic_width;
    GivesWay gives_way = GivesWay::No;   // WidgetNode::gives_way
    bool as_tall_as_page = false;   // Kind::Tabs in what is sized to its content: its page's height, not what is left
    Rect allocated{Point{X{0}, Y{0}}, Size{Width{0}, Height{0}}};
    DrawList draws;
    DrawList overlay_draws;
    DrawList popup_draws;   // Kind::Table: the list of a choice cell, in the table's coordinates
    std::vector<LayoutNode> children;
    enum class Kind { Leaf, Row, Column, Spacer, Canvas, Scroll, VirtualList, Table, Tabs, Handle, Layers, Board, Flow } kind = Kind::Leaf;
    std::vector<Rect> layer_rects;   // Kind::Layers: where children after the first lie, in its coordinates
    LayersAt layers_at = LayersAt::places;   // Kind::Layers: what those say, or where they lie without them
    std::vector<Point> board_points;   // Kind::Board: where children after the first lie, in its coordinates
    BoardDraw board_under;   // Kind::Board: drawn above the first child, below the others
    BoardDraw board_over;    // Kind::Board: drawn above all its children
    float board_scale = 1.f;   // Kind::Board: its cards drawn and hit at this zoom, about its origin
    DY scroll_offset{0};        // only for Kind::Scroll and VirtualList
    ScrollBarPolicy scrollbar = ScrollBarPolicy::Auto;   // only for Kind::Scroll
    std::optional<float> max_height;   // Kind::Scroll: as tall as what it holds, up to this
    // Kind::Flow: the width it was given last time, which its lines, so its height, follow. 0: none
    // yet, one line.
    Width flow_width{0};
    Height scroll_content_h{0}; // total content height, for scrollbar rendering
    size_t vlist_visible_start = 0;  // first materialized item index (VirtualList only)
    Height vlist_item_height{0};     // uniform item height (VirtualList only)
    std::optional<size_t> fit_rows;  // VirtualList: as tall as its rows, up to this many, in a column
    DX table_scroll_x{0};
    size_t table_column_count = 0;
    Height table_header_h{0};
    std::vector<float> split_sizes;  // main-axis size per pane; meaningful only for Kind::Row/Column when split mode is engaged
    const Theme* theme = &layout_detail::layout_default_theme();
    float spacer_size = 0.f;   // Kind::Spacer: 0 stretches, more is a fixed gap
    // Kind::Row/Column: the gap left between two children, along the stack's own axis. It comes
    // from the theme; beside an explicit gap there is none (layout_detail::StackSpacing).
    float spacing = 0.f;
    // Kind::Column: a form -- its Row children's first cells (the labels) all take the widest
    // one's width, so the fields beside them start at the same x.
    bool form = false;
    std::optional<float> canvas_min_width;   // only meaningful for Kind::Canvas
    std::optional<float> canvas_min_height;  // Kind::Canvas and Kind::Board
    // Set by prism::app::widget_layout_detail::build_layout() for Leaf/Canvas/Handle nodes -- lets
    // layout_flatten() read/update that widget's snapshot-assembly cache directly,
    // without threading a WidgetId->WidgetNode* lookup through this free function.
    WidgetNode* widget = nullptr;
    // The widget node this one was built from, for every kind (containers too): the passes
    // after layout reach its state through it, not through an id lookup per node.
    WidgetNode* source = nullptr;
    std::optional<Framing> frame;   // Row/Column: drawn around the children, which it insets
    // Set once measured along this axis; a node kept from the last publish keeps it, so its
    // subtree is not measured again.
    std::optional<LayoutAxis> measured_axis;
    // Moved over whole from the last publish: nothing in it changed. Arranged at the same rect,
    // it comes out as it was, so it is not arranged again.
    bool kept = false;
};

void layout_measure(LayoutNode& node, LayoutAxis parent_axis);
void layout_arrange(LayoutNode& node, Rect available);

// What a node draws: its widget's own list, read in place, so building the layout tree each
// publish copies no draw commands; or the node's list, for a node built without a widget.
inline const DrawList& content_draws(const LayoutNode& node) {
    return node.widget ? node.widget->draws : node.draws;
}

namespace layout_detail {

inline ExpandAxis axis_flag(LayoutAxis a) {
    return a == LayoutAxis::Horizontal ? ExpandAxis::Horizontal : ExpandAxis::Vertical;
}

// Whether a measured child wants extra space along `axis`. ExpandAxis::None with expand set is
// the legacy "expand" (plots, canvases, lists): both axes.
bool expands_along(const SizeHint& h, LayoutAxis axis);

// A child with no size on the stack's axis (a closed popup's anchor) gets no spacing around it,
// or each popup listed in a column would open a gap.
inline bool takes_room(const LayoutNode& child) { return child.hint.expand || child.hint.preferred > 0.f; }

inline bool is_fixed_gap(const LayoutNode& child) { return child.kind == LayoutNode::Kind::Spacer && child.spacer_size > 0.f; }

// The room a stack leaves before each of its children, asked for in their order: the theme's
// spacing, except on either side of an explicit gap, which takes its place.
struct StackSpacing {
    float spacing;
    const LayoutNode* last = nullptr;   // the last child taking room

    float before(const LayoutNode& child) {
        if (!takes_room(child)) return 0.f;
        const auto* previous = std::exchange(last, &child);
        return previous && !is_fixed_gap(*previous) && !is_fixed_gap(child) ? spacing : 0.f;
    }
};

float stack_gaps(const LayoutNode& node);

// A form (a Column marked `form`): every Row child's first cell (the label) takes the widest
// one's natural width, so the fields beside them start at the same x. Re-measure each cell
// first: a row kept from the last publish is not measured again, and its cell's hint still
// holds that publish's widened width, so a label that got shorter would otherwise never shrink
// the cells. Then re-measure the rows, so their width hints follow the widened cells.
void equalize_form_cells(LayoutNode& node, LayoutAxis own_axis);

void measure_linear(LayoutNode& node, LayoutAxis own_axis, LayoutAxis parent_axis);

// A framed container needs its content's size plus the frame's insets, and the room a look reserves
// past them for chrome it draws over its content.
void add_frame_insets(LayoutNode& node, LayoutAxis parent_axis);

// The narrowest that what gives way is made for its neighbours.
inline constexpr float min_given_width = 64.f;

inline float can_lose(const LayoutNode& child, GivesWay how, float down_to = min_given_width) {
    return child.gives_way == how && !child.hint.expand ? std::max(0.f, child.hint.preferred - down_to) : 0.f;
}

// What does not fit in a row is taken from what gives way in it, so that its last button stays in
// sight: first from the texts that wrap, which lose nothing, then from what is cut. The widest give
// first: a short text beside a long one stays whole.
struct WidestGiven {
    float wraps = std::numeric_limits<float>::max(), cut = std::numeric_limits<float>::max();

    [[nodiscard]] float length(const LayoutNode& child) const {
        return child.hint.preferred - can_lose(child, GivesWay::Wraps, wraps) - can_lose(child, GivesWay::Cut, cut);
    }
};

// The width past which each child that gives way `how` is cut, for all to lose `missing`.
float widest_given(const LayoutNode& row, GivesWay how, float missing);

WidestGiven widest_given(const LayoutNode& row, Width available);

// The frame's drawing, and the area left inside it for the children.
Rect apply_frame(LayoutNode& node, Rect available);

void measure_scrollable(LayoutNode& node, LayoutAxis parent_axis);

// A flow's children side by side, onto a new line when the next one does not fit in `width`: calls
// place(child, x, y, w, h) for each, from its top left corner, and says how tall the lines are.
// simplify: a line's children keep their own heights, top-aligned; chips are all as tall. Centre
// them in their line when a flow holds widgets of different heights.
inline float flow_walk(auto& node, float width, auto&& place) {
    float x = 0, y = 0, line_h = 0;
    const float gap = node.spacing;
    for (auto& child : node.children) {
        const float w = std::min(child.hint.preferred, width), h = child.hint.cross;
        if (x > 0 && x + w > width) {
            x = 0;
            y += line_h + gap;
            line_h = 0;
        }
        place(child, x, y, w, h);
        x += w + gap;
        line_h = std::max(line_h, h);
    }
    return node.children.empty() ? 0.f : y + line_h;
}

// In a row, a flow is one line and takes the room left; in a column, as tall as its lines at the
// width it was last given, as wide as its widest child at least.
void measure_flow(LayoutNode& node, LayoutAxis parent_axis);

// Shared body of layout_arrange's Table/VirtualList branches: every child gets the
// full width and a uniform row height, stacked from first_row_top downward.
void arrange_uniform_rows(LayoutNode& node, Rect available, Height item_h, Y first_row_top);

} // namespace layout_detail

namespace layout_detail {
SizeHint said_size(const LayoutNode& node, LayoutAxis parent_axis);
void measure_node(LayoutNode& node, LayoutAxis parent_axis);
Rect layer_rect(const LayoutNode& node, std::size_t i, Rect area);
inline Size natural_size(const SizeHint& vertical);
inline Size free_room(Size area, Size s);
Rect card_rect(const LayoutNode& board, std::size_t i, Rect area);
}

// What a child measured down a column takes when not stretched: its width across, its height down.
inline Size layout_detail::natural_size(const SizeHint& vertical) {
    return {Width{vertical.cross}, Height{vertical.preferred}};
}

// A board's card i (its child i + 1) in the window: at its point, at its natural size, not clamped.


// What a layer of size `s` can move in.
inline Size layout_detail::free_room(Size area, Size s) {
    return {Width{std::max(0.f, area.w.raw() - s.w.raw())}, Height{std::max(0.f, area.h.raw() - s.h.raw())}};
}

// A layer's rect in the window: its place, kept inside the area (cut down if bigger).


void layout_measure(LayoutNode& node, LayoutAxis parent_axis);

// A canvas or a board: as large as said, else what it is given.




namespace layout_detail {

// A table: its header at the top, then a uniform row per child.
void arrange_table(LayoutNode& node, Rect available);

// A virtual list: uniform rows from the top, as tall as the first one when the node says none.
void arrange_vlist(LayoutNode& node, Rect available);

// A scroll view: the children stacked down, each as tall as it asked (an expanding one, as tall as
// the viewport); their total is what the thumb scrolls.
void arrange_scroll(LayoutNode& node, Rect available);

// Layers: the first child fills it, the others lie where their rects say.
void arrange_layers(LayoutNode& node, Rect available);

// A board: the first child fills it, the cards at their points.
void arrange_board(LayoutNode& node, Rect available);

// A flow: its children in lines, as wide as each asks (no wider than the flow).
void arrange_flow(LayoutNode& node, Rect available);

// Tabs: the bar across the top, the page under it.
void arrange_tabs(LayoutNode& node, Rect available);

} // namespace layout_detail

void layout_arrange(LayoutNode& node, Rect available);

namespace layout_detail {

void translate_cmd(DrawCmd& cmd, DX dx, DY dy);

void translate_draw_list(DrawList& dl, DX dx, DY dy);

void offset_subtree_y(LayoutNode& node, DY dy);

} // namespace layout_detail

// Forward declaration — the flatten helpers below recurse into it. See the
// definition for the `clip` contract.
void layout_flatten(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip = std::nullopt);

namespace layout_detail {

inline bool lies_within(Rect inner, Rect outer) {
    return inner.origin.x >= outer.origin.x && inner.origin.y >= outer.origin.y
        && inner.origin.x + DX{inner.extent.w.raw()} <= outer.origin.x + DX{outer.extent.w.raw()}
        && inner.origin.y + DY{inner.extent.h.raw()} <= outer.origin.y + DY{outer.extent.h.raw()};
}

// The visible part of `inner` given what the enclosing scroll views leave visible. Wholly
// visible, it is `inner` itself: an intersection would round its extent.
inline Rect narrow(std::optional<Rect> clip, Rect inner) {
    return !clip || lies_within(inner, *clip) ? inner : clip->intersect(inner);
}

// A geometry entry: where the widget is, and the part of it `clip` leaves to clicks.
void push_geometry(SceneSnapshot& snap, WidgetId id, Rect rect, std::optional<Rect> clip);

// The entry of what is out of sight: one list for all.
[[nodiscard]] const std::shared_ptr<const DrawList>& no_draws();

void push_entry(SceneSnapshot& snap, WidgetId id, Rect rect, DrawList dl,
                std::optional<Rect> clip = std::nullopt);

// The entry that opens a clipped region (`area` is what its children are cut to), and the one
// that closes it: draws nothing, takes no hits, so what follows goes on unclipped.
void push_clip_open(SceneSnapshot& snap, WidgetId id, Rect area, std::optional<Rect> clip = std::nullopt);

void push_clip_pop(SceneSnapshot& snap);

// The list of a choice cell goes to the overlay, over what is below the table too.
void flatten_popup_draws(LayoutNode& node, SceneSnapshot& snap);

// A list's or a table's sentence, when it has no row: `room` is where rows would be.
void flatten_when_empty(const LayoutNode& node, Rect room, SceneSnapshot& snap);

void flatten_table(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip);

void flatten_scrollable(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip);

// Whether something under `node` was given room outside `bounds`: a row of buttons wider than
// the panel it is in. Scroll views, tables and boards clip what they hold themselves.
bool overflows(const LayoutNode& node, Rect bounds);

// A tab's page, cut to its room when what it holds does not fit. Only then: a clip keeps the
// widgets under it from reusing their cached draw lists (see flatten_node_draws).
void flatten_page(LayoutNode& page, SceneSnapshot& snap, std::optional<Rect> clip);

using RectsById = std::vector<std::pair<WidgetId, Rect>>;   // sorted

void collect_rects(const LayoutNode& node, const input::Placed& place, Point board, RectsById& out);

// Where each widget of a board is drawn in it: the cards (children after the first) zoomed about its origin.
RectsById board_rects(const LayoutNode& board);

std::optional<Rect> rect_of(const RectsById& rects, WidgetId id);

// Hit testing skips id 0, so a board's drawings never hide the cards under them.
void flatten_board_draw(const LayoutNode& board, const BoardDraw& draw, const RectsById& rects, SceneSnapshot& snap);

// A card wholly outside is not flattened: nothing of it would show.
bool shows_in(Rect r, Rect visible);

void flatten_node_draws(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip);

void flatten_overlays(LayoutNode& node, SceneSnapshot& snap);

// `inside`: the part of the board that shows, in the cards' own (unzoomed) coordinates.
void flatten_cards(LayoutNode& board, SceneSnapshot& snap, Rect inside);

// The cards at the board's zoom (src/ui/layout.cpp).
void flatten_zoomed_cards(LayoutNode& board, SceneSnapshot& snap, Rect inside);

void flatten_board(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip);

} // namespace layout_detail

// `clip`: set when some ancestor (Scroll/VirtualList/Table/Board) wraps this node in a
// ClipPush/ClipPop pair; it is the part those ancestors leave visible (their viewports,
// intersected). Draw lists are clipped by the ClipPush; hit areas (SceneSnapshot::visible) and
// scrollbar thumbs, which go to the unclipped overlay, are cut to it. Leaf/Canvas DrawLists are only cached and shared
// across frames (see LayoutNode::widget below) when it is unset -- see the comment at
// that cache check for why.
void layout_flatten(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip);

} // namespace prism::ui
