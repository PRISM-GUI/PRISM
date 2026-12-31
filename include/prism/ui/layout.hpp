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

    inline Rect thumb(Rect viewport, Height content_h, DY scroll_offset) {
        const Height h = thumb_height(viewport.extent.h, content_h);
        const float most = content_h.raw() - viewport.extent.h.raw();
        const float y = most > 0 ? scroll_offset.raw() * (viewport.extent.h.raw() - h.raw()) / most : 0.f;
        const X x{viewport.origin.x.raw() + viewport.extent.w.raw() - track_inset.raw()};
        return Rect{Point{x, viewport.origin.y + DY{y}}, Size{track_width, h}};
    }

    // The thumb, drawn as an entry of the scroll view's own, right after its content: whatever
    // lies over the view (a side panel's card, a later layer) covers it, and is hit before it.
    // The entry is the track, under the view's id, so a press on it reaches the view.
    // scrollbar_geometry gets two entries: the thumb first (tests and callers read [0] as the
    // moving thumb), then the full-height track gutter, where a press starts a drag.
    // No-op when the content fits the viewport.
    // `clip`: what the scroll views around this one leave visible. The thumb and its track are
    // cut to it here (both are plain rectangles); a part outside is neither drawn nor grabbable.
    inline void emit_thumb(SceneSnapshot& snap, WidgetId id, Rect viewport,
                           Height content_h, DY scroll_offset, const Theme& theme,
                           std::optional<Rect> clip = std::nullopt) {
        Height viewport_h = viewport.extent.h;
        if (content_h.raw() <= viewport_h.raw()) return;
        Rect thumb_rect = thumb(viewport, content_h, scroll_offset);
        Rect track_rect{Point{thumb_rect.origin.x, viewport.origin.y}, Size{Width{track_inset}, viewport_h}};
        auto visible = [&](Rect r) { return clip ? clip->intersect(r) : r; };
        auto empty = [](Rect r) { return r.extent.w.raw() <= 0.f || r.extent.h.raw() <= 0.f; };
        thumb_rect = visible(thumb_rect);
        track_rect = visible(track_rect);
        if (empty(track_rect)) return;
        auto dl = std::make_shared<DrawList>();
        if (!empty(thumb_rect) && theme.corner_radius > 0.f)
            dl->rounded_rect(thumb_rect, theme.scrollbar_thumb, track_width.raw() / 2.f);
        else if (!empty(thumb_rect))
            dl->filled_rect(thumb_rect, theme.scrollbar_thumb);
        snap.geometry.push_back({id, track_rect});
        snap.visible.push_back(track_rect);
        snap.scale.push_back(1.f);
        snap.draw_lists.push_back(std::move(dl));
        snap.z_order.push_back(static_cast<uint32_t>(snap.geometry.size() - 1));
        snap.scrollbar_geometry.push_back({id, thumb_rect});   // [0]: the thumb, even if cut away
        snap.scrollbar_geometry.push_back({id, track_rect});
    }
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
    inline const Theme& layout_default_theme() {
        static const Theme theme = default_theme();
        return theme;
    }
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

inline void layout_measure(LayoutNode& node, LayoutAxis parent_axis);
inline void layout_arrange(LayoutNode& node, Rect available);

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
inline bool expands_along(const SizeHint& h, LayoutAxis axis) {
    if (h.expand_axis == ExpandAxis::None) return h.expand;
    return h.expand_axis == ExpandAxis::Both || h.expand_axis == axis_flag(axis);
}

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

inline float stack_gaps(const LayoutNode& node) {
    StackSpacing room{node.spacing};
    float sum = 0.f;
    for (const auto& child : node.children) sum += room.before(child);
    return sum;
}

// A form (a Column marked `form`): every Row child's first cell (the label) takes the widest
// one's natural width, so the fields beside them start at the same x. Re-measure each cell
// first: a row kept from the last publish is not measured again, and its cell's hint still
// holds that publish's widened width, so a label that got shorter would otherwise never shrink
// the cells. Then re-measure the rows, so their width hints follow the widened cells.
inline void equalize_form_cells(LayoutNode& node, LayoutAxis own_axis) {
    float widest = 0.f;
    for (auto& row : node.children) {
        if (row.kind != LayoutNode::Kind::Row || row.children.empty()) continue;
        auto& cell = row.children.front();
        cell.measured_axis.reset();
        layout_measure(cell, LayoutAxis::Horizontal);
        widest = std::max(widest, cell.hint.preferred);
    }
    if (widest <= 0.f) return;
    for (auto& row : node.children) {
        if (row.kind != LayoutNode::Kind::Row || row.children.empty()) continue;
        row.children.front().hint.preferred = widest;
        row.measured_axis.reset();
        layout_measure(row, own_axis);
    }
}

