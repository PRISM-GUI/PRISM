#include <prism/ui/delegate.hpp>

#include <prism/core/field.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/cursor.hpp>
#include <prism/ui/text_metrics.hpp>
#include <prism/ui/url_opener.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>
#include <string_view>

namespace prism::ui {

void Widget<Checkbox>::describe(const Field<Checkbox>& f, AccessInfo& a) {
    a.name = f.get().label;
    a.checked = f.get().checked;
}

void Widget<Checkbox>::record(DrawList& dl, const Field<Checkbox>& field, WidgetNode& node) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    auto& cb = field.get();
    const Height widget_h{t.field_h};

    // A rounded theme draws a checkbox as its box and label alone, no surface behind the row; the
    // clear rect still gives the widget its size (a leaf is measured from what it draws).
    if (t.corner_radius == 0.f) delegate_detail::fill_widget_bg(dl, node, widget_h);
    else dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, delegate_detail::widget_w(node), widget_h), Color::rgba(0, 0, 0, 0));

    Y box_y{(widget_h.raw() - box_size.raw()) / 2.f};
    draw_check_box(dl, X{8}, box_y, cb.checked, vs, t);

    if (!cb.label.empty())
        dl.text(cb.label, delegate_detail::make_point(X{32}, Y{control_text_top(t.field_h)}), 14, t.text);

    if (vs.focus_visible)
        delegate_detail::draw_focus_ring(dl, delegate_detail::widget_w(node), widget_h, t);
}

void Widget<Checkbox>::handle_input(Field<Checkbox>& field, const InputEvent& ev, WidgetNode& node) {
    if (delegate_detail::is_activation_event(ev, node)) {
        auto cb = field.get();
        cb.checked = !cb.checked;
        field.set(cb);
    }
}

void Widget<bool>::record(DrawList& dl, const Field<bool>& field, WidgetNode& node) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    const Height widget_h{t.field_h};

    if (t.corner_radius == 0.f) delegate_detail::fill_widget_bg(dl, node, widget_h);
    else dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, delegate_detail::widget_w(node), widget_h), Color::rgba(0, 0, 0, 0));

    Y box_y{(widget_h.raw() - check_box_size.raw()) / 2.f};
    draw_check_box(dl, X{8}, box_y, field.get(), vs, t);

    if (vs.focus_visible)
        delegate_detail::draw_focus_ring(dl, delegate_detail::widget_w(node), widget_h, t);
}

void Widget<bool>::handle_input(Field<bool>& field, const InputEvent& ev, WidgetNode& node) {
    if (delegate_detail::is_activation_event(ev, node))
        field.set(!field.get());
}

std::string delegate_detail::cut_to(WidgetNode& node, std::string_view text, float room, float size) {
    // Half a pixel more: the width it was given is the one it asked for, but for the rounding.
    std::string shown = fit_text(node_theme(node).measurer, text, room + 0.5f, size);
    if (shown == text) node.cut_text.clear();
    else node.cut_text = text;
    return shown;
}

void delegate_detail::draw_label(DrawList& dl, WidgetNode& node, std::string_view text, float size,
                                 bool heading, bool wrap, bool flat) {
    auto& t = node_theme(node);
    Width w = widget_w(node);
    auto lines = wrap ? wrap_lines(text, Width{std::max(1.f, w.raw() - 8.f)}, t.measurer, size, FontRole::Ui)
                      : std::vector<LineSpan>{{0, text.size()}};
    float line_h = line_height(t.measurer, size);
    float one_line = heading ? 30.f : 24.f;
    Height h{one_line + line_h * static_cast<float>(std::max<std::size_t>(lines.size(), 1) - 1)};
    // A heading's box is clear, and so is a flat label's or one in a theme without idle boxes:
    // the clear box still gives the widget its height.
    const bool boxed = !heading && !flat && t.idle_boxes;
    dl.filled_rect(make_rect(X{0}, Y{0}, w, h), boxed ? t.surface : Color::rgba(0, 0, 0, 0));
    const std::string one = wrap ? std::string{} : cut_to(node, text, w.raw() - 8.f, size);
    for (std::size_t i = 0; i < lines.size(); ++i)
        dl.text(wrap ? std::string(text.substr(lines[i].start, lines[i].length)) : one,
                make_point(X{4}, Y{4 + line_h * static_cast<float>(i)}), size,
                heading ? t.text : t.text_muted);
}

