#include <prism/delegates/tabs_delegates.hpp>

#include <prism/delegates/busy_ring.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>

namespace prism::ui {

namespace tabs_detail {

namespace {
constexpr float close_w = 16.f, close_gap = 4.f;   // a close button, and the space before it
constexpr float icon_gap = 6.f;                    // between a tab's icon and its title

bool has_close(const TabBarEditState& es, size_t i) { return es.close && es.closable && es.closable(i); }

// A close button: an x of two lines, on a hover shade when the pointer is on it.
void draw_close(DrawList& dl, X x0, bool hovered, Color ink, const Theme& t) {
    const float cx = x0.raw() + close_w / 2.f, cy = tab_h.raw() / 2.f, arm = 3.5f;
    if (hovered) dl.rounded_rect(Rect{Point{x0, Y{cy - close_w / 2.f}}, Size{Width{close_w}, Height{close_w}}}, t.surface_hover, 3.f);
    dl.line(Point{X{cx - arm}, Y{cy - arm}}, Point{X{cx + arm}, Y{cy + arm}}, ink, 1.5f);
    dl.line(Point{X{cx - arm}, Y{cy + arm}}, Point{X{cx + arm}, Y{cy - arm}}, ink, 1.5f);
}
constexpr float detach_w = 20.f, detach_margin = 6.f;

// A detach button: a window with a smaller one stepping out of its corner.
void draw_detach(DrawList& dl, X x0, Color ink) {
    const float y0 = (tab_h.raw() - 10.f) / 2.f;
    dl.rect_outline(Rect{Point{x0 + DX{3.f}, Y{y0 + 3.f}}, Size{Width{9.f}, Height{9.f}}}, ink, 1.f);
    dl.rect_outline(Rect{Point{x0 + DX{8.f}, Y{y0 - 1.f}}, Size{Width{9.f}, Height{9.f}}}, ink, 1.f);
}
// An auto-hide button: a window with its left side filled, a side bar.
void draw_auto_hide(DrawList& dl, X x0, Color ink) {
    const float y0 = (tab_h.raw() - 10.f) / 2.f;
    dl.rect_outline(Rect{Point{x0 + DX{5.f}, Y{y0}}, Size{Width{10.f}, Height{10.f}}}, ink, 1.f);
    dl.filled_rect(Rect{Point{x0 + DX{5.f}, Y{y0}}, Size{Width{3.f}, Height{10.f}}}, ink);
}
// The arrow that moves the tabs of a crowded bar; `side`: -1 points left, 1 right.
void draw_arrow(DrawList& dl, X x0, float side, Color ink) {
    const float cx = x0.raw() + detach_w / 2.f, cy = tab_h.raw() / 2.f;
    const Point tip{X{cx + side * 2.5f}, Y{cy}};
    dl.line(Point{X{cx - side * 2.f}, Y{cy - 4.5f}}, tip, ink, 1.5f);
    dl.line(tip, Point{X{cx - side * 2.f}, Y{cy + 4.5f}}, ink, 1.5f);
}

// How far the tabs are moved: no further than their ends, and with the selected one in sight
// when it, the tabs or the room for them changed since the last time.
void keep_in_sight(TabBarEditState& es, size_t selected, const std::vector<Width>& widths, float tabs, float strip) {
    es.tabs_w = tabs;
    es.max_scroll = std::max(0.f, tabs - strip);
    const TabBarEditState::InSight now{selected, strip, tabs};
    float scroll = es.scroll.raw();
    if (es.kept_in_sight != now && selected < widths.size()) {
        float left = 0.f;
        for (size_t i = 0; i < selected; ++i) left += widths[i].raw();
        const float right = left + widths[selected].raw(), next = tab_padding.raw();   // a bit of the next tab: there is more
        scroll = std::max(std::min(scroll, left - next), std::min(right + next, tabs) - strip);
    }
    es.kept_in_sight = now;
    es.scroll = DX{std::clamp(scroll, 0.f, es.max_scroll)};
}

bool within(std::pair<X, X> range, X x) { return x >= range.first && x < range.second; }

constexpr float wheel_step = 60.f;

bool scroll_tabs(WidgetNode& node, TabBarEditState& es, float by) {
    const DX to{std::clamp(es.scroll.raw() + by, 0.f, es.max_scroll)};
    if (to == es.scroll) return false;
    es.scroll = to;
    es.hovered_tab.reset();
    node.dirty = true;
    return true;
}
constexpr float underline_h = 3.f;

// The line the modern bar sits on, the whole width of the widget.
void draw_hairline(DrawList& dl, Width w, const Theme& t) {
    dl.filled_rect(Rect{Point{X{0}, Y{0}}, Size{w, tab_h}}, Color::rgba(0, 0, 0, 0));   // the bar's size
    dl.line(Point{X{0}, Y{tab_h.raw() - 0.5f}}, Point{X{w.raw()}, Y{tab_h.raw() - 0.5f}}, t.divider, 1.f);
}

// A hovered modern tab: a soft rounded shade inside its slot.
void draw_hover(DrawList& dl, Rect face, bool hovered, const Theme& t) {
    if (!hovered) return;
    const Rect shade{Point{face.origin.x + DX{2.f}, face.origin.y + DY{4.f}},
                     Size{Width{face.extent.w.raw() - 4.f}, Height{face.extent.h.raw() - 8.f}}};
    dl.rounded_rect(shade, t.surface_hover, t.corner_radius);
}

// The selected modern tab: a short rounded bar under its label, on the bar's bottom edge.
void draw_underline(DrawList& dl, X x0, Width label_w, const Theme& t) {
    const Rect mark{Point{x0, Y{tab_h.raw() - underline_h}}, Size{label_w, Height{underline_h}}};
    dl.rounded_rect(mark, t.tab_accent, underline_h / 2.f);
}
} // namespace

std::vector<std::string> shown_titles(const std::vector<std::string>& built, const std::vector<std::string>& titles) {
    std::vector<std::string> out = built;
    for (size_t i = 0; i < out.size() && i < titles.size(); ++i)
        if (!titles[i].empty()) out[i] = titles[i];
    return out;
}

Tone mark_of(const std::vector<std::pair<std::string, Tone>>& marks, std::string_view title) {
    const auto it = std::ranges::find(marks, title, &std::pair<std::string, Tone>::first);
    return it == marks.end() ? Tone::normal : it->second;
}

void tabs_record(DrawList& dl, WidgetNode& node, const std::vector<std::string>& built, const TabBar<>& tab_bar) {
    auto& vs = node_vs(node);
    auto& es = node.get_or_create<TabBarEditState>();
    auto& t = *node.theme;
    const size_t selected = tab_bar.selected;
    const auto& news = tab_bar.news;
    const auto& marks = tab_bar.marks;
    const auto names = shown_titles(built, tab_bar.titles);
    const auto of = [](const auto& by_tab, size_t i, auto none) { return i < by_tab.size() ? by_tab[i] : none; };

    std::vector<Width> widths;
    std::vector<float> icon_ws;
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string icon = of(tab_bar.icons, i, std::string{});
        icon_ws.push_back(icon.empty() ? 0.f : text_width(t.measurer, icon, tab_font_size) + icon_gap);
        widths.push_back(tab_padding * 2.f + Width{icon_ws[i] + text_width(t.measurer, names[i], tab_font_size)}
                         + Width{has_close(es, i) ? close_w + close_gap - tab_padding.raw() / 2.f : 0.f});
    }
    Width total_w{0};
    for (auto w : widths)
        total_w += w;

