#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/dock.hpp>
#include <prism/ui/layout.hpp>
#include <prism/ui/node.hpp>

#include <optional>

// What a drag inside the app draws on top of the window (doc/design/drag-and-docking.md): the
// marker on the target under the pointer, and the dragged widget following it. Pure geometry;
// WidgetTree::draw_drag calls these with its drag state.
namespace prism::app::drag_draw {
using namespace prism::render;
using namespace prism::ui;

// The part of a draw command inside `area`: a rectangle cut to it, text whose origin is in it;
// nothing for the rest (lines, clips, what lies outside).
inline std::optional<DrawCmd> cut_to(const DrawCmd& cmd, Rect area) {
    return std::visit([&](const auto& c) -> std::optional<DrawCmd> {
        if constexpr (requires { c.rect; }) {
            float x0 = std::max(c.rect.origin.x.raw(), area.origin.x.raw());
            float x1 = std::min(c.rect.origin.x.raw() + c.rect.extent.w.raw(), area.origin.x.raw() + area.extent.w.raw());
            if (x1 <= x0) return std::nullopt;
            auto cut = c;
            cut.rect = Rect{Point{X{x0}, c.rect.origin.y}, Size{Width{x1 - x0}, c.rect.extent.h}};
            return cut;
        } else if constexpr (requires { c.origin; }) {
            return area.contains(c.origin) ? std::optional<DrawCmd>{c} : std::nullopt;
        } else {
            return std::nullopt;
        }
    }, cmd);
}

// The dragged widget as it follows the pointer: its draws (only those in `area`, the part
// dragged, if there is one), moved so they start at `at`, and faded.
inline DrawList ghost(const DrawList& source, std::optional<Rect> area, Point at) {
    DrawList out;
    for (const auto& c : source.commands)
        if (!area) out.commands.push_back(c);
        else if (auto kept = cut_to(c, *area)) out.commands.push_back(*kept);
    layout_detail::translate_draw_list(out, DX{at.x.raw()}, DY{at.y.raw()});
    fade(out, 0.6f);
    return out;
}

// The part of `r` a panel dropped on `zone` would take (half of it for an edge).
inline Rect zone_area(Rect r, DockZone zone) {
    float w = r.extent.w.raw(), h = r.extent.h.raw();
    switch (zone) {
    case DockZone::Middle: return r;
    case DockZone::Left: return {r.origin, Size{Width{w / 2}, r.extent.h}};
    case DockZone::Right: return {Point{r.origin.x + DX{w / 2}, r.origin.y}, Size{Width{w / 2}, r.extent.h}};
    case DockZone::Top: return {r.origin, Size{r.extent.w, Height{h / 2}}};
    case DockZone::Bottom: return {Point{r.origin.x, r.origin.y + DY{h / 2}}, Size{r.extent.w, Height{h / 2}}};
    }
    return r;
}

// Where `pointer` (window coordinates) is in a target drawn at `r`: a drop's place there.
inline DropPlace place_in(Rect r, Point pointer) {
    return {Point{X{pointer.x.raw() - r.origin.x.raw()}, Y{pointer.y.raw() - r.origin.y.raw()}}, r.extent};
}

// The face of a guide button: a light plate, lit in the accent when the pointer is on it, and the
// window inside it, outlined. Returns that window, which the caller fills.
inline Rect button_face(DrawList& dl, Rect r, bool lit, Color accent) {
    auto surface = Color::rgba(250, 250, 252, 235);
    auto ink = lit ? Color::rgba(255, 255, 255) : accent;
    dl.rounded_rect(r, lit ? accent : surface, 4.f);
    dl.rounded_rect(r, accent, 4.f, 1.f);
    float inset = r.extent.w.raw() / 5.f;
    Rect window{Point{r.origin.x + DX{inset}, r.origin.y + DY{inset}},
                Size{Width{r.extent.w.raw() - 2 * inset}, Height{r.extent.h.raw() - 2 * inset}}};
    dl.rect_outline(window, ink, 1.25f);
    return window;
}

// One button of a guide: a rounded square, the side it docks to filled; lit (in the accent) when
// the pointer is on it.
inline void guide_button(DrawList& dl, Rect r, DockZone zone, bool lit, Color accent) {
    auto ink = lit ? Color::rgba(255, 255, 255) : accent;
    auto window = button_face(dl, r, lit, accent);
    if (zone != DockZone::Middle) dl.filled_rect(zone_area(window, zone), ink);
}

// The cross's bounds grown by a margin: a light plate behind the buttons, so they read over
// whatever the group shows.
inline void guide_plate(DrawList& dl, Rect r, Size group, Color accent) {
    auto buttons = ui::dock_guide(group);
    Rect left = buttons[1].second, right = buttons[2].second, top = buttons[3].second, bottom = buttons[4].second;
    float pad = left.extent.w.raw() / 4.f;
    float x0 = left.origin.x.raw() - pad, x1 = right.origin.x.raw() + right.extent.w.raw() + pad;
    float y0 = top.origin.y.raw() - pad, y1 = bottom.origin.y.raw() + bottom.extent.h.raw() + pad;
    Rect plate{Point{r.origin.x + DX{x0}, r.origin.y + DY{y0}}, Size{Width{x1 - x0}, Height{y1 - y0}}};
    auto edge = accent;
    edge.a = 90;
    dl.rounded_rect(plate, Color::rgba(250, 250, 252, 200), 8.f);
    dl.rounded_rect(plate, edge, 8.f, 1.f);
}

// A group's guide: a plate, and the five buttons on it (ui::dock_guide), the one the pointer
// is on lit.
// `buttons_only`: a button is lit only under the pointer (a floating card docks on a button and
// nowhere else); otherwise the zone a drop there would take is.
inline void guide(DrawList& dl, Rect r, DropPlace at, Color accent, bool buttons_only = false) {
    std::optional<DockZone> over = ui::dock_zone(at);
    if (buttons_only && !std::ranges::any_of(ui::dock_guide(at.size), [&](const auto& b) { return b.second.contains(at.at); }))
        over.reset();
    guide_plate(dl, r, at.size, accent);
    for (auto& [zone, local] : ui::dock_guide(at.size)) {
        Rect button{Point{r.origin.x + DX{local.origin.x.raw()}, r.origin.y + DY{local.origin.y.raw()}}, local.extent};
        guide_button(dl, button, zone, zone == over, accent);
    }
}

// A side bar button: a guide button whose window has a thin strip on that edge with a small tab
// out of it, where an edge button fills half the window.
inline void side_bar_button(DrawList& dl, Rect r, ui::DockSide side, bool lit, Color accent) {
    auto ink = lit ? Color::rgba(255, 255, 255) : accent;
    auto window = button_face(dl, r, lit, accent);
    float x0 = window.origin.x.raw(), y0 = window.origin.y.raw();
    float w = window.extent.w.raw(), h = window.extent.h.raw();
    float strip = w / 6.f, tab = h / 3.f;
    auto box = [&](float x, float y, float bw, float bh) {
        dl.filled_rect(Rect{Point{X{x}, Y{y}}, Size{Width{bw}, Height{bh}}}, ink);
    };
    switch (side) {
    case ui::DockSide::Left: box(x0, y0, strip, tab); break;
    case ui::DockSide::Right: box(x0 + w - strip, y0, strip, tab); break;
    case ui::DockSide::Top: box(x0, y0, tab, strip); break;
    case ui::DockSide::Bottom: box(x0, y0 + h - strip, tab, strip); break;
    }
}

// A dock's edge guide: the four edge buttons (ui::dock_edge_guide) and the four side bar ones
// beside them (ui::dock_side_bar_guide), the one under the pointer lit.
inline void edge_guide(DrawList& dl, Rect r, Point pointer, Color accent) {
    const DropPlace drop = place_in(r, pointer);
    auto place = [&](Rect local) {
        return Rect{Point{r.origin.x + DX{local.origin.x.raw()}, r.origin.y + DY{local.origin.y.raw()}}, local.extent};
    };
    auto over = ui::dock_edge_zone(drop);
    for (auto& [zone, local] : ui::dock_edge_guide(r.extent)) guide_button(dl, place(local), zone, over == zone, accent);
    auto over_bar = ui::dock_side_bar_zone(drop);
    for (auto& [side, local] : ui::dock_side_bar_guide(r.extent))
        side_bar_button(dl, place(local), side, over_bar == side, accent);
}

// The area a drop would take: shaded in the accent, outlined.
inline void preview(DrawList& dl, Rect area, Color accent) {
    auto shade = accent;
    shade.a = 60;
    dl.filled_rect(area, shade);
    dl.rect_outline(area, accent, 2.f);
}

// A dock group under a dragged panel: the area the panel would take (ui/dock.hpp).
inline void dock_zone(DrawList& dl, Rect r, Point pointer, Color accent) {
    preview(dl, zone_area(r, ui::dock_zone(place_in(r, pointer))), accent);
}

// The thin strip along `side` of `r` where a side bar would sit.
inline Rect side_strip(Rect r, ui::DockSide side) {
    constexpr float t = 24.f;
    float w = r.extent.w.raw(), h = r.extent.h.raw();
    switch (side) {
    case ui::DockSide::Left: return {r.origin, Size{Width{t}, Height{h}}};
    case ui::DockSide::Right: return {Point{r.origin.x + DX{w - t}, r.origin.y}, Size{Width{t}, Height{h}}};
    case ui::DockSide::Top: return {r.origin, Size{Width{w}, Height{t}}};
    case ui::DockSide::Bottom: return {Point{r.origin.x, r.origin.y + DY{h - t}}, Size{Width{w}, Height{t}}};
    }
    return r;
}

// A dock under a dragged panel: the whole side an edge button would give it, or an outline while
// the pointer is between the buttons (nothing there is a drop of its own).
inline void dock_edge_marker(DrawList& dl, Rect r, Point pointer, Color accent) {
    const DropPlace place = place_in(r, pointer);
    if (auto bar = ui::dock_side_bar_zone(place)) return preview(dl, side_strip(r, *bar), accent);
    auto side = ui::dock_edge_zone(place);
    if (!side) return dl.rect_outline(r, accent, 2.f);
    preview(dl, zone_area(r, *side), accent);
}

// The guide of a dock group under the pointer, drawn last, over the dragged panel, as docking
// libraries do: the button under the pointer stays in sight.
inline void drop_guide(DrawList& dl, Rect r, Point pointer, const DragRole& role, Color accent, bool buttons_only = false) {
    if (role.zones) guide(dl, r, place_in(r, pointer), accent, buttons_only);
}

// A target that would take what is dragged (DragRole::hint_targets): a faint wash of the accent.
inline void hint(DrawList& dl, Rect r, Color accent) {
    accent.a = 40;
    dl.filled_rect(r, accent);
}

// Where a drop on target `r` would land: a dock group's zone, a line on the nearer edge of a
// list or tree row (an outline on a tree folder's middle), or an outline around anything else.
inline void drop_marker(DrawList& dl, Rect r, Point pointer, const DragRole& role, Color accent) {
    if (role.zones) return dock_zone(dl, r, pointer, accent);
    if (role.edge_zones) return dock_edge_marker(dl, r, pointer, accent);
    float y_in = pointer.y.raw() - r.origin.y.raw(), h = r.extent.h.raw();
    bool inside = role.inside_middle && y_in > h * 0.25f && y_in < h * 0.75f;
    if (!role.between || inside) return dl.rect_outline(r, accent, 2.f);
    Y y = y_in > h / 2 ? r.origin.y + DY{h} : r.origin.y;
    dl.line(Point{r.origin.x, y}, Point{r.origin.x + DX{r.extent.w.raw()}, y}, accent, 2.f);
}

} // namespace prism::app::drag_draw
