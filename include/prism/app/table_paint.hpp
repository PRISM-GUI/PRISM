#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/table.hpp>
#include <prism/ui/widget_node.hpp>

#include <cstddef>
#include <string>
#include <vector>

// What a table draws for its visible rows and its header; `edges` are the column edges
// (ui::column_edges). Pure drawing: WidgetTree::materialize_table places the results.
namespace prism::app::widget_detail {
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;

// What the pointer says at `local` (the table's coordinates): what the source has to say of the cell, else its
// whole text when the cell cuts it.
std::string cell_tip(const TableState& ts, Point local, const Theme& theme);

// Paints one row (recycled from the pool when possible): zebra/selection
// background, per-cell clipped text, and column dividers.
WidgetNode paint_table_row(TableState& ts, size_t view_pos, const std::vector<float>& edges, const Theme& theme);

// The list open on a choice cell, in `area` (the table's coordinates); nothing when none is open.
DrawList choice_list_draws(const TableState& ts, Rect area, const Theme& theme);

// The filter box in its band: the editor while typing, else the text or a muted "Filter"; the Fuzzy
// button, and an x at the right end that clears it (table_input_detail::on_clear_button).
void paint_filter_box(DrawList& dl, const TableState& ts, const Theme& theme);

// Renders the filter box and the header cells into overlay_draws (picked up by table flatten).
void render_table_header(WidgetNode& node, const TableState& ts, const std::vector<float>& edges, const Theme& theme);

} // namespace prism::app::widget_detail
