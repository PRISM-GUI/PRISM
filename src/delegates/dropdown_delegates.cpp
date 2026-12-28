#include <prism/delegates/dropdown_delegates.hpp>

#include <prism/ui/popup_place.hpp>
#include <prism/ui/text_metrics.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>
#include <functional>
#include <string>

namespace prism::ui {

namespace dropdown_detail {

namespace {
constexpr float arrow_room = 24.f;   // the arrow, at the box's right end, and a gap before it

// Where the open list goes: as wide as its longest option and at least as the box, within the window.
Rect list_rect(const WidgetNode& node, const DropdownLabelResolver& resolver, Width box_w, const Theme& t) {
    float w = box_w.raw();
    for (size_t i = 0; i < resolver.count; ++i)
        w = std::max(w, text_width(t.measurer, resolver.label_at(i), dd_font_size) + 2.f * dd_padding.raw());
    if (node.viewport_width.raw() > 0) w = std::min(w, std::max(box_w.raw(), node.viewport_width.raw()));
    const Size size{Width{w}, Height{static_cast<float>(resolver.count) * dd_option_h.raw()}};
    return Rect{popup_origin(node, size, t.field_h), size};
}
} // namespace

void draw_option_list(DrawList& dl, Rect box, const DropdownLabelResolver& resolver, size_t highlighted,
                      const Theme& t) {
    delegate_detail::fill_box(dl, box, t.popup_bg, t.corner_radius);
    delegate_detail::outline_box(dl, box, t.popup_border, 1.0f, t.corner_radius);
    for (size_t i = 0; i < resolver.count; ++i) {
        Y y{box.origin.y.raw() + static_cast<float>(i) * dd_option_h.raw()};
        if (i == highlighted)
            dl.filled_rect(delegate_detail::make_rect(box.origin.x, y, box.extent.w, dd_option_h), t.popup_highlight);
        dl.text(fit_text(t.measurer, resolver.label_at(i), box.extent.w.raw() - 2.f * dd_padding.raw(), dd_font_size), delegate_detail::make_point(box.origin.x + DX{dd_padding.raw()}, y + DY{6.f}),
                dd_font_size, i == highlighted ? t.text_on_primary : t.text);
    }
}

float dropdown_width(const WidgetNode& node, const DropdownLabelResolver& resolver) {
    const float least = delegate_detail::default_widget_w.raw(), most = 2.f * least;
    float w = least;
    for (size_t i = 0; i < resolver.count && w < most; ++i)
        w = std::max(w, text_width(node_theme(node).measurer, resolver.label_at(i), dd_font_size) + dd_padding.raw() + arrow_room);
    return std::min(w, most);
}

void dropdown_record(DrawList& dl, WidgetNode& node,
                     const std::string& current_label,
                     const DropdownLabelResolver& resolver) {
    auto& vs = node_vs(node);
    auto& es = node.get_or_create<DropdownEditState>();
    Width w = delegate_detail::widget_w(node);

    auto& t = *node.theme;
    const Height dd_widget_h{t.field_h};
    const Y text_y{control_text_top(t.field_h)};
    auto bg = es.open    ? t.surface_active
            : vs.hovered ? t.surface_hover
            : t.surface;
    delegate_detail::draw_field_box(dl, delegate_detail::make_rect(X{0}, Y{0}, w, dd_widget_h), bg, t, vs.hovered);

    const float label_w = w.raw() - dd_padding.raw() - arrow_room;
    dl.text(fit_text(t.measurer, current_label, label_w, dd_font_size), delegate_detail::make_point(X{dd_padding.raw()}, text_y),
            dd_font_size, t.text);

    dl.text("\xe2\x96\xbe", delegate_detail::make_point(X{w.raw() - 20.f}, text_y), dd_font_size, t.text_muted);

    if (vs.focus_visible)
        delegate_detail::draw_focus_ring(dl, w, dd_widget_h, t);

    node.overlay_draws.clear();
    if (es.open) {
        es.popup_rect = list_rect(node, resolver, w, t);   // below the box, or above it: in its popup coordinates
        draw_option_list(node.overlay_draws, es.popup_rect, resolver, es.highlighted, t);
    }
}

namespace {

using Select = std::function<void(size_t)>;

bool dropdown_press(const MouseButton& mb, WidgetNode& node, size_t current_index, size_t count,
                    const Select& select) {
    auto& es = node.get_or_create<DropdownEditState>();
    if (es.open) {
        const Point at = in_popup(node, mb.position);
        DY rel_y = at.y - es.popup_rect.origin.y;
        const bool on_option = rel_y.raw() >= 0 && rel_y.raw() < static_cast<float>(count) * dd_option_h.raw()
                            && at.x.raw() >= es.popup_rect.origin.x.raw()
                            && at.x.raw() < es.popup_rect.origin.x.raw() + es.popup_rect.extent.w.raw();
        if (on_option) select(static_cast<size_t>(rel_y.raw() / dd_option_h.raw()));
        es.open = false;
        node.dirty = true;
        return on_option;
    }
    es.open = true;
    es.highlighted = current_index;
    Height popup_h{static_cast<float>(count) * dd_option_h.raw()};
    // Default: open below; record() may flip upward
    es.popup_rect = delegate_detail::make_rect(X{0}, in_popup(node, Point{X{0}, Y{node_theme(node).field_h}}).y,
                                               delegate_detail::widget_w(node), popup_h);
    node.dirty = true;
    return false;
}

bool dropdown_key(const KeyPress& kp, WidgetNode& node, size_t current_index, size_t count,
                  const Select& select) {
    auto& es = node.get_or_create<DropdownEditState>();
    if (!es.open) {
        if (kp.key == keys::space || kp.key == keys::enter) {
            es.open = true;
            es.highlighted = current_index;
            node.dirty = true;
            return false;
        }
        if (kp.key == keys::down) {
            select((current_index + 1) % count);
            return true;
        }
        if (kp.key == keys::up) {
            select((current_index + count - 1) % count);
            return true;
        }
        return false;
    }
    if (kp.key == keys::down) {
        es.highlighted = (es.highlighted + 1) % count;
        node.dirty = true;
    } else if (kp.key == keys::up) {
        es.highlighted = (es.highlighted + count - 1) % count;
        node.dirty = true;
    } else if (kp.key == keys::enter) {
        select(es.highlighted);
        es.open = false;
        node.dirty = true;
        return true;
    } else if (kp.key == keys::escape) {
        es.open = false;
        node.dirty = true;
    }
    return false;
}

} // namespace

bool dropdown_handle_input(const InputEvent& ev, WidgetNode& node,
                           size_t current_index, size_t count,
                           std::function<void(size_t)> select) {
    if (auto* mb = std::get_if<MouseButton>(&ev)) {
        if (!mb->pressed) return false;
        return dropdown_press(*mb, node, current_index, count, select);
    }
    if (auto* kp = std::get_if<KeyPress>(&ev))
        return dropdown_key(*kp, node, current_index, count, select);
    return false;
}

} // namespace dropdown_detail

// --- Widget<Choice> method bodies ---

namespace {
dropdown_detail::DropdownLabelResolver options_of(const Choice& c) {
    return {.label_at = [&c](size_t i) { return c.options[i]; }, .count = c.options.size()};
}
} // namespace

float Widget<Choice>::intrinsic_width(const Field<Choice>& field, const WidgetNode& node) {
    return dropdown_detail::dropdown_width(node, options_of(field.get()));
}

void Widget<Choice>::record(DrawList& dl, const Field<Choice>& field, WidgetNode& node) {
    const auto& c = field.get();
    auto* chosen = c.chosen();
    dropdown_detail::dropdown_record(dl, node, chosen ? *chosen : c.placeholder, options_of(c));
}

void Widget<Choice>::handle_input(Field<Choice>& field, const InputEvent& ev, WidgetNode& node) {
    auto c = field.get();
    if (c.options.empty()) return;   // nothing to open or step to
    size_t current = c.chosen() ? *c.selected : 0;
    dropdown_detail::dropdown_handle_input(ev, node, current, c.options.size(), [&](size_t idx) {
        c.selected = idx;
        field.set(c);
    });
}

} // namespace prism::ui