Size Widget<Picture>::box(const Picture& p) {
    if (p.size) return *p.size;
    if (p.image) return Size{Width{static_cast<float>(p.image->width())}, Height{static_cast<float>(p.image->height())}};
    return Size{Width{0}, Height{0}};
}

Rect Widget<Picture>::fitted(const Image& img, Size area) {
    float scale = std::min(area.w.raw() / static_cast<float>(img.width()), area.h.raw() / static_cast<float>(img.height()));
    Size s{Width{static_cast<float>(img.width()) * scale}, Height{static_cast<float>(img.height()) * scale}};
    return Rect{Point{X{(area.w.raw() - s.w.raw()) / 2}, Y{(area.h.raw() - s.h.raw()) / 2}}, s};
}

void Widget<Picture>::record(DrawList& dl, const Field<Picture>& field, WidgetNode& node) {
    const auto& p = field.get();
    Size area = box(p);
    dl.filled_rect(Rect{Point{X{0}, Y{0}}, area}, Color::rgba(0, 0, 0, 0));   // the box is the widget's, image or not
    if (p.image && area.w.raw() > 0 && area.h.raw() > 0)
        dl.image(p.image, fitted(*p.image, area), icon_tint(p.image, node_theme(node).text));
}

void Widget<Link>::record(DrawList& dl, const Field<Link>& field, WidgetNode& node) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    const auto& l = field.get();
    set_node_cursor(node, CursorShape::Pointer);
    Color c = vs.pressed ? t.accent_active : vs.hovered ? t.accent_hover : t.accent;
    float w = text_width(t.measurer, l.text, font_size);
    dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, Width{w + 8.f}, Height{24}), Color::rgba(0, 0, 0, 0));
    dl.text(l.text, delegate_detail::make_point(X{4}, Y{4}), font_size, c);
    dl.line(Point{X{4}, Y{20}}, Point{X{4 + w}, Y{20}}, c, 1.f);
    if (vs.focus_visible) delegate_detail::draw_focus_ring(dl, Width{w + 8.f}, Height{24}, t);
}

void Widget<Link>::handle_input(Field<Link>& field, const InputEvent& ev, WidgetNode& node) {
    if (!delegate_detail::is_activation_event(ev, node)) return;
    auto l = field.get();
    ++l.click_count;
    if (!l.url.empty() && node_theme(node).url_opener) node_theme(node).url_opener->open(l.url);
    field.set(l);
}