inline void measure_linear(LayoutNode& node, LayoutAxis own_axis, LayoutAxis parent_axis) {
    float sum = 0, max_cross = 0;
    bool has_expander = false;        // some child expands along this container's own axis
    bool has_cross_expander = false;  // some child expands across it
    LayoutAxis cross_axis = own_axis == LayoutAxis::Horizontal ? LayoutAxis::Vertical : LayoutAxis::Horizontal;
    size_t pane_index = 0;
    for (auto& child : node.children) layout_measure(child, own_axis);
    // A splitter divides space: if no pane expands on its own, they all share it (until a drag
    // fixes their sizes) instead of sitting at their content size with the rest unused.
    // Panes also never go below the size a drag can produce, so engaging a split never snaps them.
    auto is_handle = [](const LayoutNode& c) { return c.kind == LayoutNode::Kind::Handle; };
    if (std::ranges::any_of(node.children, is_handle)) {
        bool none_expand = std::ranges::none_of(node.children, [](const LayoutNode& c) { return c.hint.expand; });
        for (auto& child : node.children) {
            if (is_handle(child)) continue;
            child.hint.preferred = std::max(child.hint.preferred, splitter::min_pane_size_px);
            if (none_expand && node.split_sizes.empty()) child.hint.expand = true;
        }
    }
    // A form widens its label cells to the widest before the rows' sizes are summed up.
    if (node.form) layout_detail::equalize_form_cells(node, own_axis);
    for (auto& child : node.children) {
        // Read the child's expand intent BEFORE the split override below clears it:
        // engaging split mode fixes pane sizes along this container's own axis, but says
        // nothing about how the container itself should size in its parent -- a row with
        // an expanding pane (e.g. a tree's VirtualList) must keep claiming expand-share
        // from its parent column after the drag, or it falls back to its cross-hint and
        // starves every other expander to zero height.
        if (child.hint.expand) has_expander = true;
        if (expands_along(child.hint, cross_axis)) has_cross_expander = true;
        if (!node.split_sizes.empty() && child.kind != LayoutNode::Kind::Handle) {
            if (pane_index < node.split_sizes.size()) {
                child.hint.preferred = node.split_sizes[pane_index];
                child.hint.expand = false;
            }
            ++pane_index;
        }
        sum += child.hint.preferred;
        max_cross = std::max(max_cross, child.hint.cross);
    }
    // A stack leaves the theme's spacing between its children: room its own axis must report, on
    // top of the children's preferred sizes (an explicit gap is already one of the children).
    const float gaps = stack_gaps(node);
    bool aligned = (own_axis == parent_axis);
    node.hint.preferred = aligned ? sum + gaps : max_cross;
    node.hint.cross = aligned ? max_cross : sum + gaps;
    // Expansion is per axis: a row whose text field fills it horizontally must not also claim
    // spare height from its parent column.
    node.hint.expand = aligned ? has_expander : has_cross_expander;
    node.hint.expand_axis = has_expander && has_cross_expander ? ExpandAxis::Both
                          : has_expander                       ? axis_flag(own_axis)
                          : has_cross_expander                 ? axis_flag(cross_axis)
                                                               : ExpandAxis::None;
}

// A framed container needs its content's size plus the frame's insets, and the room a look reserves
// past them for chrome it draws over its content.
inline void add_frame_insets(LayoutNode& node, LayoutAxis parent_axis) {
    if (!node.frame) return;
    auto in = frame_insets(*node.frame, node.theme);
    float across = in.left + in.right + frame_reserved_width(*node.frame, node.theme);
    float down = in.top + in.bottom;
    bool horiz = parent_axis == LayoutAxis::Horizontal;
    node.hint.preferred += horiz ? across : down;
    node.hint.cross += horiz ? down : across;
}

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
inline float widest_given(const LayoutNode& row, GivesWay how, float missing) {
    float widest = min_given_width;
    for (std::size_t i = 0; i < row.children.size(); ++i) {   // one more is short enough at each turn, or none
        float spare = 0.f;
        int longer = 0;
        for (const auto& child : row.children) {
            const float lost = can_lose(child, how, widest);
            spare += lost;
            longer += lost > 0.f;
        }
        if (longer == 0 || spare <= missing) break;
        widest += (spare - missing) / static_cast<float>(longer);
    }
    return widest;
}

inline WidestGiven widest_given(const LayoutNode& row, Width available) {
    float missing = stack_gaps(row) - available.raw();
    for (const auto& child : row.children)
        if (!child.hint.expand) missing += child.hint.preferred;
    WidestGiven given;
    if (missing <= 0.f) return given;
    given.wraps = widest_given(row, GivesWay::Wraps, missing);
    for (const auto& child : row.children) missing -= can_lose(child, GivesWay::Wraps, given.wraps);
    if (missing > 0.01f) given.cut = widest_given(row, GivesWay::Cut, missing);
    return given;
}

// The frame's drawing, and the area left inside it for the children.
inline Rect apply_frame(LayoutNode& node, Rect available) {
    if (!node.frame || !node.theme) return available;
    node.draws = frame_draws(*node.frame, available.extent, *node.theme);
    auto in = frame_insets(*node.frame, node.theme);
    return Rect{Point{available.origin.x + DX{in.left}, available.origin.y + DY{in.top}},
                Size{Width{std::max(0.f, available.extent.w.raw() - in.left - in.right)},
                     Height{std::max(0.f, available.extent.h.raw() - in.top - in.bottom)}}};
}

inline void measure_scrollable(LayoutNode& node, LayoutAxis parent_axis) {
    float max_cross = 0;
    for (auto& child : node.children) {
        layout_measure(child, LayoutAxis::Vertical);
        max_cross = std::max(max_cross, child.hint.cross);
    }
    node.hint.expand = true;
    node.hint.preferred = 0;
    node.hint.cross = max_cross;
    if (node.fit_rows && parent_axis == LayoutAxis::Vertical) {   // its rows' height, none when it has none
        const float most = static_cast<float>(*node.fit_rows) * node.vlist_item_height.raw();
        node.hint.preferred = std::min(node.scroll_content_h.raw(), most);
        node.hint.expand = false;
    }
    if (node.max_height && parent_axis == LayoutAxis::Vertical) {   // what it holds, up to its most
        float content = 0;
        for (const auto& child : node.children) content += child.hint.preferred;
        node.hint.preferred = std::min(content, *node.max_height);
        node.hint.expand = false;
    }
}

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
inline void measure_flow(LayoutNode& node, LayoutAxis parent_axis) {
    float one_line = 0, widest = 0, tallest = 0;
    for (auto& child : node.children) {
        layout_measure(child, LayoutAxis::Horizontal);
        one_line += child.hint.preferred;
        widest = std::max(widest, child.hint.preferred);
        tallest = std::max(tallest, child.hint.cross);
    }
    if (!node.children.empty()) one_line += node.spacing * static_cast<float>(node.children.size() - 1);
    if (parent_axis == LayoutAxis::Horizontal) {
        node.hint = {.preferred = one_line, .cross = tallest, .expand = true};
        return;
    }
    const float width = node.flow_width.raw() > 0 ? node.flow_width.raw() : std::numeric_limits<float>::max();
    node.hint = {.preferred = flow_walk(node, width, [](auto&&...) {}), .cross = widest, .expand = false};
}

