#pragma once

#include <prism/ui/widget_node.hpp>

// A small ring that turns where something is at work: on a tab, on a side bar's icon.
namespace prism::ui::busy_ring {

inline constexpr float radius = 3.5f;
inline constexpr double turn_s = 1.0;
inline constexpr auto frame = std::chrono::milliseconds(80);

// Three quarters of a circle around `center`, `seconds` into its turning.
std::vector<Point> arc(Point center, double seconds);

// Draws it as it is now, and has `node` drawn again for the next frame.
void draw(DrawList& dl, Point center, Color ink, WidgetNode& node);

} // namespace prism::ui::busy_ring
