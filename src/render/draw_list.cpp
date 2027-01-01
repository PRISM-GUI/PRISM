#include <prism/render/draw_list.hpp>

#include <type_traits>
#include <variant>
#include <vector>

namespace prism::render {

Rect DrawList::bounding_box() const {
    RectBounds bounds;
    // Inside a clip only what the clip lets through counts: a widget that draws something
    // scrolled out of its own view (a caret, a selection) must not grow its measured size.
    std::vector<Rect> clips;
    auto expand = [&](Rect r) {
        if (!clips.empty()) {
            auto cut = clip_closed(r, clips.back());
            if (!cut) return;
            r = *cut;
        }
        bounds.expand(r);
    };
    for (const auto& cmd : commands) {
        std::visit([&](const auto& c) {
            using C = std::remove_cvref_t<decltype(c)>;
            if constexpr (std::is_same_v<C, ClipPush>) {
                expand(c.rect);   // the clipped area itself is part of the widget
                clips.push_back(clips.empty() ? c.rect : clips.back().intersect(c.rect));
            } else if constexpr (std::is_same_v<C, ClipPop>) {
                if (!clips.empty()) clips.pop_back();
            } else if constexpr (requires { c.rect; })
                expand(c.rect);
            else if constexpr (requires { c.center; c.radius; }) {
                expand({Point{X{c.center.x.raw() - c.radius}, Y{c.center.y.raw() - c.radius}},
                        Size{Width{2 * c.radius}, Height{2 * c.radius}}});
            }
            else if constexpr (requires { c.points; }) {
                for (const auto& p : c.points)
                    expand({p, Size{Width{0}, Height{0}}});
            }
            else if constexpr (requires { c.from; c.to; }) {
                expand({c.from, Size{Width{0}, Height{0}}});
                expand({c.to, Size{Width{0}, Height{0}}});
            }
            else if constexpr (requires { c.origin; })
                expand({c.origin, Size{Width{0}, Height{c.size}}});
        }, cmd);
    }
    return bounds.rect();
}

std::size_t DrawList::approx_bytes() const {
    std::size_t total = commands.capacity() * sizeof(DrawCmd);
    for (const auto& cmd : commands) {
        std::visit([&](const auto& c) {
            if constexpr (requires { c.text; }) total += c.text.capacity();
            if constexpr (requires { c.points; })
                total += c.points.capacity() * sizeof(Point);
        }, cmd);
    }
    return total;
}

void fade(DrawList& dl, float factor) {
    auto scaled = [factor](std::uint8_t a) { return static_cast<std::uint8_t>(a * factor + 0.5f); };
    for (auto& cmd : dl.commands)
        std::visit([&](auto& c) {
            if constexpr (requires { c.color.a; }) c.color.a = scaled(c.color.a);
            if constexpr (requires { c.alpha; }) c.alpha = scaled(c.alpha);
            if constexpr (requires { c.from.a; c.to.a; }) {
                c.from.a = scaled(c.from.a);
                c.to.a = scaled(c.to.a);
            }
        }, cmd);
}

} // namespace prism::render