// Shared body of layout_arrange's Table/VirtualList branches: every child gets the
// full width and a uniform row height, stacked from first_row_top downward.
inline void arrange_uniform_rows(LayoutNode& node, Rect available, Height item_h, Y first_row_top) {
    Y start_y{first_row_top.raw() + static_cast<float>(node.vlist_visible_start) * item_h.raw()};
    for (auto& child : node.children) {
        layout_arrange(child, {
            Point{available.origin.x, start_y},
            Size{available.extent.w, item_h}
        });
        start_y += DY{item_h.raw()};
    }
}

} // namespace layout_detail

namespace layout_detail {
SizeHint said_size(const LayoutNode& node, LayoutAxis parent_axis);
inline void measure_node(LayoutNode& node, LayoutAxis parent_axis);
inline Rect layer_rect(const LayoutNode& node, std::size_t i, Rect area);
inline Size natural_size(const SizeHint& vertical);
inline Size free_room(Size area, Size s);
inline Rect card_rect(const LayoutNode& board, std::size_t i, Rect area);
}

// What a child measured down a column takes when not stretched: its width across, its height down.
inline Size layout_detail::natural_size(const SizeHint& vertical) {
    return {Width{vertical.cross}, Height{vertical.preferred}};
}

// A board's card i (its child i + 1) in the window: at its point, at its natural size, not clamped.
inline Rect layout_detail::card_rect(const LayoutNode& board, std::size_t i, Rect area) {
    const Point p = i < board.board_points.size() ? board.board_points[i] : Point{X{0}, Y{0}};
    return {area.origin + Offset{DX{p.x.raw()}, DY{p.y.raw()}}, natural_size(board.children[i + 1].hint)};
}

// What a layer of size `s` can move in.
inline Size layout_detail::free_room(Size area, Size s) {
    return {Width{std::max(0.f, area.w.raw() - s.w.raw())}, Height{std::max(0.f, area.h.raw() - s.h.raw())}};
}

// A layer's rect in the window: its place, kept inside the area (cut down if bigger).
inline Rect layout_detail::layer_rect(const LayoutNode& node, std::size_t i, Rect area) {
    constexpr float edge = 4.f;   // from the corner
    Rect r = i < node.layer_rects.size() ? node.layer_rects[i] : Rect{Point{X{0}, Y{0}}, Size{Width{320}, Height{240}}};
    if (node.layers_at != LayersAt::places) {
        const Size size = natural_size(node.children[i + 1].hint);
        const Size room = free_room(area.extent, size);
        r = node.layers_at == LayersAt::corner
            ? Rect{Point{X{area.extent.w.raw() - size.w.raw() - edge}, Y{edge}}, size}
            : Rect{Point{X{room.w.raw() * r.origin.x.raw()}, Y{room.h.raw() * r.origin.y.raw()}}, size};
    }
    const float w = std::min(r.extent.w.raw(), area.extent.w.raw()), h = std::min(r.extent.h.raw(), area.extent.h.raw());
    const float x = std::clamp(r.origin.x.raw(), 0.f, area.extent.w.raw() - w);
    const float y = std::clamp(r.origin.y.raw(), 0.f, area.extent.h.raw() - h);
    return {Point{area.origin.x + DX{x}, area.origin.y + DY{y}}, Size{Width{w}, Height{h}}};
}

inline void layout_measure(LayoutNode& node, LayoutAxis parent_axis) {
    if (node.measured_axis == parent_axis) return;   // kept from the last publish, unchanged
    layout_detail::measure_node(node, parent_axis);
    node.measured_axis = parent_axis;
}

// A canvas or a board: as large as said, else what it is given.
inline SizeHint layout_detail::said_size(const LayoutNode& node, LayoutAxis parent_axis) {
    const bool horiz = parent_axis == LayoutAxis::Horizontal;
    const auto along = horiz ? node.canvas_min_width : node.canvas_min_height;
    const auto across = horiz ? node.canvas_min_height : node.canvas_min_width;
    // Of a said height only, it takes the width there is and no more height, whatever rows and columns it is in.
    const auto wants = node.canvas_min_width.has_value() == node.canvas_min_height.has_value() ? ExpandAxis::None
                     : axis_flag(node.canvas_min_width ? LayoutAxis::Vertical : LayoutAxis::Horizontal);
    return {.preferred = along.value_or(0), .cross = across.value_or(0), .expand = !along, .expand_axis = wants};
}

