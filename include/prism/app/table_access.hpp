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

inline AccessPart cell_part(const TableState& ts, size_t row, size_t column) {
    AccessPart cell{.info = {.role = Role::Cell}, .bounds = cell_rect(ts, row, column)};
    if (ts.source.cell_check) cell.info.checked = ts.source.cell_check(row, column);
    if (!cell.info.checked) cell.info.name = ts.source.cell_text(row, column);
    return cell;
}

inline AccessPart row_part(const TableState& ts, size_t position, const std::vector<size_t>& columns) {
    const size_t row = source_row(ts, position);
    const Rect band = cell_rect(ts, row, columns.front());
    AccessPart part{.info = {.role = Role::Row, .selected = is_selected(ts, row), .row_index = position},
                    .bounds = {Point{X{0}, band.origin.y}, Size{ts.viewport_w, band.extent.h}}};
    for (const size_t column : columns) part.children.push_back(cell_part(ts, row, column));
    return part;
}

inline AccessPart header_part(const TableState& ts, const std::vector<size_t>& columns) {
    const Y top{filter_band_height(ts).raw()};
    const auto edges = column_edges(ts);
    AccessPart part{.info = {.role = Role::Row}, .bounds = {Point{X{0}, top}, Size{ts.viewport_w, ts.row_height}}};
    for (size_t i = 0; i < columns.size(); ++i)
        part.children.push_back({.info = {.role = Role::ColumnHeader, .name = std::string{ts.column_header(columns[i])}},
                                 .bounds = {Point{X{edges[i] - ts.scroll_x.raw()}, top}, Size{Width{edges[i + 1] - edges[i]}, ts.row_height}}});
    return part;
}

inline bool in_sight(const TableState& ts, const Rect& row) {
    const float top = row.origin.y.raw(), first = header_height(ts).raw();
    return top + row.extent.h.raw() > first && top < first + ts.viewport_h.raw();
}
} // namespace table_access_detail

// The titles' row, then the rows in sight.
inline std::vector<ui::AccessPart> table_parts(const ui::TableState& ts) {
    using namespace table_access_detail;
    const auto columns = shown_columns(ts);
    if (columns.empty()) return {};
    std::vector<AccessPart> parts{header_part(ts, columns)};
    for (size_t position = ts.visible_start.raw(); position < ts.visible_end.raw() && position < view_count(ts); ++position)
        if (auto row = row_part(ts, position, columns); in_sight(ts, row.bounds)) parts.push_back(std::move(row));
    return parts;
}

} // namespace prism::app
