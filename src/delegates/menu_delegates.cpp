#include <prism/delegates/menu_delegates.hpp>

#include <prism/core/utf8.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>
#include <any>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::ui {

namespace menu_detail {

float row_top(const Items& items, std::size_t i) {
    float y = edge;
    for (std::size_t k = 0; k < i && k < items.size(); ++k) y += row_h(items[k]).raw();
    return y;
}

float shortcut_column_w(const Items& items, const TextMeasurer* m) {
    float w = widest(items, m, [](const MenuItem& i) {
        return opens_submenu(i) ? std::string(submenu_arrow) : shortcut_text(i.shortcut);
    });
    return w > 0.f ? shortcut_gap + w : 0.f;
}

namespace {
float content_h(const Items& items) { return row_top(items, items.size()) + edge; }
float max_scroll(const Items& items, Rect area) { return std::max(0.f, content_h(items) - area.extent.h.raw()); }
}

Size popup_size(const Items& items, const WidgetNode& n, float min_w) {
    const auto* m = node_theme(n).measurer;
    float labels = widest(items, m, [](const MenuItem& i) { return parse_mnemonic(i.text).text; });
    const float window = n.viewport_height.raw(), whole = content_h(items);
    return Size{Width{std::max(label_offset(items) + labels + shortcut_column_w(items, m) + pad, min_w)},
                Height{window > 0.f ? std::min(whole, window) : whole}};
}

float panel_scroll(const WidgetNode& node, std::size_t level) {
    const auto* es = node.find_state<MenuEditState>();
    return es && level < es->scroll.size() ? es->scroll[level] : 0.f;
}

int strip_at(const Items& items, Rect area, float scroll, float y) {
    if (scroll > 0.f && y < strip_h) return -1;
    if (scroll < max_scroll(items, area) && y >= area.extent.h.raw() - strip_h) return +1;
    return 0;
}

void scroll_panel(const Items& items, WidgetNode& node, std::size_t level, float by) {
    auto& es = node.get_or_create<MenuEditState>();
    const auto rects = panels(items, node, es.path);
    if (level >= rects.size()) return;
    const float to = std::clamp(panel_scroll(node, level) + by, 0.f, max_scroll(panel_items(items, es.path, level), rects[level]));
    if (to == panel_scroll(node, level)) return;
    es.path.resize(level + 1);   // the item a submenu hangs from is about to move
    es.scroll.resize(level + 1);
    es.scroll[level] = to;
    sync_panels(items, node);
    node.dirty = true;
}

void reveal_highlighted(const Items& items, WidgetNode& node) {
    auto& es = node.get_or_create<MenuEditState>();
    const std::size_t level = es.path.size() - 1, i = es.path.back();
    const Items& here = panel_items(items, es.path, level);
    const Rect area = panels(items, node, es.path)[level];
    if (i >= here.size() || max_scroll(here, area) <= 0.f) return;
    const float top = row_top(here, i), bottom = top + row_h(here[i]).raw();
    const float lowest = bottom + strip_h - area.extent.h.raw(), highest = top - strip_h, now = panel_scroll(node, level);
    scroll_panel(items, node, level, std::min(std::max(now, lowest), highest) - now);
}

const Items& panel_items(const Items& items, const Path& path, std::size_t level) {
    const Items* at = &items;
    for (std::size_t k = 0; k < level; ++k) at = &(*at)[path[k]].items;
    return *at;
}

namespace {
// Where a submenu of `size` opens from the panel `up`, level with `row`: to its right, to its left when
// only that side has room, over the panel when neither has, and moved up when it would pass the window's bottom.
Point submenu_origin(const WidgetNode& node, const Rect& up, float row, Size size) {
    const float right = up.origin.x.raw() + up.extent.w.raw(), left = up.origin.x.raw() - size.w.raw();
    const float window_w = node.viewport_width.raw(), window_h = node.viewport_height.raw();
    if (window_w <= 0.f) return Point{X{right}, Y{row}};
    const float x0 = node.absolute_x.raw(), rightmost = std::max(window_w - size.w.raw(), 0.f) - x0;
    const float x = right <= rightmost ? right : x0 + left >= 0.f ? left : rightmost;
    const float lowest = window_h - size.h.raw() - node.absolute_y.raw();
    return Point{X{x}, Y{std::max(std::min(row, lowest), -node.absolute_y.raw())}};
}
}

std::vector<Rect> panels(const Items& items, const WidgetNode& node, const Path& path) {
    std::vector<Rect> out{*node.popup_area};
    for (std::size_t level = 1; level < path.size(); ++level) {
        const Rect& up = out.back();
        const auto& above = panel_items(items, path, level - 1);
        const Size size = popup_size(panel_items(items, path, level), node, 0.f);
        const float row = up.origin.y.raw() + row_top(above, path[level - 1]) - edge - panel_scroll(node, level - 1);
        out.push_back(Rect{submenu_origin(node, up, row, size), size});
    }
    return out;
}

std::optional<Hit> hit(const Items& items, const WidgetNode& node, const Path& path, Point p) {
    auto rects = panels(items, node, path);
    for (std::size_t level = rects.size(); level-- > 0;) {
        if (!rects[level].contains(p)) continue;
        const auto& its = panel_items(items, path, level);
        const float in_panel = p.y.raw() - rects[level].origin.y.raw(), scroll = panel_scroll(node, level);
        if (const int strip = strip_at(its, rects[level], scroll, in_panel)) return Hit{level, std::nullopt, strip};
        const float y = in_panel + scroll;
        for (std::size_t i = 0; i < its.size(); ++i) {
            float top = row_top(its, i);
            if (y >= top && y < top + row_h(its[i]).raw())
                return Hit{level, selectable(its[i]) ? std::optional{i} : std::nullopt};
        }
        return Hit{level, std::nullopt};
    }
    return std::nullopt;
}

std::optional<std::size_t> step(const Items& items, std::size_t from, int dir) {
    for (auto i = static_cast<std::ptrdiff_t>(from) + dir; i >= 0 && i < std::ssize(items); i += dir)
        if (selectable(items[static_cast<std::size_t>(i)])) return static_cast<std::size_t>(i);
    return std::nullopt;
}

std::size_t first_selectable(const Items& items) {
    if (!items.empty() && selectable(items[0])) return 0;
    return step(items, 0, +1).value_or(0);
}

std::optional<std::size_t> item_for_key(const Items& items, const KeyPress& kp) {
    for (const auto letter : mnemonics_of(kp))
        for (std::size_t i = 0; i < items.size(); ++i)
            if (letter != 0 && selectable(items[i]) && mnemonic_key(items[i].text) == letter) return i;
    return std::nullopt;
}

std::optional<Path> path_for_shortcut(const Items& items, Shortcut pressed) {
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (!selectable(items[i])) continue;
        if (opens_submenu(items[i])) {
            if (auto sub = path_for_shortcut(items[i].items, pressed)) {
                sub->insert(sub->begin(), i);
                return sub;
            }
        } else if (match(items[i].shortcut, pressed) == ShortcutMatch::Whole) {
            return Path{i};
        }
    }
    return std::nullopt;
}