inline void layout_detail::measure_node(LayoutNode& node, LayoutAxis parent_axis) {
    switch (node.kind) {
    case LayoutNode::Kind::Spacer:
        // A stretchy spacer stretches along its row or column only: one at the end of a menu
        // bar must not make the bar as tall as the window.
        node.hint = node.spacer_size > 0.f
            ? SizeHint{.preferred = node.spacer_size, .expand = false}
            : SizeHint{.preferred = 0, .expand = true, .expand_axis = layout_detail::axis_flag(parent_axis)};
        return;
    case LayoutNode::Kind::Canvas:
        node.hint = layout_detail::said_size(node, parent_axis);
        return;
    case LayoutNode::Kind::Leaf: {
        auto bb = content_draws(node).bounding_box();
        bool horiz = (parent_axis == LayoutAxis::Horizontal);
        node.hint.preferred = horiz ? node.intrinsic_width.value_or(bb.extent.w.raw()) : bb.extent.h.raw();
        // Across a column too, a widget is as wide as it says: what it drew may be the default
        // width it was first recorded at, before it had a size.
        node.hint.cross     = horiz ? bb.extent.h.raw() : node.intrinsic_width.value_or(bb.extent.w.raw());
        // Directional expand: only expand along the widget's declared axis
        if (node.hint.expand_axis != ExpandAxis::None) {
            bool expands_h = (node.hint.expand_axis == ExpandAxis::Both ||
                              node.hint.expand_axis == ExpandAxis::Horizontal);
            bool expands_v = (node.hint.expand_axis == ExpandAxis::Both ||
                              node.hint.expand_axis == ExpandAxis::Vertical);
            node.hint.expand = horiz ? expands_h : expands_v;
        }
        return;
    }
    case LayoutNode::Kind::Handle:
        node.hint = {.preferred = splitter::thickness_px, .expand = false};
        return;
    case LayoutNode::Kind::Row:
        layout_detail::measure_linear(node, LayoutAxis::Horizontal, parent_axis);
        layout_detail::add_frame_insets(node, parent_axis);
        return;
    case LayoutNode::Kind::Column:
        layout_detail::measure_linear(node, LayoutAxis::Vertical, parent_axis);
        layout_detail::add_frame_insets(node, parent_axis);
        return;
    case LayoutNode::Kind::Scroll:
    case LayoutNode::Kind::VirtualList:
    case LayoutNode::Kind::Table:
        layout_detail::measure_scrollable(node, parent_axis);
        return;
    case LayoutNode::Kind::Layers:   // as big as what it lies over; the cards take what they say
        for (std::size_t i = 0; i < node.children.size(); ++i)
            layout_measure(node.children[i], i == 0 ? parent_axis : LayoutAxis::Vertical);
        node.hint = node.children.empty() ? SizeHint{.expand = true} : node.children[0].hint;
        return;
    case LayoutNode::Kind::Board:   // takes what it is given; the cards take what they need
        for (std::size_t i = 0; i < node.children.size(); ++i)
            layout_measure(node.children[i], i == 0 ? parent_axis : LayoutAxis::Vertical);
        node.hint = layout_detail::said_size(node, parent_axis);
        return;
    case LayoutNode::Kind::Flow:
        layout_detail::measure_flow(node, parent_axis);
        return;
    case LayoutNode::Kind::Tabs: {
        if (node.children.size() >= 1)
            layout_measure(node.children[0], LayoutAxis::Horizontal);
        if (node.children.size() >= 2) {
            layout_detail::measure_linear(node.children[1], LayoutAxis::Vertical, parent_axis);
            layout_detail::add_frame_insets(node.children[1], parent_axis);
        }
        node.hint.expand = true;
        node.hint.preferred = 0;
        node.hint.cross = 0;
        if (parent_axis == LayoutAxis::Vertical) {   // for what is as wide as its content: a card, a popup
            if (node.children.size() >= 1) node.hint.cross = node.children[0].hint.preferred;
            if (node.children.size() >= 2) node.hint.cross = std::max(node.hint.cross, node.children[1].hint.cross);
            if (node.as_tall_as_page && node.children.size() >= 2) {
                node.hint.expand = false;
                node.hint.preferred = node.children[0].hint.cross + node.children[1].hint.preferred;
            }
        }
        return;
    }
    }
}

namespace layout_detail {

// A table: its header at the top, then a uniform row per child.
inline void arrange_table(LayoutNode& node, Rect available) {
    Height item_h = node.vlist_item_height;
    if (item_h.raw() <= 0) item_h = Height{24.f};
    Height header_h = node.table_header_h.raw() > 0 ? node.table_header_h : item_h;
    Y body_top{available.origin.y.raw() + header_h.raw()};
    arrange_uniform_rows(node, available, item_h, body_top);
}

// A virtual list: uniform rows from the top, as tall as the first one when the node says none.
inline void arrange_vlist(LayoutNode& node, Rect available) {
    Height item_h = node.vlist_item_height;
    if (item_h.raw() <= 0 && !node.children.empty())
        item_h = Height{node.children[0].hint.preferred};
    arrange_uniform_rows(node, available, item_h, available.origin.y);
}

// A scroll view: the children stacked down, each as tall as it asked (an expanding one, as tall as
// the viewport); their total is what the thumb scrolls.
inline void arrange_scroll(LayoutNode& node, Rect available) {
    Height viewport_h = available.extent.h;
    const Width content_w = node.scrollbar == ScrollBarPolicy::Always
        ? Width{std::max(0.f, available.extent.w.raw() - scrollbar::strip.raw())} : available.extent.w;
    DY offset{0};
    for (auto& child : node.children) {
        Height main_size = child.hint.expand
            ? Height{std::max(child.hint.preferred, viewport_h.raw())} : Height{child.hint.preferred};
        layout_arrange(child, {
            Point{available.origin.x, available.origin.y + offset},
            Size{content_w, main_size}
        });
        offset += DY{main_size.raw()};
    }
    node.scroll_content_h = Height{offset.raw()};
}

// Layers: the first child fills it, the others lie where their rects say.
inline void arrange_layers(LayoutNode& node, Rect available) {
    for (std::size_t i = 0; i < node.children.size(); ++i)
        layout_arrange(node.children[i], i == 0 ? available : layer_rect(node, i - 1, available));
}

// A board: the first child fills it, the cards at their points.
inline void arrange_board(LayoutNode& node, Rect available) {
    for (std::size_t i = 0; i < node.children.size(); ++i)
        layout_arrange(node.children[i], i == 0 ? available : card_rect(node, i - 1, available));
}

// A flow: its children in lines, as wide as each asks (no wider than the flow).
inline void arrange_flow(LayoutNode& node, Rect available) {
    flow_walk(node, available.extent.w.raw(), [&](LayoutNode& child, float x, float y, float w, float h) {
        layout_arrange(child, {Point{available.origin.x + DX{x}, available.origin.y + DY{y}}, Size{Width{w}, Height{h}}});
    });
}

// Tabs: the bar across the top, the page under it.
inline void arrange_tabs(LayoutNode& node, Rect available) {
    Height bar_h{node.children.size() >= 1 ? node.children[0].hint.cross : 0.f};
    if (node.children.size() >= 1) {
        layout_arrange(node.children[0], {
            available.origin,
            Size{available.extent.w, bar_h}
        });
    }
    if (node.children.size() >= 2) {
        layout_arrange(node.children[1], {
            Point{available.origin.x, available.origin.y + DY{bar_h.raw()}},
            Size{available.extent.w, Height{available.extent.h.raw() - bar_h.raw()}}
        });
    }
}

} // namespace layout_detail