void Widget<CommandLink>::record(DrawList& dl, const Field<CommandLink>& field, WidgetNode& node) {
    constexpr float icon_size = 16.f, pad = 12.f, gap = 10.f;
    constexpr std::uint8_t faint = 95;   // several of them, one below the other, must not weigh as much as buttons do
    const auto& vs = node_vs(node);
    const auto& t = node_theme(node);
    const auto& l = field.get();
    const Color at_rest = Color::rgba(t.button.r, t.button.g, t.button.b, static_cast<std::uint8_t>(t.button.a * faint / 255));
    set_node_cursor(node, CursorShape::Pointer);
    const Width w{std::min(delegate_detail::widget_w(node).raw(), widest.raw())};
    const Height box_h{row_h.raw() - 2.f};
    const Y text_y{control_text_top(box_h.raw())};
    delegate_detail::fill_box(dl, delegate_detail::make_rect(X{0}, Y{0}, w, box_h),
                              vs.pressed ? t.button_active : vs.hovered ? t.button_hover : at_rest, t.corner_radius);
    float x = pad;
    if (l.icon) {
        dl.image(l.icon, Rect{Point{X{x}, Y{(box_h.raw() - icon_size) / 2.f}}, Size{Width{icon_size}, Height{icon_size}}},
                 icon_tint(l.icon, t.link));
    } else if (!l.glyph.empty()) {
        dl.text(l.glyph, Point{X{x + icon_size / 2.f}, Y{box_h.raw() / 2.f}}, font_size, t.link, 0.f, render::TextAnchor::Center);
    }
    if (l.icon || !l.glyph.empty()) x += icon_size + gap;
    const float keys_w = l.keys.empty() ? 0.f : gap + text_width(t.measurer, l.keys, font_size);
    const float end = w.raw() - pad - keys_w;
    std::string text = fit_text(t.measurer, l.text, end - x, font_size);
    const float note_x = x + text_width(t.measurer, text, font_size) + gap;
    if (!text.empty()) dl.text(std::move(text), Point{X{x}, text_y}, font_size, t.link);
    if (std::string note = fit_text(t.measurer, l.note, end - note_x, font_size); !note.empty())
        dl.text(std::move(note), Point{X{note_x}, text_y}, font_size, t.text_muted);
    if (!l.keys.empty()) dl.text(l.keys, Point{X{end + gap}, text_y}, font_size, t.text_muted);
    if (vs.focus_visible) delegate_detail::draw_focus_ring(dl, w, box_h, t);
}

void Widget<CommandLink>::handle_input(Field<CommandLink>& field, const InputEvent& ev, WidgetNode& node) {
    if (!delegate_detail::is_activation_event(ev, node)) return;
    auto l = field.get();
    ++l.click_count;
    field.set(l);
}

float Widget<Chip>::intrinsic_width(const Field<Chip>& f, const WidgetNode& n) {
    const auto& c = f.get();
    const float start = c.thumbnail ? (height.raw() - thumb_size) / 2.f + thumb_size + gap : pad;
    const float end = c.closable ? gap / 2.f + close_size + pad / 2.f : pad;
    return std::min(widest, start + text_width(node_theme(n).measurer, c.text, font_size) + end);
}

void Widget<Chip>::record(DrawList& dl, const Field<Chip>& field, WidgetNode& node) {
    const auto& vs = node_vs(node);
    const auto& t = node_theme(node);
    const auto& c = field.get();
    const bool close_hovered = vs.hovered && node.get_or_create<ChipEditState>().close_hovered;
    const Width w = delegate_detail::widget_w(node);
    const float h = height.raw(), round = h / 2.f;
    const Rect box = delegate_detail::make_rect(X{0}, Y{0}, w, height);
    dl.rounded_rect(box, vs.pressed && !close_hovered ? t.button_active : vs.hovered && !close_hovered ? t.button_hover : t.button, round);
    delegate_detail::outline_box(dl, delegate_detail::make_rect(X{0.5f}, Y{0.5f}, w - Width{1.f}, height - Height{1.f}),
                                 t.border, 1.f, round);
    set_node_cursor(node, CursorShape::Pointer);
    float x = pad;
    if (c.thumbnail) {
        const float inset = (h - thumb_size) / 2.f;
        dl.image(c.thumbnail, Rect{Point{X{inset}, Y{inset}}, Size{Width{thumb_size}, Height{thumb_size}}});
        x = inset + thumb_size + gap;
    }
    const float end = c.closable ? w.raw() - pad / 2.f - close_size - gap / 2.f : w.raw() - pad;
    if (std::string text = fit_text(t.measurer, c.text, end - x, font_size); !text.empty())
        dl.text(std::move(text), Point{X{x}, Y{control_text_top(h) + 0.5f}}, font_size, t.text);
    if (c.closable) {
        const float x0 = w.raw() - pad / 2.f - close_size, cy = h / 2.f, cx = x0 + close_size / 2.f, arm = 3.5f;
        if (close_hovered)
            dl.rounded_rect(Rect{Point{X{x0}, Y{cy - close_size / 2.f}}, Size{Width{close_size}, Height{close_size}}},
                            t.surface_active, close_size / 2.f);
        const Color ink = close_hovered ? t.text : t.text_muted;
        dl.line(Point{X{cx - arm}, Y{cy - arm}}, Point{X{cx + arm}, Y{cy + arm}}, ink, 1.5f);
        dl.line(Point{X{cx - arm}, Y{cy + arm}}, Point{X{cx + arm}, Y{cy - arm}}, ink, 1.5f);
    }
    if (vs.focus_visible) delegate_detail::draw_focus_ring(dl, w, height, t);
}

