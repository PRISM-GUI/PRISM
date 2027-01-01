#include <prism/delegates/busy_ring.hpp>

#include <cmath>
#include <numbers>

namespace prism::ui::busy_ring {

std::vector<Point> arc(Point center, double seconds) {
    constexpr int pieces = 12;
    constexpr double whole = 2. * std::numbers::pi, length = 0.75 * whole;
    const double begin = std::fmod(seconds / turn_s, 1.) * whole;
    std::vector<Point> out;
    for (int i = 0; i <= pieces; ++i) {
        const double at = begin + length * i / pieces;
        out.push_back({center.x + DX{radius * static_cast<float>(std::cos(at))}, center.y + DY{radius * static_cast<float>(std::sin(at))}});
    }
    return out;
}

void draw(DrawList& dl, Point center, Color ink, WidgetNode& node) {
    const auto now = std::chrono::steady_clock::now();
    dl.polyline(arc(center, std::chrono::duration<double>(now.time_since_epoch()).count()), ink, 1.5f);
    node.redraw_at = now + frame;   // the tree's tick redraws it then
}

} // namespace prism::ui::busy_ring