inline void layout_arrange(LayoutNode& node, Rect available) {
    if (node.kept && node.allocated == available) return;
    node.allocated = available;

    switch (node.kind) {
    case LayoutNode::Kind::Table:
        layout_detail::arrange_table(node, available);
        return;
    case LayoutNode::Kind::VirtualList:
        layout_detail::arrange_vlist(node, available);
        return;
    case LayoutNode::Kind::Scroll:
        layout_detail::arrange_scroll(node, available);
        return;
    case LayoutNode::Kind::Layers:
        layout_detail::arrange_layers(node, available);
        return;
    case LayoutNode::Kind::Board:
        layout_detail::arrange_board(node, available);
        return;
    case LayoutNode::Kind::Tabs:
        layout_detail::arrange_tabs(node, available);
        return;
    case LayoutNode::Kind::Flow:
        layout_detail::arrange_flow(node, available);
        return;
    default:
        break;
    }

    available = layout_detail::apply_frame(node, available);
    if (node.children.empty()) return;

    bool horizontal = (node.kind == LayoutNode::Kind::Row);
    const auto given = horizontal ? layout_detail::widest_given(node, available.extent.w) : layout_detail::WidestGiven{};

    // Count expanders and sum preferred sizes
    float total_preferred = 0;
    int expand_count = 0;
    for (auto& child : node.children) {
        if (child.hint.expand)
            ++expand_count;
        else
            total_preferred += given.length(child);
    }

    // The gaps come out of the room before the expanders share what is left, and out of a
    // non-expanding stack's own total, so the children keep their preferred sizes.
    const float gaps = layout_detail::stack_gaps(node);
    float remaining = (horizontal ? available.extent.w.raw() : available.extent.h.raw()) - total_preferred - gaps;
    float expand_share = (expand_count > 0) ? std::max(0.f, remaining) / expand_count : 0;

    float offset = 0;
    layout_detail::StackSpacing room{node.spacing};
    for (auto& child : node.children) {
        float main_size = child.hint.expand ? expand_share : given.length(child);
        offset += room.before(child);
        Rect child_rect;
        if (horizontal) {
            child_rect = {Point{X{available.origin.x.raw() + offset}, available.origin.y},
                          Size{Width{main_size}, available.extent.h}};
        } else {
            child_rect = {Point{available.origin.x, Y{available.origin.y.raw() + offset}},
                          Size{available.extent.w, Height{main_size}}};
        }
        layout_arrange(child, child_rect);
        offset += main_size;
    }
}

namespace layout_detail {

inline void translate_cmd(DrawCmd& cmd, DX dx, DY dy) {
    std::visit([dx, dy](auto& c) {
        if constexpr (requires { c.rect; }) {
            c.rect.origin.x = X{c.rect.origin.x.raw() + dx.raw()};
            c.rect.origin.y = Y{c.rect.origin.y.raw() + dy.raw()};
        } else if constexpr (requires { c.center; c.radius; }) {
            c.center.x = X{c.center.x.raw() + dx.raw()};
            c.center.y = Y{c.center.y.raw() + dy.raw()};
        } else if constexpr (requires { c.points; }) {
            for (auto& p : c.points) {
                p.x = X{p.x.raw() + dx.raw()};
                p.y = Y{p.y.raw() + dy.raw()};
            }
        } else if constexpr (requires { c.from; c.to; }) {
            c.from.x = X{c.from.x.raw() + dx.raw()};
            c.from.y = Y{c.from.y.raw() + dy.raw()};
            c.to.x = X{c.to.x.raw() + dx.raw()};
            c.to.y = Y{c.to.y.raw() + dy.raw()};
        } else if constexpr (requires { c.origin; }) {
            c.origin.x = X{c.origin.x.raw() + dx.raw()};
            c.origin.y = Y{c.origin.y.raw() + dy.raw()};
        }
    }, cmd);
}

inline void translate_draw_list(DrawList& dl, DX dx, DY dy) {
    for (auto& cmd : dl.commands)
        translate_cmd(cmd, dx, dy);
}

inline void offset_subtree_y(LayoutNode& node, DY dy) {
    node.allocated.origin.y = Y{node.allocated.origin.y.raw() + dy.raw()};
    for (auto& child : node.children)
        offset_subtree_y(child, dy);
}

} // namespace layout_detail

