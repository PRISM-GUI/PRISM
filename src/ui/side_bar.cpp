#include <prism/ui/side_bar.hpp>

#include <prism/delegates/busy_ring.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>

namespace prism::ui {

using namespace side_bar_detail;

float side_bar_thickness(const Theme& theme) { return line_height(theme.measurer, font_size) + 10.f; }

namespace {
bool has_icon(const SideBar& bar, std::size_t i) { return i < bar.icons.size() && !bar.icons[i].empty(); }
} // namespace

std::vector<std::pair<float, float>> side_tab_spans(const SideBar& bar, const Theme& theme) {
    std::vector<std::pair<float, float>> spans;
    float at = lead;
    for (std::size_t i = 0; i < bar.titles.size(); ++i) {
        float length = text_width(theme.measurer, bar.titles[i], font_size) + 2.f * padding +
                       (has_icon(bar, i) ? icon_slot : 0.f);
        spans.emplace_back(at, at + length);
        at += length + gap;
    }
    return spans;
}

Size side_bar_size(const SideBar& bar, const Theme& theme) {
    auto spans = side_tab_spans(bar, theme);
    float along = spans.empty() ? 0.f : spans.back().second + lead;
    float across = side_bar_thickness(theme);
    return runs_down(bar.side) ? Size{Width{across}, Height{along}} : Size{Width{along}, Height{across}};
}

namespace {
float along(DockSide side, Point at) { return runs_down(side) ? at.y.raw() : at.x.raw(); }

// Tab span [from, to) as a rectangle in the bar.
Rect face(DockSide side, std::pair<float, float> span, float thickness) {
    float length = span.second - span.first;
    return runs_down(side) ? Rect{Point{X{0}, Y{span.first}}, Size{Width{thickness}, Height{length}}}
                           : Rect{Point{X{span.first}, Y{0}}, Size{Width{length}, Height{thickness}}};
}

// The open tab's mark: a line along its side facing the dock.
Rect accent(DockSide side, Rect f) {
    constexpr float w = 2.f;
    switch (side) {
    case DockSide::Left: return {Point{f.origin.x + DX{f.extent.w.raw() - w}, f.origin.y}, Size{Width{w}, f.extent.h}};
    case DockSide::Right: return {f.origin, Size{Width{w}, f.extent.h}};
    case DockSide::Top: return {Point{f.origin.x, f.origin.y + DY{f.extent.h.raw() - w}}, Size{f.extent.w, Height{w}}};
    case DockSide::Bottom: break;
    }
    return {f.origin, Size{f.extent.w, Height{w}}};
}

// Left: read from the bottom up; right: from the top down.
float angle_of(DockSide side) { return side == DockSide::Left ? 90.f : side == DockSide::Right ? -90.f : 0.f; }

// `f`'s centre, moved `by` along the bar towards the end of its title.
Point centre_moved(DockSide side, const Rect& f, float by) {
    const Point c = f.center();
    if (!runs_down(side)) return {c.x + DX{by}, c.y};
    return {c.x, c.y + DY{side == DockSide::Left ? -by : by}};
}

// The icon, upright on every side, then the title.
void draw_label(DrawList& dl, const SideBar& bar, std::size_t i, const Rect& f, Color ink, Color dot, WidgetNode& node) {
    const bool icon = has_icon(bar, i);
    if (icon) {
        const float along = runs_down(bar.side) ? f.extent.h.raw() : f.extent.w.raw();
        dl.text(bar.icons[i], centre_moved(bar.side, f, padding + icon_size / 2.f - along / 2.f), icon_size, ink, 0.f,
                TextAnchor::Center);
    }
    if (const bool busy = std::ranges::contains(bar.busy, i); busy || std::ranges::contains(bar.news, i)) {   // on the icon's corner; without one, before the title
        const float size = runs_down(bar.side) ? f.extent.h.raw() : f.extent.w.raw();
        const Point at = centre_moved(bar.side, f, (icon ? padding + icon_size / 2.f : padding / 2.f) - size / 2.f);
        const Point center = icon ? Point{at.x + DX{7.f}, at.y - DY{6.f}} : at;
        if (busy) busy_ring::draw(dl, center, dot, node);
        else dl.circle(center, 3.f, dot);
    }
    dl.text(bar.titles[i], centre_moved(bar.side, f, icon ? icon_slot / 2.f : 0.f), font_size, ink, angle_of(bar.side),
            TextAnchor::Center);
}
} // namespace

std::optional<std::size_t> side_tab_at(const SideBar& bar, const Theme& theme, Point at) {
    auto spans = side_tab_spans(bar, theme);
    float a = along(bar.side, at);
    for (std::size_t i = 0; i < spans.size(); ++i)
        if (a >= spans[i].first && a < spans[i].second) return i;
    return std::nullopt;
}

std::size_t side_tab_slot(const SideBar& bar, const Theme& theme, Point at) {
    auto spans = side_tab_spans(bar, theme);
    float a = along(bar.side, at);
    for (std::size_t i = 0; i < spans.size(); ++i)
        if (a < (spans[i].first + spans[i].second) / 2.f) return i;
    return spans.size();
}

Rect side_tab_marker(const SideBar& bar, const Theme& theme, std::size_t slot) {
    auto spans = side_tab_spans(bar, theme);
    float a = spans.empty() ? lead : slot < spans.size() ? spans[slot].first - gap / 2.f : spans.back().second + gap / 2.f;
    float t = side_bar_thickness(theme);
    constexpr float w = 2.f;
    return runs_down(bar.side) ? Rect{Point{X{0}, Y{a - w / 2.f}}, Size{Width{t}, Height{w}}}
                               : Rect{Point{X{a - w / 2.f}, Y{0}}, Size{Width{w}, Height{t}}};
}

void Widget<SideBar>::record(DrawList& dl, const Field<SideBar>& field, WidgetNode& node) {
    const auto& bar = field.get();
    const auto& t = *node.theme;
    const float thickness = side_bar_thickness(t);
    const bool pointer_on = node_vs(node).hovered;
    node.tooltip_at = [&field](const WidgetNode& n, Point at) {
        const auto& says = field.get().says;
        const auto i = side_tab_at(field.get(), *n.theme, at);
        return i && *i < says.size() ? says[*i] : std::string{};
    };
    dl.filled_rect(Rect{Point{X{0}, Y{0}}, side_bar_size(bar, t)}, t.tab_bar_bg);
    auto spans = side_tab_spans(bar, t);
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const Rect f = face(bar.side, spans[i], thickness);
        const bool open = bar.open == i;
        if (open) dl.filled_rect(f, t.tab_active_bg);
        else if (pointer_on && bar.hovered == i) delegate_detail::fill_box(dl, f, t.surface_hover, t.corner_radius);
        if (open) dl.filled_rect(accent(bar.side, f), t.tab_accent);
        draw_label(dl, bar, i, f, open ? t.tab_text_active : t.tab_text, t.tab_accent, node);
    }
}

void Widget<SideBar>::handle_input(Field<SideBar>& field, const InputEvent& ev, WidgetNode& node) {
    const auto& t = *node.theme;
    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        auto over = side_tab_at(field.get(), t, mm->position);
        if (over == field.get().hovered) return;
        auto bar = field.get();
        bar.hovered = over;
        field.set(std::move(bar));
        return;
    }
    // On the press, not the click: the press is what closes the open panel when it lands outside
    // it, and this tab decides first whether its own panel stays open.
    auto* mb = std::get_if<MouseButton>(&ev);
    if (!mb || !mb->pressed || mb->button != buttons::left) return;
    auto tab = side_tab_at(field.get(), t, mb->position);
    if (!tab) return;
    auto bar = field.get();
    bar.open = bar.open == tab ? std::nullopt : tab;
    field.set(std::move(bar));
}

} // namespace prism::ui
