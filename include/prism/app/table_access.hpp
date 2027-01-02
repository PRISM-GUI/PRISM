#pragma once
// A table's rows and cells for assistive technologies (app/access_tree.hpp): those on screen.
#include <prism/ui/access.hpp>
#include <prism/ui/table_ops.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace prism::app {

namespace table_access_detail {
using namespace prism::core;
using namespace prism::ui;

AccessPart cell_part(const TableState& ts, size_t row, size_t column);

AccessPart row_part(const TableState& ts, size_t position, const std::vector<size_t>& columns);

AccessPart header_part(const TableState& ts, const std::vector<size_t>& columns);

bool in_sight(const TableState& ts, const Rect& row);
} // namespace table_access_detail

// The titles' row, then the rows in sight.
std::vector<ui::AccessPart> table_parts(const ui::TableState& ts);

} // namespace prism::app