// Forward declaration — the flatten helpers below recurse into it. See the
// definition for the `clip` contract.
inline void layout_flatten(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip = std::nullopt);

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
inline void push_geometry(SceneSnapshot& snap, WidgetId id, Rect rect, std::optional<Rect> clip) {
    snap.geometry.push_back({id, rect});
    snap.visible.push_back(narrow(clip, rect));
    snap.scale.push_back(1.f);
}

// The entry of what is out of sight: one list for all.
[[nodiscard]] const std::shared_ptr<const DrawList>& no_draws();

inline void push_entry(SceneSnapshot& snap, WidgetId id, Rect rect, DrawList dl,
                       std::optional<Rect> clip = std::nullopt) {
    push_geometry(snap, id, rect, clip);
    snap.draw_lists.push_back(std::make_shared<DrawList>(std::move(dl)));
    snap.z_order.push_back(static_cast<uint32_t>(snap.geometry.size() - 1));
}

// The entry that opens a clipped region (`area` is what its children are cut to), and the one
// that closes it: draws nothing, takes no hits, so what follows goes on unclipped.
inline void push_clip_open(SceneSnapshot& snap, WidgetId id, Rect area, std::optional<Rect> clip = std::nullopt) {
    DrawList open;
    open.clip_push(area.origin, area.extent);
    push_entry(snap, id, area, std::move(open), clip);
}

inline void push_clip_pop(SceneSnapshot& snap) {
    DrawList close;
    close.clip_pop();
    push_entry(snap, 0, Rect{}, std::move(close));
}

// The list of a choice cell goes to the overlay, over what is below the table too.
inline void flatten_popup_draws(LayoutNode& node, SceneSnapshot& snap) {
    if (node.popup_draws.empty()) return;
    layout_detail::translate_draw_list(node.popup_draws, DX{node.allocated.origin.x.raw()}, DY{node.allocated.origin.y.raw()});
    snap.overlay_geometry.push_back({node.id, node.popup_draws.bounding_box()});
    for (auto& cmd : node.popup_draws.commands) snap.overlay.commands.push_back(std::move(cmd));
}

// A list's or a table's sentence, when it has no row: `room` is where rows would be.
void flatten_when_empty(const LayoutNode& node, Rect room, SceneSnapshot& snap);

inline void flatten_table(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
    auto vp = node.allocated;
    Height item_h = node.vlist_item_height.raw() > 0 ? node.vlist_item_height : Height{24.f};
    Height header_h = node.table_header_h.raw() > 0 ? node.table_header_h : item_h;

    push_geometry(snap, node.id, vp, clip);

    // Header background (fixed at top, doesn't scroll vertically)
    DrawList header_dl;
    header_dl.clip_push(vp.origin, Size{vp.extent.w, header_h});
    header_dl.filled_rect(
        Rect{vp.origin, Size{vp.extent.w, header_h}},
        node.theme->table_header);
    header_dl.filled_rect(
        Rect{Point{vp.origin.x, vp.origin.y + DY{header_h.raw() - 2.f}},
             Size{vp.extent.w, Height{2.f}}},
        node.theme->table_header_divider);
    // Header cell text
    DX hdr_dx{vp.origin.x.raw()};
    DY hdr_dy{vp.origin.y.raw()};
    for (auto& cmd : node.overlay_draws.commands) {
        auto translated = cmd;
        layout_detail::translate_cmd(translated, hdr_dx, hdr_dy);
        header_dl.commands.push_back(std::move(translated));
    }
    header_dl.clip_pop();
    // The header cells' own clips (copied from overlay_draws above) are nested in the
    // header's ClipPush: resolve them within this list while this build still owns it alone.
    resolve_nested_clips(header_dl);
    snap.draw_lists.push_back(std::make_shared<DrawList>(std::move(header_dl)));
    snap.z_order.push_back(static_cast<uint32_t>(snap.geometry.size() - 1));

    // Body region (clipped, scrollable)
    Rect body_rect{
        Point{vp.origin.x, vp.origin.y + DY{header_h.raw()}},
        Size{vp.extent.w, vp.extent.h - header_h}};

    push_clip_open(snap, 0, body_rect);

    flatten_when_empty(node, body_rect, snap);

    // Flatten visible children with scroll offset only
    // (header offset already applied during layout_arrange)
    DY scroll_dy = node.scroll_offset;
    DY neg_scroll{-scroll_dy.raw()};
    for (auto& child : node.children) {
        layout_detail::offset_subtree_y(child, neg_scroll);
        layout_flatten(child, snap, narrow(clip, body_rect));
        layout_detail::offset_subtree_y(child, DY{scroll_dy.raw()});
    }

    push_clip_pop(snap);

    scrollbar::emit_thumb(snap, node.id, body_rect, node.scroll_content_h, scroll_dy, *node.theme, clip);
    flatten_popup_draws(node, snap);
}

inline void flatten_scrollable(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
    push_clip_open(snap, node.id, node.allocated, clip);

    flatten_when_empty(node, node.allocated, snap);

    // Flatten visible children with scroll offset applied to entire subtree
    DY scroll_dy = node.scroll_offset;
    DY neg_scroll{-scroll_dy.raw()};
    for (auto& child : node.children) {
        Y child_top = child.allocated.origin.y - scroll_dy;
        Y child_bottom = child_top + DY{child.allocated.extent.h.raw()};
        Y vp_top = node.allocated.origin.y;
        Y vp_bottom = vp_top + DY{node.allocated.extent.h.raw()};

        if (child_bottom <= vp_top || child_top >= vp_bottom)
            continue;

        layout_detail::offset_subtree_y(child, neg_scroll);
        layout_flatten(child, snap, narrow(clip, node.allocated));
        DY restore{scroll_dy.raw()};
        layout_detail::offset_subtree_y(child, restore);
    }

    // ClipPop
    push_clip_pop(snap);

    if (node.scrollbar == ScrollBarPolicy::Never) return;
    scrollbar::emit_thumb(snap, node.id, node.allocated, node.scroll_content_h,
                          node.scroll_offset, *node.theme, clip);
}

