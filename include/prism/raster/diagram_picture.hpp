#pragma once

// A nodes::Diagram as a picture, with no window: laid out on a board of its own, drawn by the
// software rasterizer (so a report, a test or an agent can see it).

#include <prism/nodes/diagram.hpp>
#include <prism/ui/context.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace prism::raster {

struct Picture {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;   // 4 bytes a pixel, rows top to bottom
};

// The whole diagram in the default theme, tidied if it was asked to be and as small as it fits,
// each side at most `max_side` pixels (drawn smaller to fit, down to nodes::min_zoom). It uses the
// diagram's own zoom and pan: a diagram that is also in a window would move there, so draw another.
// simplify: the embedded faces hold Latin letters only; another script shows as boxes. Pass Fonts
// made from full faces to draw_board (diagram_picture.cpp) when a caller needs one.
Picture draw_diagram(nodes::Diagram& diagram, int max_side = 1600);

// The whole diagram as an SVG file, without the board's grid, the cards where they are and at their
// natural size (smaller when a side would pass 16384). It is drawn from a copy: one in a window does not move.
std::string diagram_svg(const nodes::Diagram& diagram, const ui::Theme& theme = ui::dark_theme());

} // namespace prism::raster
