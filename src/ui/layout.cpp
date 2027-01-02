#include <prism/ui/layout.hpp>
#include <prism/render/view_transform.hpp>
#include <prism/ui/when_empty.hpp>

#include <iterator>

namespace prism::ui::layout_detail {

using render::ViewTransform;
using render::scale_draw_list;

const std::shared_ptr<const DrawList>& no_draws() {
    static const auto none = std::make_shared<const DrawList>();
    return none;
}

namespace {

// How long each list of a snapshot was before a subtree was flattened into it.
struct SnapshotMarks {
    std::size_t geometry = 0, draw_lists = 0, overlay = 0, overlay_geometry = 0, overlay_placed = 0,
                scrollbar_geometry = 0;
};

SnapshotMarks marks_of(const SceneSnapshot& snap) {
    return {snap.geometry.size(), snap.draw_lists.size(), snap.overlay.commands.size(),
            snap.overlay_geometry.size(), snap.overlay_placed.size(), snap.scrollbar_geometry.size()};
}

void zoom_rects(std::vector<std::pair<WidgetId, Rect>>& entries, std::size_t from, const ViewTransform& t) {
    for (std::size_t i = from; i < entries.size(); ++i) entries[i].second = t.apply(entries[i].second);
}

// A copy: the entry may be shared (layout_flatten's per-widget cache), never changed in place.
std::shared_ptr<const DrawList> zoomed_copy(const DrawList& dl, const ViewTransform& t) {
    auto out = std::make_shared<DrawList>(dl);
    scale_draw_list(*out, t);
    return out;
}

void zoom_commands_from(DrawList& dl, std::size_t from, const ViewTransform& t) {
    DrawList tail;
    tail.commands.assign(std::make_move_iterator(dl.commands.begin() + static_cast<std::ptrdiff_t>(from)),
                         std::make_move_iterator(dl.commands.end()));
    scale_draw_list(tail, t);
    std::ranges::move(tail.commands, dl.commands.begin() + static_cast<std::ptrdiff_t>(from));
}

// Every entry appended since `from`, mapped through `t`: where it lies, what clicks can hit of
// it, its zoom, and what it draws, overlays included.
// simplify: text is drawn at size × scale from the layout at zoom 1, not measured again at its
// zoomed size; re-measure at the zoom level if text visibly overflows its widget.
void zoom_entries(SceneSnapshot& snap, const SnapshotMarks& from, const ViewTransform& t) {
    zoom_rects(snap.geometry, from.geometry, t);
    for (std::size_t i = from.geometry; i < snap.geometry.size(); ++i) {
        snap.visible[i] = t.apply(snap.visible[i]);
        snap.scale[i] *= t.scale;
    }
    for (std::size_t i = from.draw_lists; i < snap.draw_lists.size(); ++i)
        if (snap.draw_lists[i]) snap.draw_lists[i] = zoomed_copy(*snap.draw_lists[i], t);
    zoom_commands_from(snap.overlay, from.overlay, t);
    zoom_rects(snap.overlay_geometry, from.overlay_geometry, t);
    zoom_rects(snap.overlay_placed, from.overlay_placed, t);
    zoom_rects(snap.scrollbar_geometry, from.scrollbar_geometry, t);
}

// What pops up from the cards' widgets is shown at natural size (WidgetNode's in_popup): drawn
// here at 1/scale about each widget's origin, the board's zoom brings it back to natural size
// there. Only the kinds layout_flatten draws overlays for (a table's header zooms with it).
void unzoom_overlays(LayoutNode& n, float scale) {
    using K = LayoutNode::Kind;
    if ((n.kind == K::Leaf || n.kind == K::Canvas || n.kind == K::Handle) && !n.overlay_draws.empty())
        scale_draw_list(n.overlay_draws, ViewTransform{Point{}, 1.f / scale});
    for (auto& c : n.children) unzoom_overlays(c, scale);
}

} // namespace

// The cards laid out at zoom 1, flattened against the visible part brought back to zoom 1, then
// mapped to the board's zoom about its origin.
// simplify: a board inside a zoomed board's card is mapped twice, which composes its drawing and
// hits, but its wires and laid_out_at are not composed: unsupported until a nested board is needed.
void flatten_zoomed_cards(LayoutNode& board, SceneSnapshot& snap, Rect inside) {
    const ViewTransform zoom{board.allocated.origin, board.board_scale};
    const ViewTransform unzoom{board.allocated.origin, 1.f / board.board_scale};
    const SnapshotMarks from = marks_of(snap);
    for (std::size_t i = 1; i < board.children.size(); ++i) unzoom_overlays(board.children[i], board.board_scale);
    flatten_cards(board, snap, unzoom.apply(inside));
    zoom_entries(snap, from, zoom);
}

void flatten_when_empty(const LayoutNode& node, Rect room, SceneSnapshot& snap) {
    if (!node.source || !node.source->when_empty || !node.theme || !node.children.empty() || node.scroll_content_h.raw() > 0.f) return;
    DrawList words;
    draw_when_empty(words, node.source->when_empty(), room, *node.theme);
    if (!words.empty()) push_entry(snap, 0, room, std::move(words));
}

} // namespace prism::ui::layout_detail