    // The modern looks (rounded) mark the selected tab with an underline over a hairline that
    // runs under the whole bar; the classic look fills the bar and the selected tab.
    const bool underline = t.corner_radius > 0.f;
    const Rect bar = delegate_detail::make_rect(X{0}, Y{0}, total_w, tab_h);
    if (underline) draw_hairline(dl, std::max(total_w, delegate_detail::widget_w(node)), t);
    else dl.filled_rect(bar, t.tab_bar_bg);

    const float room = node_allocated(node).w.raw();   // 0 before the first layout
    const float corner = detach_margin + (es.detach ? detach_w : 0.f) + (es.auto_hide ? detach_w : 0.f);
    const bool crowded = room > 0.f && total_w.raw() + (es.detach || es.auto_hide ? corner : 0.f) > room;
    const float strip = crowded ? std::max(0.f, room - corner - 2.f * detach_w) : total_w.raw();
    keep_in_sight(es, selected, widths, total_w.raw(), strip);
    es.strip_end = crowded ? std::optional{X{strip}} : std::nullopt;
    if (crowded) dl.clip_push(Point{X{0}, Y{0}}, Size{Width{strip}, tab_h});

    es.header_x_ranges.clear();
    es.header_x_ranges.reserve(names.size());
    es.close_x_ranges.assign(names.size(), {X{0}, X{0}});
    X x{-es.scroll.raw()};
    for (size_t i = 0; i < names.size(); ++i) {
        Width w = widths[i];
        es.header_x_ranges.push_back({x, x + DX{w.raw()}});

        bool is_selected = (i == selected);
        bool is_hovered = es.hovered_tab.has_value() && es.hovered_tab.value() == i;
        const Rect face = delegate_detail::make_rect(x, Y{0}, w, tab_h);
        if (underline) draw_hover(dl, face, is_hovered && !is_selected, t);
        else dl.filled_rect(face, is_selected ? t.tab_active_bg : is_hovered ? t.surface_hover : t.tab_bar_bg);

        auto text_color = is_selected ? t.tab_text_active : t.tab_text;
        const Tone tone = of(tab_bar.tones, i, Tone::normal);
        const auto toned = tone == Tone::normal ? text_color : tone_color(tone, t);
        const X words = x + DX{tab_padding.raw() + icon_ws[i]};
        if (icon_ws[i] > 0.f)
            dl.text(tab_bar.icons[i], delegate_detail::make_point(x + DX{tab_padding.raw()}, Y{8}), tab_font_size, toned);
        dl.text(names[i], delegate_detail::make_point(words, Y{8}), tab_font_size, icon_ws[i] > 0.f ? text_color : toned);

        if (const Tone mark = mark_of(marks, names[i]); mark != Tone::normal)   // in the padding: the tab keeps its width
            dl.circle(Point{X{x.raw() + tab_padding.raw() / 2.f}, Y{tab_h.raw() / 2.f}}, 3.f, tone_color(mark, t));

        // News: a dot, or a ring while something is at work; in the padding, or where the close button shows once the pointer is on the tab; the tab keeps its width.
        const bool busy = std::ranges::contains(tab_bar.busy, i), closable = has_close(es, i);
        const bool told = busy || std::ranges::contains(news, i);
        const auto tell = [&](X center) {
            const Point at{center, Y{tab_h.raw() / 2.f}};
            if (busy) busy_ring::draw(dl, at, t.tab_accent, node);
            else dl.circle(at, 3.f, t.tab_accent);
        };
        if (told && !closable) tell(words + DX{text_width(t.measurer, names[i], tab_font_size) + (busy ? 7.f : 5.f)});

        if (closable) {
            const X cx0 = x + DX{w.raw() - tab_padding.raw() / 2.f - close_w};
            if (told && !is_hovered) {   // no close button to press, as a finger would
                tell(cx0 + DX{close_w / 2.f});
            } else {
                es.close_x_ranges[i] = {cx0, cx0 + DX{close_w}};
                draw_close(dl, cx0, es.close_hovered && is_hovered, text_color, t);
            }
        }

        if (is_selected && underline)
            draw_underline(dl, x + DX{tab_padding.raw()}, Width{icon_ws[i] + text_width(t.measurer, names[i], tab_font_size)}, t);
        else if (is_selected)
            dl.filled_rect(delegate_detail::make_rect(x, Y{(tab_h - tab_accent_h).raw()}, w, tab_accent_h),
                           t.tab_accent);
        x += DX{w.raw()};
    }