void Widget<Chip>::handle_input(Field<Chip>& field, const InputEvent& ev, WidgetNode& node) {
    auto& es = node.get_or_create<ChipEditState>();
    const Width w = delegate_detail::widget_w(node);
    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        const bool on = on_close(field.get(), w, mm->position.x);
        if (on != es.close_hovered) {
            es.close_hovered = on;
            node.dirty = true;
        }
        return;
    }
    auto c = field.get();
    const auto* kp = std::get_if<KeyPress>(&ev);
    const bool close_key = kp && c.closable && (kp->key == keys::delete_ || kp->key == keys::backspace);
    if (close_key) {
        ++c.close_count;
    } else if (delegate_detail::is_activation_event(ev, node)) {
        const auto* mb = std::get_if<MouseButton>(&ev);
        if (mb && on_close(c, w, mb->position.x)) ++c.close_count;
        else ++c.click_count;
    } else {
        return;
    }
    field.set(c);
}

void Widget<Expander>::describe(const Field<Expander>& f, AccessInfo& a) {
    a.name = f.get().title;
    a.expanded = f.get().open;
}

void Widget<Expander>::record(DrawList& dl, const Field<Expander>& field, WidgetNode& node) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    Width w = delegate_detail::widget_w(node);
    const auto& e = field.get();
    dl.filled_rect(delegate_detail::make_rect(X{0}, Y{0}, w, header_h),
                   vs.pressed ? t.surface_active : vs.hovered ? t.surface_hover : Color::rgba(0, 0, 0, 0));
    dl.text(e.open ? "\xe2\x96\xbe" : "\xe2\x96\xb8", delegate_detail::make_point(X{6}, Y{5}), font_size, t.text_muted);   // ▾ ▸
    dl.text(e.title, delegate_detail::make_point(X{22}, Y{5}), font_size, t.text);
    if (vs.focus_visible) delegate_detail::draw_focus_ring(dl, w, header_h, t);
}

void Widget<Expander>::handle_input(Field<Expander>& field, const InputEvent& ev, WidgetNode& node) {
    if (!delegate_detail::is_activation_event(ev, node)) return;
    auto e = field.get();
    e.open = !e.open;
    field.set(e);
}

namespace delegate_detail {

static void draw_slider_caption(DrawList& dl, const SliderLook& look, const Theme& t) {
    constexpr float inset = 4.f;   // as a label's text
    dl.text(look.label, make_point(X{inset}, Y{2}), slider_caption_size, t.text_muted);
    float vw = text_width(t.measurer, look.value_text, slider_caption_size);
    dl.text(look.value_text, make_point(X{std::max(inset, look.track_len - inset - vw)}, Y{2}),
            slider_caption_size, t.text);
}

void draw_slider(DrawList& dl, const SliderLook& look, const WidgetNode& node) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    auto track_bg = vs.hovered ? t.track_hover : t.track;
    auto thumb_color = vs.pressed ? t.accent_active
                     : vs.hovered ? t.accent_hover
                     : t.accent;

    if (look.vertical) {
        X track_x{(slider_widget_extent - slider_track_thick) / 2.f};
        dl.filled_rect(make_rect(track_x, Y{0}, Width{slider_track_thick}, Height{look.track_len}), track_bg);
        Y thumb_y{(1.f - look.ratio) * (look.track_len - slider_thumb_len)};
        dl.filled_rect(make_rect(X{0}, thumb_y, Width{slider_widget_extent}, Height{slider_thumb_len}), thumb_color);
        if (vs.focus_visible)
            draw_focus_ring(dl, Width{slider_widget_extent}, Height{look.track_len}, t);
        return;
    }