bool starts_shortcut(const Items& items, Shortcut pressed) {
    return std::ranges::any_of(items, [&](const MenuItem& item) {
        if (!selectable(item)) return false;
        return opens_submenu(item) ? starts_shortcut(item.items, pressed) : match(item.shortcut, pressed) == ShortcutMatch::Started;
    });
}

void sync_panels(const Items& items, WidgetNode& node) {
    auto& es = node.get_or_create<MenuEditState>();
    if (es.path.empty()) es.path = {first_selectable(items)};
    const Items* at = &items;
    for (std::size_t level = 0; level < es.path.size(); ++level) {
        if (at->empty()) { es.path.resize(level); break; }
        es.path[level] = std::min(es.path[level], at->size() - 1);
        if (level + 1 < es.path.size()) {
            const auto& opener = (*at)[es.path[level]];
            if (!selectable(opener) || !opens_submenu(opener)) { es.path.resize(level + 1); break; }
            at = &opener.items;
        }
    }
    if (es.path.empty()) es.path = {0};
    const auto& last = panel_items(items, es.path, es.path.size() - 1);
    es.opener_highlighted = es.path.back() < last.size() && selectable(last[es.path.back()])
                         && opens_submenu(last[es.path.back()]);
    es.scroll.resize(es.path.size());
    auto rects = panels(items, node, es.path);
    for (std::size_t level = 0; level < rects.size(); ++level)
        es.scroll[level] = std::min(es.scroll[level], max_scroll(panel_items(items, es.path, level), rects[level]));
    node.popup_more.assign(rects.begin() + 1, rects.end());
}

void open_at(const Items& items, WidgetNode& node, Rect local_anchor, float min_w) {
    const Rect anchor = in_popup(node, local_anchor);
    Point below{anchor.origin.x, anchor.origin.y + DY{anchor.extent.h.raw()}};
    node.popup_area = Rect{below, popup_size(items, node, min_w)};
    node.popup_opened_from = anchor;
    node.get_or_create<MenuEditState>() = MenuEditState{.path = {first_selectable(items)}};
    sync_panels(items, node);
    node.dirty = true;
}