    if (crowded) dl.clip_pop();

    const float after_tabs = crowded ? strip : total_w.raw();
    X end{std::max(after_tabs, delegate_detail::widget_w(node).raw() - detach_margin)};
    if (es.detach) {
        const X x0{std::max(after_tabs, end.raw() - detach_w)};
        es.detach_x_range = {x0, x0 + DX{detach_w}};
        draw_detach(dl, x0, t.tab_text);
        end = x0;
    }
    if (es.auto_hide) {
        const X x0{std::max(after_tabs, end.raw() - detach_w)};
        es.auto_hide_x_range = {x0, x0 + DX{detach_w}};
        draw_auto_hide(dl, x0, t.tab_text);
    }
    es.back_x_range = es.forward_x_range = {};
    if (crowded) {
        const X back{strip}, forward{strip + detach_w};
        es.back_x_range = {back, forward};
        es.forward_x_range = {forward, forward + DX{detach_w}};
        draw_arrow(dl, back, -1.f, es.scroll.raw() > 0.f ? t.tab_text : t.divider);
        draw_arrow(dl, forward, 1.f, es.scroll.raw() < es.max_scroll ? t.tab_text : t.divider);
    }

    if (vs.focus_visible)
        delegate_detail::draw_focus_ring(dl, Width{after_tabs}, tab_h, t);
}

std::optional<size_t> tab_at(const WidgetNode& bar, X x) {
    const auto& es = bar.peek<TabBarEditState>();
    if (es.strip_end && x >= *es.strip_end) return std::nullopt;
    for (size_t i = 0; i < es.header_x_ranges.size(); ++i)
        if (within(es.header_x_ranges[i], x)) return i;
    return std::nullopt;
}

std::string button_says(const WidgetNode& bar, X x, const std::string& detach, const std::string& auto_hide) {
    const auto& es = bar.peek<TabBarEditState>();
    if (es.detach && within(es.detach_x_range, x)) return detach;
    if (es.auto_hide && within(es.auto_hide_x_range, x)) return auto_hide;
    return {};
}

size_t insertion_at(const WidgetNode& bar, X x) {
    const auto& ranges = bar.peek<TabBarEditState>().header_x_ranges;
    for (size_t i = 0; i < ranges.size(); ++i)
        if (x.raw() < (ranges[i].first.raw() + ranges[i].second.raw()) / 2.f) return i;
    return ranges.size();
}

Rect insertion_marker(const WidgetNode& bar, size_t index) {
    constexpr float w = 2.f;
    const auto& ranges = bar.peek<TabBarEditState>().header_x_ranges;
    const float x = ranges.empty() ? 0.f : index < ranges.size() ? ranges[index].first.raw() : ranges.back().second.raw();
    return Rect{Point{X{x - w / 2.f}, Y{0}}, Size{Width{w}, tab_h}};
}

namespace {

using Select = std::function<void(size_t)>;

bool tabs_press(const MouseButton& mb, WidgetNode& node, TabBarEditState& es, size_t selected, size_t count,
                const Select& select) {
    X mx = mb.position.x;
    const auto tab = tab_at(node, mx);
    if (tab && has_close(es, *tab)) {   // a close button, or a middle click
        bool on_button = mb.button == buttons::left && *tab < es.close_x_ranges.size() && within(es.close_x_ranges[*tab], mx);
        if (on_button || mb.button == buttons::middle) {
            es.close(*tab);
            node.dirty = true;
            return true;
        }
    }
    if (mb.button == buttons::right && es.menu_tab) {
        es.menu_tab(tab);
        return true;
    }
    if (mb.button != buttons::left) return false;
    if (es.strip_end && (within(es.back_x_range, mx) || within(es.forward_x_range, mx))) {
        const float most_of_it = std::max(wheel_step, es.strip_end->raw() * 0.8f);
        return scroll_tabs(node, es, within(es.back_x_range, mx) ? -most_of_it : most_of_it);
    }
    if (es.detach && within(es.detach_x_range, mx) && count > 0) {
        es.detach(selected);
        return true;
    }
    if (es.auto_hide && within(es.auto_hide_x_range, mx) && count > 0) {
        es.auto_hide(selected);
        return true;
    }
    if (tab && mb.clicks == 2 && es.detach) {
        es.detach(*tab);
        return true;
    }
    if (tab && *tab != selected) {
        select(*tab);
        return true;
    }
    return false;
}

bool tabs_key(const KeyPress& kp, size_t selected, size_t count, const Select& select) {
    if (kp.key == keys::right) {
        select((selected + 1) % count);
        return true;
    }
    if (kp.key == keys::left) {
        select((selected + count - 1) % count);
        return true;
    }
    return false;
}

} // namespace

bool tabs_handle_input(const InputEvent& ev, WidgetNode& node,
                       size_t selected, size_t count,
                       std::function<void(size_t)> select) {
    auto& es = node.get_or_create<TabBarEditState>();

    if (auto* mb = std::get_if<MouseButton>(&ev)) {
        if (mb->pressed) return tabs_press(*mb, node, es, selected, count, select);
    } else if (auto* mm = std::get_if<MouseMove>(&ev)) {
        const X mx = mm->position.x;
        const auto hover = tab_at(node, mx);
        bool on_close = hover && es.close_x_ranges.size() > *hover && within(es.close_x_ranges[*hover], mx);
        if (hover != es.hovered_tab || on_close != es.close_hovered) {
            es.hovered_tab = hover;
            es.close_hovered = on_close;
            node.dirty = true;
        }
    } else if (auto* ms = std::get_if<MouseScroll>(&ev)) {   // down, or to the right: the later tabs
        const float turned = ms->dx.raw() != 0.f ? ms->dx.raw() : -ms->dy.raw();
        return scroll_tabs(node, es, turned * wheel_step);
    } else if (auto* kp = std::get_if<KeyPress>(&ev)) {
        return tabs_key(*kp, selected, count, select);
    }
    return false;
}

} // namespace tabs_detail

float Widget<TabBar<>>::intrinsic_width(const Field<TabBar<>>&, const WidgetNode& node) {
    return node.peek<TabBarEditState>().tabs_w;
}

void Widget<TabBar<>>::record(DrawList& dl, const Field<TabBar<>>& field,
                                       WidgetNode& node) {
    if (node.tab_names && !node.tab_names->empty())
        tabs_detail::tabs_record(dl, node, *node.tab_names, field.get());
}

void Widget<TabBar<>>::handle_input(Field<TabBar<>>& field, const InputEvent& ev,
                                              WidgetNode& node) {
    size_t count = node.tab_names ? node.tab_names->size() : 0;
    if (count == 0) return;
    tabs_detail::tabs_handle_input(ev, node, field.get().selected, count,
        [&](size_t idx) {
            auto tb = field.get();
            tb.selected = idx;
            field.set(tb);
        });
}

} // namespace prism::ui