// Whether something under `node` was given room outside `bounds`: a row of buttons wider than
// the panel it is in. Scroll views, tables and boards clip what they hold themselves.
inline bool overflows(const LayoutNode& node, Rect bounds) {
    using K = LayoutNode::Kind;
    for (const auto& child : node.children) {
        const Rect r = child.allocated;
        const bool has_room = r.extent.w.raw() > 0.f && r.extent.h.raw() > 0.f;
        if (has_room && bounds.intersect(r) != r) return true;
        const bool clips_own = child.kind == K::Scroll || child.kind == K::VirtualList
                            || child.kind == K::Table || child.kind == K::Board;
        if (!clips_own && overflows(child, bounds)) return true;
    }
    return false;
}

// A tab's page, cut to its room when what it holds does not fit. Only then: a clip keeps the
// widgets under it from reusing their cached draw lists (see flatten_node_draws).
inline void flatten_page(LayoutNode& page, SceneSnapshot& snap, std::optional<Rect> clip) {
    if (!overflows(page, page.allocated)) return layout_flatten(page, snap, clip);
    push_clip_open(snap, 0, page.allocated);
    layout_flatten(page, snap, narrow(clip, page.allocated));
    push_clip_pop(snap);
}

using RectsById = std::vector<std::pair<WidgetId, Rect>>;   // sorted

inline void collect_rects(const LayoutNode& node, const input::Placed& place, Point board, RectsById& out) {
    out.emplace_back(node.id, place.to_window(Rect{Point{} + (node.allocated.origin - board), node.allocated.extent}));
    for (auto& child : node.children) collect_rects(child, place, board, out);
}

// Where each widget of a board is drawn in it: the cards (children after the first) zoomed about its origin.
inline RectsById board_rects(const LayoutNode& board) {
    RectsById out;
    for (std::size_t i = 0; i < board.children.size(); ++i)
        collect_rects(board.children[i], input::Placed{Rect{}, i == 0 ? 1.f : board.board_scale}, board.allocated.origin, out);
    std::ranges::stable_sort(out, {}, &std::pair<WidgetId, Rect>::first);
    return out;
}

inline std::optional<Rect> rect_of(const RectsById& rects, WidgetId id) {
    const auto it = std::ranges::lower_bound(rects, id, {}, &std::pair<WidgetId, Rect>::first);
    return it == rects.end() || it->first != id ? std::nullopt : std::optional{it->second};
}

// Hit testing skips id 0, so a board's drawings never hide the cards under them.
inline void flatten_board_draw(const LayoutNode& board, const BoardDraw& draw, const RectsById& rects, SceneSnapshot& snap) {
    if (!draw) return;
    DrawList dl;
    draw(dl, [&rects](WidgetId id) { return rect_of(rects, id); }, board.board_scale);
    translate_draw_list(dl, DX{board.allocated.origin.x.raw()}, DY{board.allocated.origin.y.raw()});
    // The board's own drawing may push clips of its own; a push nested in another one of this
    // list is resolved here, while this build still owns the list alone.
    resolve_nested_clips(dl);
    push_entry(snap, 0, board.allocated, std::move(dl));
}

// A card wholly outside is not flattened: nothing of it would show.
inline bool shows_in(Rect r, Rect visible) {
    const Rect seen = r.intersect(visible);
    return seen.extent.w.raw() > 0 && seen.extent.h.raw() > 0;
}

inline void flatten_node_draws(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
    const bool clipped_by_ancestor = clip.has_value();
    // A popup anchor (context menu, dialog) draws nothing in place, but routing needs its
    // origin: its popup is stored in its own coordinates. It gets a zero-size rect there,
    // which nothing can hit.
    const DrawList& draws = content_draws(node);
    bool anchor_only = draws.empty() && node.widget && node.widget->popup_anchor;
    if (draws.empty() && node.kind != LayoutNode::Kind::Canvas && !anchor_only) return;

    // Reuse last frame's already-translated+clipped DrawList when this widget's content
    // didn't change (!dirty) AND it's still at the same screen rect -- a widget can be
    // clean but still relocate (a sibling resized, the window resized, ...), which would
    // make a stale translated copy wrong. Restricted to !clipped_by_ancestor, which is what
    // makes sharing the entry across snapshots (and across the render thread) safe: a list
    // cached here has its own nested clips resolved once at build time (resolve_nested_clips
    // below, before the cache stores it) and is reached by resolve_clips with no outer clip
    // active on its stack -- the clipping ancestors pass `clip` down and wrap their children
    // in ClipPush/ClipPop entries of their own -- so the outer intersection equals the stored
    // rect and resolve_clips never writes it. Rows inside Scroll/VirtualList/Table therefore
    // never get this reuse -- simplify: recycled-row identity would need its own invalidation
    // story; revisit if profiling shows scrolled/tabular content dominates snapshot-build
    // cost.
    bool cache_hit = !clipped_by_ancestor && node.widget && !node.widget->dirty
        && node.widget->cached_snapshot_draws
        && node.widget->cached_screen_rect == node.allocated;

    // Canvas nodes fill their allocation; leaf widgets use drawn content bounds
    // (bounding_box() moves with the draws, clips included, so it is measured before).
    const auto measured_hit_rect = [&] {
        if (node.kind == LayoutNode::Kind::Canvas) return node.allocated;
        if (anchor_only) return Rect{node.allocated.origin, Size{Width{0}, Height{0}}};
        const Rect drawn = draws.bounding_box();
        return Rect{drawn.origin + (node.allocated.origin - Point{}), drawn.extent};
    };
    if (clip && !shows_in(node.allocated, *clip) && !snap.draws_unseen) {   // its place, which routing and tests ask for
        push_geometry(snap, node.id, measured_hit_rect(), clip);
        snap.draw_lists.push_back(no_draws());
        return;
    }

    Rect hit_rect;
    std::shared_ptr<const DrawList> entry;
    if (cache_hit) {
        entry = node.widget->cached_snapshot_draws;
        hit_rect = node.widget->cached_hit_rect;
    } else {
        DX dx{node.allocated.origin.x.raw()};
        DY dy{node.allocated.origin.y.raw()};
        hit_rect = measured_hit_rect();

        // Copied here, for the widgets that are on screen, not when the layout tree is built.
        auto clipped = std::make_shared<DrawList>();
        clipped->commands.reserve(draws.commands.size() + 2);
        clipped->clip_push(node.allocated.origin, node.allocated.extent);
        for (auto cmd : draws.commands) {
            layout_detail::translate_cmd(cmd, dx, dy);
            clipped->commands.push_back(std::move(cmd));
        }
        clipped->clip_pop();
        // The widget's own clips (a text area's viewport, a table cell's) are nested in the
        // ClipPush above: resolve them within this list now, while it is still owned solely
        // by this build — before it is cached below and shared with later snapshots, which
        // resolve_clips must then never need to write (see the cache comment above).
        resolve_nested_clips(*clipped);

        if (!clipped_by_ancestor && node.widget) {
            node.widget->cached_screen_rect = node.allocated;
            node.widget->cached_hit_rect = hit_rect;
            node.widget->cached_snapshot_draws = clipped;
        }
        entry = std::move(clipped);
    }

    push_geometry(snap, node.id, hit_rect, clip);
    snap.draw_lists.push_back(std::move(entry));
    snap.z_order.push_back(static_cast<uint32_t>(snap.geometry.size() - 1));
}