void close(WidgetNode& node) {
    node.popup_area.reset();
    node.popup_opened_from.reset();
    node.popup_more.clear();
    node.overlay_draws.clear();
    node.dirty = true;
}

void highlight(const Items& items, WidgetNode& node, std::size_t level, std::size_t i) {
    auto& es = node.get_or_create<MenuEditState>();
    auto& path = es.path;
    path.resize(level + 1);
    es.scroll.resize(level + 1);   // the submenu that opens starts at its top
    path[level] = i;
    const auto& item = panel_items(items, path, level)[i];
    if (opens_submenu(item)) path.push_back(first_selectable(item.items));
    sync_panels(items, node);
    node.dirty = true;
}

void draw_label(DrawList& dl, std::string_view label, Point at, Color color, const TextMeasurer* m) {
    auto mn = parse_mnemonic(label);
    dl.text(mn.text, at, font_size, color);
    if (mnemonic_key(label) == 0) return;   // no key can trigger it: do not promise one
    std::string_view text = mn.text;
    float x0 = text_width(m, text.substr(0, mn.underline), font_size);
    float x1 = text_width(m, text.substr(0, core::utf8::next(text, mn.underline)), font_size);
    Y under = at.y + DY{font_size + 2.f};
    dl.line(Point{at.x + DX{x0}, under}, Point{at.x + DX{x1}, under}, color, 1.f);
}

void draw_item(DrawList& dl, const Items& items, std::size_t i, Rect row, bool highlighted, const Theme& t) {
    const MenuItem& item = items[i];
    if (item.separator) {
        Y mid = row.origin.y + DY{row.extent.h.raw() / 2};
        dl.line(Point{row.origin.x + DX{pad}, mid}, Point{row.origin.x + DX{row.extent.w.raw() - pad}, mid}, t.popup_border, 1.f);
        return;
    }
    if (highlighted) dl.filled_rect(row, t.popup_highlight);
    Color color = !item.enabled ? t.text_placeholder : highlighted ? t.text_on_primary : t.text;
    X slot = row.origin.x + DX{pad};
    Y icon_y = row.origin.y + DY{(item_h.raw() - icon_size) / 2};
    if (item.icon) dl.image(item.icon, Rect{Point{slot, icon_y}, Size{Width{icon_size}, Height{icon_size}}}, icon_tint(item.icon, color));
    else if (item.checked.value_or(false)) dl.text("\xe2\x9c\x93", Point{slot + DX{2.f}, row.origin.y + DY{6.f}}, font_size, color);
    draw_label(dl, item.text, Point{row.origin.x + DX{label_offset(items)}, row.origin.y + DY{6.f}}, color, t.measurer);
    auto right = opens_submenu(item) ? std::string(submenu_arrow) : shortcut_text(item.shortcut);
    if (!right.empty()) {
        float w = text_width(t.measurer, right, font_size);
        dl.text(right, Point{row.origin.x + DX{row.extent.w.raw() - pad - w}, row.origin.y + DY{6.f}}, font_size,
                item.enabled && !highlighted ? t.text_muted : color);
    }
}

namespace {
// The arrow over the items a scrolling panel hides at its top (`dir` -1) or bottom (+1).
void draw_strip(DrawList& dl, Rect area, int dir, const Theme& t) {
    const float top = dir < 0 ? area.origin.y.raw() : area.origin.y.raw() + area.extent.h.raw() - strip_h;
    const float x = area.origin.x.raw() + area.extent.w.raw() / 2.f, y = top + strip_h / 2.f, tip = static_cast<float>(dir) * 3.f;
    dl.filled_rect(Rect{Point{area.origin.x, Y{top}}, Size{area.extent.w, Height{strip_h}}}, t.popup_bg);
    dl.filled_polygon({Point{X{x - 6.f}, Y{y - tip}}, Point{X{x + 6.f}, Y{y - tip}}, Point{X{x}, Y{y + tip}}}, t.text_muted);
}
}

void draw_panel(DrawList& dl, const Items& items, Rect area, std::size_t highlighted, float scroll, const Theme& t) {
    delegate_detail::fill_box(dl, area, t.popup_bg, t.corner_radius);
    const bool scrolls = max_scroll(items, area) > 0.f;
    if (scrolls) dl.clip_push(area.origin, area.extent);
    for (std::size_t i = 0; i < items.size(); ++i) {
        Rect row{Point{area.origin.x, area.origin.y + DY{row_top(items, i) - scroll}}, Size{area.extent.w, row_h(items[i])}};
        draw_item(dl, items, i, row, i == highlighted && selectable(items[i]), t);
    }
    if (scroll > 0.f) draw_strip(dl, area, -1, t);
    if (scroll < max_scroll(items, area)) draw_strip(dl, area, +1, t);
    if (scrolls) dl.clip_pop();
    delegate_detail::outline_box(dl, area, t.popup_border, 1.f, t.corner_radius);
}