    float top = look.label.empty() ? 0.f : slider_caption_h;
    if (top > 0.f) draw_slider_caption(dl, look, t);
    Y track_y{top + (slider_widget_extent - slider_track_thick) / 2.f};
    X thumb_x{look.ratio * (look.track_len - slider_thumb_len)};
    if (t.corner_radius > 0.f) {
        // A pill track, the part up to the thumb filled with the theme's gradient, and a round
        // thumb ringed in white. The knob stays inside the box the layout gave the widget: at
        // either end its centre is pulled in rather than hanging half a knob over the edge (a
        // leaf is measured from what it draws, so an overhang also grew the slider).
        constexpr float pill = slider_track_thick / 2.f;
        constexpr float knob = 18.f;
        constexpr float half = knob / 2.f;
        const float centre_x = std::clamp(thumb_x.raw() + slider_thumb_len / 2.f, half,
                                          std::max(half, look.track_len - half));
        // The knob is shorter than the classic thumb bar: a clear rect keeps the widget's height.
        dl.filled_rect(make_rect(X{0}, Y{top}, Width{look.track_len}, Height{slider_widget_extent}), Color::rgba(0, 0, 0, 0));
        dl.rounded_rect(make_rect(X{0}, track_y, Width{look.track_len}, Height{slider_track_thick}), track_bg, pill);
        delegate_detail::fill_gradient(
            dl, make_rect(X{0}, track_y, Width{centre_x}, Height{slider_track_thick}),
            delegate_detail::gradient_state(t.primary_fill, thumb_color, false), pill);
        const Point centre{X{centre_x}, Y{track_y.raw() + slider_track_thick / 2.f}};
        const Rect ring{Point{X{centre.x.raw() - half}, Y{centre.y.raw() - half}}, Size{Width{knob}, Height{knob}}};
        dl.rounded_rect(ring, Color::rgba(255, 255, 255), half);
        const Rect dot{Point{X{centre.x.raw() - half + 3.f}, Y{centre.y.raw() - half + 3.f}},
                       Size{Width{knob - 6.f}, Height{knob - 6.f}}};
        dl.rounded_rect(dot, thumb_color, (knob - 6.f) / 2.f);
    } else {
        dl.filled_rect(make_rect(X{0}, track_y, Width{look.track_len}, Height{slider_track_thick}), track_bg);
        dl.filled_rect(make_rect(thumb_x, Y{top}, Width{slider_thumb_len}, Height{slider_widget_extent}), thumb_color);
    }
    if (vs.focus_visible)
        draw_focus_ring(dl, Width{look.track_len}, Height{top + slider_widget_extent}, t);
}

} // namespace delegate_detail

float Widget<Button>::intrinsic_width(const Field<Button>& f, const WidgetNode& n) {
    const auto& b = f.get();
    if (b.text.empty() && b.icon) return 32.f;   // an icon alone: square
    float icon = b.icon ? icon_size + icon_gap : 0.f;
    const auto* m = node_theme(n).measurer;
    float keys = b.shortcut.key ? shortcut_gap + text_width(m, shortcut_text(b.shortcut), 14.f) : 0.f;
    return std::max(b.flat ? 34.f : 48.f, 16.f + icon + text_width(m, b.text, 14.f) + keys);   // 8 pt each side
}

void Widget<Button>::describe(const Field<Button>& f, AccessInfo& a) {
    a.name = f.get().text;
    a.checked = f.get().checked;
}

