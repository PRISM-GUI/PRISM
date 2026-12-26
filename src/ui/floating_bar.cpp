#include <prism/ui/floating_bar.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>

namespace prism::ui {

namespace {
constexpr float grip_w = 16.f, dot = 2.f, dot_step = 5.f;

// The share of `room` a drag of `moved` ends at.
float share(float before, float moved, float room) { return room > 0.f ? std::clamp(before + moved / room, 0.f, 1.f) : before; }
}

void Widget<FloatingBar>::record(DrawList& dl, const Field<FloatingBar>&, WidgetNode& node) {
    set_node_cursor(node, CursorShape::Pointer);
    const auto& t = node_theme(node);
    const auto* state = node.find_state<BarGripState>();
    const bool lit = node_vs(node).hovered || (state && state->press);
    const float h = delegate_detail::default_widget_h.raw();
    dl.filled_rect(Rect{Point{X{0}, Y{0}}, Size{Width{grip_w}, Height{h}}}, Color::rgba(0, 0, 0, 0));   // all of it takes the press
    const float x = (grip_w - dot_step - dot) / 2.f, y = (h - 2.f * dot_step - dot) / 2.f;
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 2; ++column)
            dl.filled_rect(Rect{Point{X{x + float(column) * dot_step}, Y{y + float(row) * dot_step}}, Size{Width{dot}, Height{dot}}},
                           lit ? t.text : t.text_muted);
}

void Widget<FloatingBar>::handle_input(Field<FloatingBar>& field, const InputEvent& ev, WidgetNode& node) {
    auto& state = node.get_or_create<BarGripState>();
    // Events come in the grip's coordinates; back to the window's, since the grip moves.
    const auto in_window = [&](Point p) { return Point{p.x + DX{node.cached_hit_rect.origin.x.raw()}, p.y + DY{node.cached_hit_rect.origin.y.raw()}}; };
    auto bar = field.get();
    if (auto* mb = std::get_if<MouseButton>(&ev); mb && mb->button == input::buttons::left) {
        state.press.reset();
        if (mb->pressed && mb->clicks == 2) {
            const FloatingBar first{};
            bar.across = first.across, bar.down = first.down;
        } else if (mb->pressed) {
            state.press = {in_window(mb->position), bar.across, bar.down};
        }
        node.dirty = true;
    } else if (auto* mm = std::get_if<MouseMove>(&ev); mm && state.press) {
        const Offset moved = in_window(mm->position) - state.press->pointer;
        bar.across = share(state.press->across, moved.dx.raw(), state.room.w.raw());
        bar.down = share(state.press->down, moved.dy.raw(), state.room.h.raw());
    }
    if (bar != field.get()) field.set(bar);
}

} // namespace prism::ui