inline void flatten_overlays(LayoutNode& node, SceneSnapshot& snap) {
    if (node.overlay_draws.empty()) return;
    DX dx{node.allocated.origin.x.raw()};
    DY dy{node.allocated.origin.y.raw()};
    layout_detail::translate_draw_list(node.overlay_draws, dx, dy);
    snap.overlay_geometry.push_back({node.id, node.overlay_draws.bounding_box()});
    for (auto& cmd : node.overlay_draws.commands)
        snap.overlay.commands.push_back(std::move(cmd));
}

// `inside`: the part of the board that shows, in the cards' own (unzoomed) coordinates.
inline void flatten_cards(LayoutNode& board, SceneSnapshot& snap, Rect inside) {
    for (std::size_t i = 1; i < board.children.size(); ++i)
        if (shows_in(board.children[i].allocated, inside)) layout_flatten(board.children[i], snap, inside);
}

// The cards at the board's zoom (src/ui/layout.cpp).
void flatten_zoomed_cards(LayoutNode& board, SceneSnapshot& snap, Rect inside);

inline void flatten_board(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
    const Rect inside = narrow(clip, node.allocated);
    push_clip_open(snap, node.id, node.allocated, clip);
    if (!node.children.empty()) layout_flatten(node.children[0], snap, inside);
    const RectsById rects = board_rects(node);
    flatten_board_draw(node, node.board_under, rects, snap);
    if (node.board_scale == 1.f) flatten_cards(node, snap, inside);
    else flatten_zoomed_cards(node, snap, inside);
    flatten_board_draw(node, node.board_over, rects, snap);
    push_clip_pop(snap);
}

} // namespace layout_detail

// `clip`: set when some ancestor (Scroll/VirtualList/Table/Board) wraps this node in a
// ClipPush/ClipPop pair; it is the part those ancestors leave visible (their viewports,
// intersected). Draw lists are clipped by the ClipPush; hit areas (SceneSnapshot::visible) and
// scrollbar thumbs, which go to the unclipped overlay, are cut to it. Leaf/Canvas DrawLists are only cached and shared
// across frames (see LayoutNode::widget below) when it is unset -- see the comment at
// that cache check for why.
inline void layout_flatten(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
    switch (node.kind) {
    case LayoutNode::Kind::Spacer:
        return;
    case LayoutNode::Kind::Tabs:   // the bar, then the page shown
        for (std::size_t i = 0; i < node.children.size(); ++i)
            i == 0 ? layout_flatten(node.children[i], snap, clip)
                   : layout_detail::flatten_page(node.children[i], snap, clip);
        return;
    case LayoutNode::Kind::Table:
        layout_detail::flatten_table(node, snap, clip);
        return;
    case LayoutNode::Kind::Scroll:
    case LayoutNode::Kind::VirtualList:
        layout_detail::flatten_scrollable(node, snap, clip);
        return;
    case LayoutNode::Kind::Board:
        layout_detail::flatten_board(node, snap, clip);
        return;
    default:
        break;
    }

    layout_detail::flatten_node_draws(node, snap, clip);
    layout_detail::flatten_overlays(node, snap);
    if (node.widget && node.widget->inner_scroll && node.theme) {
        const auto& is = *node.widget->inner_scroll;
        Rect viewport{Point{node.allocated.origin.x + DX{is.viewport.origin.x.raw()},
                            node.allocated.origin.y + DY{is.viewport.origin.y.raw()}}, is.viewport.extent};
        scrollbar::emit_thumb(snap, node.id, viewport, is.content_h, is.offset, *node.theme, clip);
    }

    for (auto& child : node.children) {
        layout_flatten(child, snap, clip);
    }
}

} // namespace prism::ui