void draw_popup(const Items& items, WidgetNode& node) {
    sync_panels(items, node);
    const auto& path = node.get_or_create<MenuEditState>().path;
    auto rects = panels(items, node, path);
    for (std::size_t level = 0; level < rects.size(); ++level)
        draw_panel(node.overlay_draws, panel_items(items, path, level), rects[level], path[level], panel_scroll(node, level), *node.theme);
}

bool heading_for_submenu(const std::vector<Rect>& rects, const Hit& h, Point from, Point to) {
    if (rects.size() < 2 || h.level != rects.size() - 2) return false;
    const Rect& sub = rects.back();
    float ax = from.x.raw(), ay = from.y.raw();
    const bool on_the_left = sub.origin.x < rects[rects.size() - 2].origin.x;
    float bx = sub.origin.x.raw() + (on_the_left ? sub.extent.w.raw() : 0.f), by = sub.origin.y.raw();
    float cy = by + sub.extent.h.raw();
    auto side = [&](float x1, float y1, float x2, float y2) {
        return (x2 - x1) * (to.y.raw() - y1) - (y2 - y1) * (to.x.raw() - x1);
    };
    float d1 = side(ax, ay, bx, by), d2 = side(bx, by, bx, cy), d3 = side(bx, cy, ax, ay);
    bool has_neg = d1 < 0 || d2 < 0 || d3 < 0, has_pos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(has_neg && has_pos);
}

bool keeps_key(const WidgetNode& node, std::int32_t key) {
    auto* es = node.find_state<MenuEditState>();
    if (!es) return false;
    if (key == keys::right) return es->opener_highlighted;
    if (key == keys::left || key == keys::escape) return es->path.size() > 1;
    return false;
}
} // namespace menu_detail

void Widget<Menu>::record(DrawList& dl, const Field<Menu>& field, WidgetNode& node) {
    using namespace menu_detail;
    const auto& m = field.get();
    auto& vs = node_vs(node);
    auto& t = *node.theme;
    Width w = delegate_detail::widget_w(node);
    bool is_open = node.popup_area.has_value();
    const Rect title = delegate_detail::make_rect(X{0}, Y{0}, w, title_h);
    const Color idle = t.idle_boxes ? t.surface : Color::rgba(0, 0, 0, 0);
    dl.filled_rect(title, Color::rgba(0, 0, 0, 0));   // the title's size, whatever it shows
    delegate_detail::fill_box(dl, title, is_open ? t.surface_active : vs.hovered ? t.surface_hover : idle,
                              t.corner_radius);
    draw_label(dl, m.title, delegate_detail::make_point(X{pad}, Y{7}), t.text, t.measurer);
    if (vs.focus_visible) delegate_detail::draw_focus_ring(dl, w, title_h, t);
    node.overlay_draws.clear();
    if (is_open) draw_popup(m.items, node);
}

void Widget<Menu>::handle_input(Field<Menu>& field, const InputEvent& ev, WidgetNode& node) {
    using namespace menu_detail;
    if (auto* chosen = std::get_if<MenuChoice>(&ev)) return choose(field, node, chosen->path);
    const auto& m = field.get();
    auto open = [&] {
        Width w = delegate_detail::widget_w(node);
        open_at(m.items, node, Rect{Point{X{0}, Y{0}}, Size{w, title_h}}, w.raw());
    };
    if (node.popup_area && open_popup_input(field, ev, node)) return;
    if (auto* mb = std::get_if<MouseButton>(&ev); mb && mb->pressed && mb->button == buttons::left) {
        if (node.popup_area) close(node);   // the title again: toggle closed
        else open();
    } else if (auto* kp = std::get_if<KeyPress>(&ev); kp && !node.popup_area) {
        if (kp->key == keys::enter || kp->key == keys::space || kp->key == keys::down) open();
    }
}

void Widget<ContextMenu>::handle_input(Field<ContextMenu>& field, const InputEvent& ev, WidgetNode& node) {
    using namespace menu_detail;
    if (node.popup_area) {
        open_popup_input(field, ev, node);
        return;
    }
    if (auto* mb = std::get_if<MouseButton>(&ev); mb && mb->pressed && mb->button == buttons::right) {
        field.set([m = field.get()]() mutable { ++m.opened; return m; }());   // on_open sets the items now
        if (field.get().items.empty()) return;   // nothing to show: no popup over the window
        open_at(field.get().items, node, Rect{mb->position, Size{Width{0}, Height{0}}}, 120.f);
    }
}

} // namespace prism::ui