namespace prism::ui::scrollbar {

Rect thumb(Rect viewport, Height content_h, DY scroll_offset) {
    const Height h = thumb_height(viewport.extent.h, content_h);
    const float most = content_h.raw() - viewport.extent.h.raw();
    const float y = most > 0 ? scroll_offset.raw() * (viewport.extent.h.raw() - h.raw()) / most : 0.f;
    const X x{viewport.origin.x.raw() + viewport.extent.w.raw() - track_inset.raw()};
    return Rect{Point{x, viewport.origin.y + DY{y}}, Size{track_width, h}};
}

void emit_thumb(SceneSnapshot& snap, WidgetId id, Rect viewport,
                Height content_h, DY scroll_offset, const Theme& theme,
                std::optional<Rect> clip) {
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

} // namespace prism::ui::scrollbar

namespace prism::ui::layout_detail {

const Theme& layout_default_theme() {
    static const Theme theme = default_theme();
    return theme;
}

bool expands_along(const SizeHint& h, LayoutAxis axis) {
    if (h.expand_axis == ExpandAxis::None) return h.expand;
    return h.expand_axis == ExpandAxis::Both || h.expand_axis == axis_flag(axis);
}

float stack_gaps(const LayoutNode& node) {
    StackSpacing room{node.spacing};
    float sum = 0.f;
    for (const auto& child : node.children) sum += room.before(child);
    return sum;
}

void equalize_form_cells(LayoutNode& node, LayoutAxis own_axis) {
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

bool is_bar(const LayoutNode& node) {
    return node.frame && (node.frame->look == FrameLook::Toolbar || node.frame->look == FrameLook::StatusBar);
}

void measure_linear(LayoutNode& node, LayoutAxis own_axis, LayoutAxis parent_axis) {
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
    // A bar is as tall as what it holds that has a height: a canvas in it takes that height, not the window's.
    // One with nothing of a known height still grows: at no height at all it would not be seen.
    if (is_bar(node) && max_cross > 0.f) has_cross_expander = false;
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

void add_frame_insets(LayoutNode& node, LayoutAxis parent_axis) {
    if (!node.frame) return;
    auto in = frame_insets(*node.frame, node.theme);
    float across = in.left + in.right + frame_reserved_width(*node.frame, node.theme);
    float down = in.top + in.bottom;
    bool horiz = parent_axis == LayoutAxis::Horizontal;
    node.hint.preferred += horiz ? across : down;
    node.hint.cross += horiz ? down : across;
}

float widest_given(const LayoutNode& row, GivesWay how, float missing) {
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

WidestGiven widest_given(const LayoutNode& row, Width available) {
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

Rect apply_frame(LayoutNode& node, Rect available) {
    if (!node.frame || !node.theme) return available;
    node.draws = frame_draws(*node.frame, available.extent, *node.theme);
    auto in = frame_insets(*node.frame, node.theme);
    return Rect{Point{available.origin.x + DX{in.left}, available.origin.y + DY{in.top}},
                Size{Width{std::max(0.f, available.extent.w.raw() - in.left - in.right)},
                     Height{std::max(0.f, available.extent.h.raw() - in.top - in.bottom)}}};
}

void measure_scrollable(LayoutNode& node, LayoutAxis parent_axis) {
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

void measure_flow(LayoutNode& node, LayoutAxis parent_axis) {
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

void arrange_uniform_rows(LayoutNode& node, Rect available, Height item_h, Y first_row_top) {
    Y start_y{first_row_top.raw() + static_cast<float>(node.vlist_visible_start) * item_h.raw()};
    for (auto& child : node.children) {
        layout_arrange(child, {
            Point{available.origin.x, start_y},
            Size{available.extent.w, item_h}
        });
        start_y += DY{item_h.raw()};
    }
}

void arrange_table(LayoutNode& node, Rect available) {
    Height item_h = node.vlist_item_height;
    if (item_h.raw() <= 0) item_h = Height{24.f};
    Height header_h = node.table_header_h.raw() > 0 ? node.table_header_h : item_h;
    Y body_top{available.origin.y.raw() + header_h.raw()};
    arrange_uniform_rows(node, available, item_h, body_top);
}

void arrange_vlist(LayoutNode& node, Rect available) {
    Height item_h = node.vlist_item_height;
    if (item_h.raw() <= 0 && !node.children.empty())
        item_h = Height{node.children[0].hint.preferred};
    arrange_uniform_rows(node, available, item_h, available.origin.y);
}

void arrange_scroll(LayoutNode& node, Rect available) {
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

void arrange_layers(LayoutNode& node, Rect available) {
    for (std::size_t i = 0; i < node.children.size(); ++i)
        layout_arrange(node.children[i], i == 0 ? available : layer_rect(node, i - 1, available));
}

void arrange_board(LayoutNode& node, Rect available) {
    for (std::size_t i = 0; i < node.children.size(); ++i)
        layout_arrange(node.children[i], i == 0 ? available : card_rect(node, i - 1, available));
}

void arrange_flow(LayoutNode& node, Rect available) {
    flow_walk(node, available.extent.w.raw(), [&](LayoutNode& child, float x, float y, float w, float h) {
        layout_arrange(child, {Point{available.origin.x + DX{x}, available.origin.y + DY{y}}, Size{Width{w}, Height{h}}});
    });
}

void arrange_tabs(LayoutNode& node, Rect available) {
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

void translate_cmd(DrawCmd& cmd, DX dx, DY dy) {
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

void translate_draw_list(DrawList& dl, DX dx, DY dy) {
    for (auto& cmd : dl.commands)
        translate_cmd(cmd, dx, dy);
}

void offset_subtree_y(LayoutNode& node, DY dy) {
    node.allocated.origin.y = Y{node.allocated.origin.y.raw() + dy.raw()};
    for (auto& child : node.children)
        offset_subtree_y(child, dy);
}

void push_geometry(SceneSnapshot& snap, WidgetId id, Rect rect, std::optional<Rect> clip) {
    snap.geometry.push_back({id, rect});
    snap.visible.push_back(narrow(clip, rect));
    snap.scale.push_back(1.f);
}

void push_entry(SceneSnapshot& snap, WidgetId id, Rect rect, DrawList dl,
                std::optional<Rect> clip) {
    push_geometry(snap, id, rect, clip);
    snap.draw_lists.push_back(std::make_shared<DrawList>(std::move(dl)));
    snap.z_order.push_back(static_cast<uint32_t>(snap.geometry.size() - 1));
}

void push_clip_open(SceneSnapshot& snap, WidgetId id, Rect area, std::optional<Rect> clip) {
    DrawList open;
    open.clip_push(area.origin, area.extent);
    push_entry(snap, id, area, std::move(open), clip);
}

void push_clip_pop(SceneSnapshot& snap) {
    DrawList close;
    close.clip_pop();
    push_entry(snap, 0, Rect{}, std::move(close));
}

void flatten_popup_draws(LayoutNode& node, SceneSnapshot& snap) {
    if (node.popup_draws.empty()) return;
    layout_detail::translate_draw_list(node.popup_draws, DX{node.allocated.origin.x.raw()}, DY{node.allocated.origin.y.raw()});
    snap.overlay_geometry.push_back({node.id, node.popup_draws.bounding_box()});
    for (auto& cmd : node.popup_draws.commands) snap.overlay.commands.push_back(std::move(cmd));
}

void flatten_table(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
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

void flatten_scrollable(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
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

bool overflows(const LayoutNode& node, Rect bounds) {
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

void flatten_page(LayoutNode& page, SceneSnapshot& snap, std::optional<Rect> clip) {
    if (!overflows(page, page.allocated)) return layout_flatten(page, snap, clip);
    push_clip_open(snap, 0, page.allocated);
    layout_flatten(page, snap, narrow(clip, page.allocated));
    push_clip_pop(snap);
}

void collect_rects(const LayoutNode& node, const input::Placed& place, Point board, RectsById& out) {
    out.emplace_back(node.id, place.to_window(Rect{Point{} + (node.allocated.origin - board), node.allocated.extent}));
    for (auto& child : node.children) collect_rects(child, place, board, out);
}

RectsById board_rects(const LayoutNode& board) {
    RectsById out;
    for (std::size_t i = 0; i < board.children.size(); ++i)
        collect_rects(board.children[i], input::Placed{Rect{}, i == 0 ? 1.f : board.board_scale}, board.allocated.origin, out);
    std::ranges::stable_sort(out, {}, &std::pair<WidgetId, Rect>::first);
    return out;
}

std::optional<Rect> rect_of(const RectsById& rects, WidgetId id) {
    const auto it = std::ranges::lower_bound(rects, id, {}, &std::pair<WidgetId, Rect>::first);
    return it == rects.end() || it->first != id ? std::nullopt : std::optional{it->second};
}

void flatten_board_draw(const LayoutNode& board, const BoardDraw& draw, const RectsById& rects, SceneSnapshot& snap) {
    if (!draw) return;
    DrawList dl;
    draw(dl, [&rects](WidgetId id) { return rect_of(rects, id); }, board.board_scale);
    translate_draw_list(dl, DX{board.allocated.origin.x.raw()}, DY{board.allocated.origin.y.raw()});
    // The board's own drawing may push clips of its own; a push nested in another one of this
    // list is resolved here, while this build still owns the list alone.
    resolve_nested_clips(dl);
    push_entry(snap, 0, board.allocated, std::move(dl));
}

bool shows_in(Rect r, Rect visible) {
    const Rect seen = r.intersect(visible);
    return seen.extent.w.raw() > 0 && seen.extent.h.raw() > 0;
}

void flatten_node_draws(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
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

void flatten_overlays(LayoutNode& node, SceneSnapshot& snap) {
    if (node.overlay_draws.empty()) return;
    DX dx{node.allocated.origin.x.raw()};
    DY dy{node.allocated.origin.y.raw()};
    layout_detail::translate_draw_list(node.overlay_draws, dx, dy);
    snap.overlay_geometry.push_back({node.id, node.overlay_draws.bounding_box()});
    for (auto& cmd : node.overlay_draws.commands)
        snap.overlay.commands.push_back(std::move(cmd));
}

void flatten_cards(LayoutNode& board, SceneSnapshot& snap, Rect inside) {
    for (std::size_t i = 1; i < board.children.size(); ++i)
        if (shows_in(board.children[i].allocated, inside)) layout_flatten(board.children[i], snap, inside);
}

void flatten_board(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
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

} // namespace prism::ui::layout_detail

namespace prism::ui {

Rect layout_detail::card_rect(const LayoutNode& board, std::size_t i, Rect area) {
    const Point p = i < board.board_points.size() ? board.board_points[i] : Point{X{0}, Y{0}};
    return {area.origin + Offset{DX{p.x.raw()}, DY{p.y.raw()}}, natural_size(board.children[i + 1].hint)};
}

Rect layout_detail::layer_rect(const LayoutNode& node, std::size_t i, Rect area) {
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

void layout_measure(LayoutNode& node, LayoutAxis parent_axis) {
    if (node.measured_axis == parent_axis) return;   // kept from the last publish, unchanged
    layout_detail::measure_node(node, parent_axis);
    node.measured_axis = parent_axis;
}

SizeHint layout_detail::said_size(const LayoutNode& node, LayoutAxis parent_axis) {
    const bool horiz = parent_axis == LayoutAxis::Horizontal;
    const auto along = horiz ? node.canvas_min_width : node.canvas_min_height;
    const auto across = horiz ? node.canvas_min_height : node.canvas_min_width;
    // Of a said height only, it takes the width there is and no more height, whatever rows and columns it is in.
    const auto wants = node.canvas_min_width.has_value() == node.canvas_min_height.has_value() ? ExpandAxis::None
                     : axis_flag(node.canvas_min_width ? LayoutAxis::Vertical : LayoutAxis::Horizontal);
    return {.preferred = along.value_or(0), .cross = across.value_or(0), .expand = !along, .expand_axis = wants};
}

void layout_detail::measure_node(LayoutNode& node, LayoutAxis parent_axis) {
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

void layout_arrange(LayoutNode& node, Rect available) {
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

void layout_flatten(LayoutNode& node, SceneSnapshot& snap, std::optional<Rect> clip) {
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
