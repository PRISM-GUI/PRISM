#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>

#include <cstdint>
#include <string>
#include <vector>

// What a table draws before a cell's text for a history: the lanes of its branches running from row to
// row, a dot on the row's own lane, then the names standing on it. The table's rows draw it one by one,
// so a source only says what crosses each row.
namespace prism::ui {

enum class LaneSpan : std::uint8_t {
    through,   // from the row's top edge to its bottom one
    above,     // from the top edge to the dot's height
    below      // from the dot's height to the bottom edge
};

struct LaneLine {
    int from = 0, to = 0;   // lanes, counted from the left: where it is at its upper end, and at its lower one
    LaneSpan span = LaneSpan::through;
    int color = 0;          // any number: the theme's wire colours in turn
};

struct CellLabel {
    std::string text;
    int color = 0;
};

struct CellGraph {
    int dot = -1;           // the lane it stands on; -1: none
    int color = 0;          // the dot's
    bool hollow = false;
    std::vector<LaneLine> lines{};
    std::vector<CellLabel> labels{};
};

// The room the graph takes from the cell's left, nothing for an empty one.
float cell_graph_width(const CellGraph& graph, const Theme& theme);
// Drawn from `left` in a cell of `row_height`.
void draw_cell_graph(render::DrawList& dl, const CellGraph& graph, core::X left, core::Height row_height, const Theme& theme);

} // namespace prism::ui