void Widget<Button>::record(DrawList& dl, const Field<Button>& field, WidgetNode& node) {
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    Width w = delegate_detail::widget_w(node);
    const Height h{t.button_h};
    const Y text_y{control_text_top(t.button_h)};
    const auto& b = field.get();
    bool down = vs.pressed || b.checked.value_or(false);
    const bool on = b.checked.value_or(false);
    Color bg = b.primary ? (down ? t.primary_active : vs.hovered ? t.primary_hover : t.primary)
                         : (down ? t.button_active : vs.hovered ? t.button_hover : t.button);
    const Rect box = delegate_detail::make_rect(X{0}, Y{0}, w, h);
    // A primary button, and a toggle that is on, are filled with their theme's gradient; a theme
    // without one (the classic looks) keeps the flat colours, and an ordinary button stays plain.
    const Gradient& theme_fill = on ? t.accent_fill : t.primary_fill;
    const Color state = on ? (down ? t.accent_active : vs.hovered ? t.accent_hover : t.accent)
                           : (down ? t.primary_active : vs.hovered ? t.primary_hover : t.primary);
    const bool gradient = (on || b.primary) && !theme_fill.solid();
    if (gradient)
        delegate_detail::fill_gradient(dl, box, delegate_detail::gradient_state(theme_fill, state, vs.pressed || vs.hovered),
                                       t.corner_radius);
    else if (!b.flat || down || vs.hovered)
        delegate_detail::fill_box(dl, box, bg, t.corner_radius);
    else
        dl.filled_rect(box, Color::rgba(0, 0, 0, 0));   // nothing to see, all of it to press
    // Only a primary button is outlined: a border is what marks a text field.
    if (b.primary)
        delegate_detail::outline_box(dl, delegate_detail::make_rect(X{0.5f}, Y{0.5f}, w - Width{1.f}, h - Height{1.f}),
                                     t.primary_outline, 1.0f, t.corner_radius);
    const float icon_w = b.icon ? icon_size + (b.text.empty() ? 0.f : icon_gap) : 0.f;
    const float keys_w = b.shortcut.key ? shortcut_gap + text_width(t.measurer, shortcut_text(b.shortcut), 14.f) : 0.f;
    const std::string text = delegate_detail::cut_to(node, b.text, w.raw() - 16.f - icon_w - keys_w, 14.f);
    // In a button wider than its label the label is centred, unless a shortcut takes the right side.
    const float label_w = icon_w + text_width(t.measurer, text, 14.f);
    float x = b.shortcut.key ? 8.f : std::max(8.f, (w.raw() - label_w) / 2);
    Color fg = b.primary || gradient ? t.text_on_primary : t.text;
    if (b.icon) {
        dl.image(b.icon, Rect{Point{X{x}, Y{(h.raw() - icon_size) / 2}}, Size{Width{icon_size}, Height{icon_size}}},
                 icon_tint(b.icon, fg));
        x += icon_size + icon_gap;
    }
    if (!text.empty()) dl.text(text, delegate_detail::make_point(X{x}, text_y), 14, fg);
    if (b.shortcut.key) {
        auto keys = shortcut_text(b.shortcut);
        float kx = w.raw() - 8.f - text_width(t.measurer, keys, 14.f);
        dl.text(keys, delegate_detail::make_point(X{kx}, text_y), 14, b.primary ? fg : t.text_muted);
    }
    if (vs.focus_visible)
        delegate_detail::draw_focus_ring(dl, w, h, t);
}

ShortcutMatch Widget<Button>::try_shortcut(Field<Button>& field, Shortcut pressed, WidgetNode&) {
    const auto found = match(field.get().shortcut, pressed);
    if (found != ShortcutMatch::Whole) return found;
    press(field);
    return ShortcutMatch::Whole;
}

void Widget<Button>::press(Field<Button>& field) {
    auto btn = field.get();
    btn.click_count++;
    if (btn.checked) btn.checked = !*btn.checked;
    field.set(btn);
}

void Widget<Button>::handle_input(Field<Button>& field, const InputEvent& ev, WidgetNode& node) {
    if (delegate_detail::is_activation_event(ev, node)) press(field);
}

void Widget<Choice>::describe(const Field<Choice>& f, AccessInfo& a) {
    if (auto* s = f.get().chosen()) a.value = *s;
}

} // namespace prism::ui
