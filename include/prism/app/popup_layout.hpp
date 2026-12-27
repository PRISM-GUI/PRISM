#pragma once

#include <prism/app/layout_writeback.hpp>
#include <prism/app/widget_tree_layout.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/layout.hpp>
#include <prism/ui/popup_place.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

// The content of a popup that holds widgets (doc/design/popup-content.md): laid out on a card
// of its own and drawn into the window's overlay. WidgetTree::build_snapshot calls these.
namespace prism::app::widget_detail {
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;

struct PopupLayout {
    WidgetNode* anchor;
    LayoutNode content;
    Rect card;   // window coordinates
    bool viewport_moved = false;   // see update_scroll_state_of
};

inline constexpr float popup_pad = 16.f;      // between the card's edge and its content
inline constexpr float popup_margin = 24.f;   // kept free between the card and the window edge

// Never in a subtree whose layout was kept (link_layout_cache).
inline WidgetNode* find_open_popup(WidgetNode& node) {
    if (node.layout_reusable || is_hidden(node)) return nullptr;
    if (node.popup_builder && !node.children.empty()) return &node;
    for (auto& c : node.children)
        if (auto* p = find_open_popup(c)) return p;
    return nullptr;
}

// Where the widget is on screen, and at what zoom: its place in the layout, moved up by every
// scrolled container above it and zoomed by the board card it is in, as layout_flatten draws it.
inline std::optional<input::Placed> anchor_place(const LayoutNode& node, WidgetId id, DY scrolled = DY{0},
                                                 const ViewTransform& view = {}) {
    if (node.id == id)
        return input::Placed{view.apply(Rect{Point{node.allocated.origin.x, node.allocated.origin.y - scrolled},
                                             node.allocated.extent}),
                             view.scale};
    for (std::size_t i = 0; i < node.children.size(); ++i)
        if (auto p = anchor_place(node.children[i], id, scrolled + node.scroll_offset, child_view(node, i, scrolled, view)))
            return p;
    return std::nullopt;
}

// A list or table asks for no height of its own: it takes what is left. A card sized to its
// content would leave it none, so the card makes room for the rows, stacked as laid out.
// simplify: a frame around a list is not counted; count it when a popup holds one.
inline float rows_height(const LayoutNode& n) {
    using K = LayoutNode::Kind;
    if (n.kind == K::VirtualList) return n.scroll_content_h.raw();
    if (n.kind == K::Table) return n.table_header_h.raw() + n.scroll_content_h.raw();
    if (n.kind == K::Tabs && !n.as_tall_as_page && n.children.size() >= 2)
        return n.children[0].hint.cross + n.children[1].hint.preferred + rows_height(n.children[1]);
    float sum = 0, most = 0;
    for (auto& c : n.children) {
        sum += rows_height(c);
        most = std::max(most, rows_height(c));
    }
    return n.kind == K::Column ? sum : n.kind == K::Row ? most : 0.f;
}

inline bool holds_rows(const LayoutNode& n) {
    using K = LayoutNode::Kind;
    return n.kind == K::VirtualList || n.kind == K::Table || std::ranges::any_of(n.children, holds_rows);
}

// Tabs too take what is left: here they are as tall as the page shown, unless it is a list that scrolls by itself.
inline void size_tabs_to_page(LayoutNode& n) {
    n.as_tall_as_page = n.kind == LayoutNode::Kind::Tabs && !holds_rows(n);
    for (auto& c : n.children) size_tabs_to_page(c);
}

// The least width that measured content can do with: its texts wrap.
inline float narrowest(const LayoutNode& n) {
    using K = LayoutNode::Kind;
    const float wide = n.hint.cross;
    if (n.kind == K::Leaf) return n.gives_way == GivesWay::Wraps ? std::min(wide, layout_detail::min_given_width) : wide;
    if (n.kind == K::Row) {
        float spare = 0.f;
        for (auto& c : n.children) spare += layout_detail::can_lose(c, GivesWay::Wraps);
        return wide - spare;
    }
    if (n.kind == K::Tabs && n.children.size() >= 2)
        return std::max(n.children[0].hint.preferred, narrowest(n.children[1]));
    if (n.kind != K::Column && n.kind != K::Scroll) return wide;
    float widest = 0.f, needed = 0.f;
    for (auto& c : n.children) {
        widest = std::max(widest, c.hint.cross);
        needed = std::max(needed, narrowest(c));
    }
    return wide - widest + needed;   // and its frame
}

// As wide as its content, but a text makes it no wider than the popup asks to be: it wraps there.
inline float card_width(const LayoutNode& content, float asked) {
    const float wraps_at = std::max(asked, Popup{}.min_width.raw());
    return std::clamp(content.hint.cross + 2 * popup_pad, asked, std::max(wraps_at, narrowest(content) + 2 * popup_pad));
}

// Content that needs more than `room` scrolls in it, the popup's content node keeping how far; less shows as it is.
inline void scroll_if_taller(LayoutNode& content, WidgetNode& kept, float room) {
    if (content.hint.preferred <= room) {
        if (auto* ss = kept.find_state<ScrollState>()) *ss = {};
        return;
    }
    LayoutNode column = std::move(content);
    content = {};
    content.kind = LayoutNode::Kind::Scroll;
    content.id = std::exchange(column.id, 0);
    content.source = std::exchange(column.source, nullptr);
    content.theme = column.theme;
    content.hint = column.hint;
    content.scroll_offset = ensure_scroll_state(kept).offset_y;
    content.children.push_back(std::move(column));
}

// The open popup's content, measured, given a card (a modal one centred, a non-modal one
// next to its anchor, both within the window) and arranged in it. Also sets the anchor's
// popup_area, which routing reads.
inline std::optional<PopupLayout> layout_popup(WidgetNode& root, const LayoutNode& main, Size window, const Theme& theme) {
    WidgetNode* anchor = find_open_popup(root);
    if (!anchor) return std::nullopt;
    PopupLayout p{anchor, {}, {}};
    auto& content_wn = anchor->children.front();
    p.content.kind = LayoutNode::Kind::Column;
    p.content.id = content_wn.id;
    p.content.source = &content_wn;
    p.content.theme = &theme;
    for (auto& c : content_wn.children) build_layout(c, p.content);
    size_tabs_to_page(p.content);
    layout_measure(p.content, LayoutAxis::Vertical);
    float max_w = std::max(0.f, window.w.raw() - 2 * popup_margin);
    float max_h = std::max(0.f, window.h.raw() - 2 * popup_margin);
    Size size{Width{std::min(max_w, card_width(p.content, anchor->popup_min_width.raw()))},
              Height{std::min(max_h, std::max(anchor->popup_min_height.raw(),
                                              p.content.hint.preferred + rows_height(p.content) + 2 * popup_pad))}};
    scroll_if_taller(p.content, content_wn, size.h.raw() - 2 * popup_pad);
    // The card is at natural size even next to an anchor in a zoomed card, as everything that
    // pops up from a widget is (WidgetNode's in_popup).
    const Point at = anchor_place(main, anchor->id).value_or(input::Placed{}).rect.origin;
    const float left = window.h.raw() - size.h.raw();
    const float top = anchor->popup_near_top ? std::min(std::max(popup_margin, window.h.raw() / 10.f), left / 2) : left / 2;
    p.card = anchor->popup_modal
        ? Rect{Point{X{(window.w.raw() - size.w.raw()) / 2}, Y{top}}, size}
        : place_popup(size, Rect{at, Size{Width{0}, Height{0}}}, window);
    layout_arrange(p.content, Rect{Point{p.card.origin.x + DX{popup_pad}, p.card.origin.y + DY{popup_pad}},
                                   Size{size.w - Width{2 * popup_pad}, size.h - Height{2 * popup_pad}}});
    p.viewport_moved = update_scroll_state(p.content);
    anchor->popup_area = Rect{Point{} + (p.card.origin - at), p.card.extent};   // in the anchor's popup coordinates
    return p;
}

// Into the overlay, which draws after and is hit-tested before the window's widgets:
// a scrim behind a modal popup, the card, then the content clipped to the card.
inline void flatten_popup(PopupLayout& p, SceneSnapshot& snap, const Theme& theme) {
    if (p.anchor->popup_modal) snap.overlay.filled_rect(Rect{Point{X{0}, Y{0}}, snap.viewport}, theme.scrim);
    // A card has always been rounded; a theme with a radius of its own (the modern looks) sets how
    // much, and the classic looks keep the 8 they have always had.
    const float radius = theme.corner_radius > 0.f ? theme.corner_radius : 8.f;
    snap.overlay.rounded_rect(p.card, theme.popup_bg, radius);
    snap.overlay.rounded_rect(p.card, theme.popup_border, radius, 1.f);
    snap.overlay_geometry.push_back({p.anchor->id, p.card});   // the card's own background

    SceneSnapshot content;
    content.viewport = snap.viewport;
    DrawList open_clip, close_clip;
    open_clip.clip_push(p.card.origin, p.card.extent);
    close_clip.clip_pop();
    layout_detail::push_entry(content, 0, Rect{}, std::move(open_clip));
    layout_flatten(p.content, content, p.card);
    layout_detail::push_entry(content, 0, Rect{}, std::move(close_clip));
    resolve_clips(content);   // nested clips (a scroll area) cut to the card

    for (auto idx : content.z_order)
        if (content.draw_lists[idx])
            for (const auto& cmd : content.draw_lists[idx]->commands) snap.overlay.commands.push_back(cmd);
    for (std::size_t i = 0; i < content.geometry.size(); ++i) {
        const Rect& visible = content.visible[i];   // already cut to the card
        const WidgetId id = content.geometry[i].first;
        if (id == 0) continue;
        snap.overlay_placed.push_back(content.geometry[i]);   // also what takes no room: a right-click menu opens from its place
        if (visible.extent.w.raw() > 0 && visible.extent.h.raw() > 0) snap.overlay_geometry.push_back({id, visible});
    }
    for (const auto& cmd : content.overlay.commands) snap.overlay.commands.push_back(cmd);
    for (auto& g : content.overlay_geometry) snap.overlay_geometry.push_back(g);
    for (auto& g : content.scrollbar_geometry) snap.scrollbar_geometry.push_back(g);
}

} // namespace prism::app::widget_detail
