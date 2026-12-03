#pragma once

#include <prism/ui/delegate.hpp>

#include <algorithm>
#include <optional>
#include <utility>

// A thin strip on the edge of something the user sizes by dragging it (an open auto-hidden
// panel's inner edge): the drag changes `size` by how far the pointer moved along the grip's
// axis since the press, so the grip may move with the edge it sits on.
namespace prism::ui {

template <Orientation O>   // Horizontal: dragged left and right
struct SizeGrip {
    float size = 0.f;
    float sign = 1.f;        // +1: moving right (or down) grows `size`
    float min = 120.f;
    std::optional<std::pair<float, float>> press{};   // the pointer (window coordinates) and the size at the press
    bool operator==(const SizeGrip&) const = default;
};

namespace size_grip_detail {
inline constexpr float thickness = 6.f;
}

template <Orientation O>
struct Widget<SizeGrip<O>> {
    static constexpr bool horizontal = O == Orientation::Horizontal;
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr bool expand = true;
    static constexpr ExpandAxis expand_axis = horizontal ? ExpandAxis::Vertical : ExpandAxis::Horizontal;

    static void record(DrawList& dl, const Field<SizeGrip<O>>& field, WidgetNode& node) {
        set_node_cursor(node, horizontal ? CursorShape::ResizeEW : CursorShape::ResizeNS);
        auto& t = *node.theme;
        auto lit = node_vs(node).hovered || field.get().press;
        // As long as the edge it is given (its hit area is what it draws); 1 before the layout.
        auto room = node_allocated(node);
        Size s = horizontal ? Size{Width{size_grip_detail::thickness}, Height{std::max(1.f, room.h.raw())}}
                            : Size{Width{std::max(1.f, room.w.raw())}, Height{size_grip_detail::thickness}};
        dl.filled_rect(Rect{Point{X{0}, Y{0}}, s}, lit ? t.accent : Color::rgba(0, 0, 0, 0));
    }

    static void handle_input(Field<SizeGrip<O>>& field, const InputEvent& ev, WidgetNode& node) {
        // Events come in the grip's coordinates; back to the window's, since the grip moves.
        auto along = [&](Point p) {
            return horizontal ? p.x.raw() + node.cached_hit_rect.origin.x.raw()
                              : p.y.raw() + node.cached_hit_rect.origin.y.raw();
        };
        auto g = field.get();
        if (auto* mb = std::get_if<MouseButton>(&ev)) {
            g.press = mb->pressed ? std::optional{std::pair{along(mb->position), g.size}} : std::nullopt;
            return field.set(g);
        }
        if (auto* mm = std::get_if<MouseMove>(&ev); mm && g.press) {
            g.size = std::max(g.min, g.press->second + g.sign * (along(mm->position) - g.press->first));
            if (g != field.get()) field.set(g);
        }
    }
};

} // namespace prism::ui
