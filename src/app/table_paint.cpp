#include <prism/app/table_paint.hpp>

#include <prism/delegates/dropdown_delegates.hpp>
#include <prism/ui/table_ops.hpp>

#include <algorithm>

namespace prism::app::widget_detail {
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;

// The editor over a cell being edited (clip-relative): a field, the selection, the text and the
// caret; outlined in the error colour when the source refused the last commit.
void paint_cell_editor(DrawList& dl, const CellEdit& e, const LineView& view, Size cell, const Theme& theme) {
    draw_line_editor(dl, e.text, e.rejected, Rect{Point{X{0}, Y{0}}, cell}, table_font, theme, view);
}

bool aligns_right(const TableState& ts, size_t c) { return ts.source.align_right && ts.source.align_right(c); }

// Where a column's text starts: at `left`, or so that it ends at `right`.
X column_text_x(const TableState& ts, size_t c, std::string_view text, X left, float right, const Theme& theme) {
    if (!aligns_right(ts, c)) return left;
    return X{std::max(left.raw(), right - text_width(theme.measurer, text, table_font))};
}

// The width a cell leaves its text, which starts at `x`.
float cell_text_room(const TableState& ts, size_t row, size_t c, Width cw, X x) {
    return cw.raw() - x.raw() - (shows_choice_arrow(ts, row, c) ? 18.f : 4.f);
}

CellGraph cell_graph(const TableState& ts, size_t row, size_t c) {
    return ts.source.cell_graph ? ts.source.cell_graph(row, c) : CellGraph{};
}

// An outline's first column: the arrow that folds a row, before the rest; its text further in for a deeper row.
// None while a sort or a filter shows the rows flat.
float fold_room(const TableState& ts, size_t c) {
    const auto shown = shown_columns(ts);
    return ts.folded && !shown.empty() && c == shown.front() ? fold_arrow_w : 0.f;
}
float depth_indent(const TableState& ts, size_t row, size_t c) {
    constexpr float per_level = 12.f;
    return ts.folded && fold_room(ts, c) > 0.f ? per_level * static_cast<float>(std::max(0, ts.source.row_depth(row))) : 0.f;
}

// After the fold arrow, a 16 px icon and its gap, then the graph; an outline's deeper rows further in.
X cell_text_left(const TableState& ts, size_t row, size_t c, const CellGraph& graph, const Theme& theme) {
    const bool image = ts.source.cell_image && ts.source.cell_image(row, c);
    return X{fold_room(ts, c) + (image ? 24.f : 4.f) + cell_graph_width(graph, theme) + depth_indent(ts, row, c)};
}

// What the pointer says at `local` (the table's coordinates): what the source has to say of the cell, else its
// whole text when the cell cuts it.
std::string cell_tip(const TableState& ts, Point local, const Theme& theme) {
    const float y = local.y.raw() - header_height(ts).raw();
    if (y < 0.f || ts.editing || ts.row_height.raw() <= 0.f) return {};
    const auto view_pos = static_cast<size_t>((y + ts.scroll_y.raw()) / ts.row_height.raw());
    const auto edges = column_edges(ts);
    const auto pos = column_at(edges, local.x.raw() + ts.scroll_x.raw());
    if (!pos || view_pos >= view_count(ts)) return {};
    const size_t row = source_row(ts, view_pos), c = shown_columns(ts)[*pos];
    if (auto said = ts.source.cell_tooltip ? ts.source.cell_tooltip(row, c) : std::string{}; !said.empty()) return said;
    if (ts.source.cell_check && ts.source.cell_check(row, c)) return {};
    auto text = ts.source.cell_text(row, c);
    const float room = cell_text_room(ts, row, c, Width{edges[*pos + 1] - edges[*pos]}, cell_text_left(ts, row, c, cell_graph(ts, row, c), theme));
    return fit_text(theme.measurer, text, room, table_font) == text ? std::string{} : text;
}

// A cell's content (clip-relative, `cw` wide): its box, or its icon and text, and the arrow of a
// choice cell at its right end.
void paint_cell(DrawList& dl, TableState& ts, size_t row, size_t c, Width cw, const Theme& theme) {
    constexpr float box = 16.f;
    Y mid{(ts.row_height.raw() - box) / 2};
    const float fold = fold_room(ts, c);
    if (fold > 0.f && ts.folded && has_child_rows(ts, row))   // ▾ open, ▸ closed; none while shown flat
        dl.text(row_is_open(ts, row) ? "\xe2\x96\xbe" : "\xe2\x96\xb8", Point{X{4.f}, Y{4.f}}, table_font, theme.text_muted);
    if (auto on = ts.source.cell_check ? ts.source.cell_check(row, c) : std::nullopt)
        return draw_check_box(dl, X{fold + 4.f}, mid, *on, WidgetVisualState{}, theme);
    const auto graph = cell_graph(ts, row, c);
    const X x = cell_text_left(ts, row, c, graph, theme);
    const float indent = depth_indent(ts, row, c);
    draw_cell_graph(dl, graph, X{x.raw() - indent - cell_graph_width(graph, theme)}, ts.row_height, theme, ts.painted_at, indent);
    ts.pulsing = ts.pulsing || (graph.pulse && graph.dot >= 0);
    if (auto img = ts.source.cell_image ? ts.source.cell_image(row, c) : nullptr) {
        dl.image(img, Rect{Point{X{fold + 4.f}, mid}, Size{Width{box}, Height{box}}}, icon_tint(img, theme.text));
    }
    const float room = cell_text_room(ts, row, c, cw, x);
    auto text = fit_text(theme.measurer, ts.source.cell_text(row, c), room, table_font);
    const X at = column_text_x(ts, c, text, x, x.raw() + room, theme);
    dl.text(std::move(text), Point{at, Y{4.f}}, table_font, theme.text);
    if (shows_choice_arrow(ts, row, c))
        dl.text("\xe2\x96\xbe", Point{X{cw.raw() - 16.f}, Y{4.f}}, table_font, theme.text_muted);
}

// Paints one row (recycled from the pool when possible): zebra/selection
// background, per-cell clipped text, and column dividers.
WidgetNode paint_table_row(TableState& ts, size_t view_pos, const std::vector<float>& edges, const Theme& theme) {
    WidgetNode wn;
    if (!ts.pool.empty()) {
        wn = std::move(ts.pool.back());
        ts.pool.pop_back();
    }
    wn.id = 0;  // cells are hit-test transparent; the table container handles input
    wn.dirty = true;
    wn.draws.clear();
    wn.theme = &theme;

    size_t row = source_row(ts, view_pos);
    const bool selected = is_selected(ts, row);
    auto bg = selected          ? theme.table_selected
            : view_pos % 2 == 0 ? theme.table_row_even
                                : theme.table_row_odd;
    float dx = -ts.scroll_x.raw();
    Width total_w{std::max(edges.back() + dx, ts.viewport_w.raw())};
    const Rect band{Point{X{0}, Y{0}}, Size{total_w, ts.row_height}};
    // A rounded theme rounds the band under a selected row; the classic look keeps it square.
    delegate_detail::fill_box(wn.draws, band, bg,
                              selected ? std::min(theme.corner_radius, ts.row_height.raw() / 2.f) : 0.f);

    auto shown = shown_columns(ts);
    for (size_t pos = 0; pos < shown.size(); ++pos) {
        size_t c = shown[pos];
        X cx{edges[pos] + dx};
        Width cw{edges[pos + 1] - edges[pos]};
        wn.draws.clip_push(Point{cx, Y{0}}, Size{cw, ts.row_height});
        if (auto fill = ts.source.cell_fill ? ts.source.cell_fill(row, c) : std::nullopt)
            wn.draws.filled_rect(Rect{Point{X{0}, Y{0}}, Size{cw, ts.row_height}}, *fill);
        if (ts.editing && ts.editing->row == row && ts.editing->column == c)
            paint_cell_editor(wn.draws, *ts.editing, ts.text_view, Size{cw, ts.row_height}, theme);
        else
            paint_cell(wn.draws, ts, row, c, cw, theme);
        wn.draws.clip_pop();
        if (pos > 0)
            wn.draws.filled_rect(Rect{Point{cx, Y{0}}, Size{Width{1.f}, ts.row_height}},
                                 theme.table_divider);
    }
    return wn;
}

static_assert(choice_option_h == dropdown_detail::dd_option_h.raw());

// The list open on a choice cell, in `area` (the table's coordinates); nothing when none is open.
DrawList choice_list_draws(const TableState& ts, Rect area, const Theme& theme) {
    DrawList dl;
    if (!ts.choosing) return dl;
    const auto& c = *ts.choosing;
    dropdown_detail::DropdownLabelResolver labels{[&c](size_t i) { return c.options[i]; }, c.options.size()};
    dropdown_detail::draw_option_list(dl, area, labels, c.highlighted, theme);
    return dl;
}

void draw_sort_arrow(DrawList& dl, X right, bool descending, Color c) {
    float x = right.raw() - 14.f, y = 12.f, w = 8.f, h = 5.f;
    if (descending)
        dl.filled_polygon({Point{X{x}, Y{y - h / 2}}, Point{X{x + w}, Y{y - h / 2}},
                           Point{X{x + w / 2}, Y{y + h / 2}}}, c);
    else
        dl.filled_polygon({Point{X{x + w / 2}, Y{y - h / 2}}, Point{X{x + w}, Y{y + h / 2}},
                           Point{X{x}, Y{y + h / 2}}}, c);
}

// Where a dragged header would land: a bar on the gap between two columns.
void draw_drop_marker(DrawList& dl, const TableState& ts, const std::vector<float>& edges, float dx, const Theme& theme) {
    const auto& d = *ts.header_drag;
    size_t to = drop_position(edges, d.position, d.x);
    size_t gap = to < d.position ? to : to + 1;   // `to` counts the columns without the dragged one
    float x = edges[std::min(gap, edges.size() - 1)] + dx;
    dl.filled_rect(Rect{Point{X{x - 1.5f}, Y{filter_band_height(ts).raw()}}, Size{Width{3.f}, ts.row_height}}, theme.accent);
}

// The "Fuzzy" button at the box's right end, left of the clear button: lit while the filter is
// fuzzy. As tall as the row less an inset at the top and the bottom.
void paint_fuzzy_button(DrawList& dl, const TableState& ts, const Theme& theme) {
    const auto left = fuzzy_button_left(ts);
    if (!left) return;
    constexpr float margin = 2.f, inset_top = 4.f;
    const bool on = filter_is_fuzzy(ts);
    Rect button{Point{X{*left + margin}, Y{inset_top}},
                Size{Width{ts.fuzzy_button_w.raw() - 2.f * margin}, Height{ts.row_height.raw() - 2.f * inset_top}}};
    delegate_detail::fill_box(dl, button, on ? theme.accent : theme.surface_hover, theme.corner_radius);
    const float text_w = text_width(theme.measurer, "Fuzzy", filter_fuzzy_label_size);
    const float text_h = line_height(theme.measurer, filter_fuzzy_label_size);
    dl.text("Fuzzy", Point{X{button.origin.x.raw() + (button.extent.w.raw() - text_w) / 2.f},
                           Y{button.origin.y.raw() + (button.extent.h.raw() - text_h) / 2.f}}, filter_fuzzy_label_size,
            on ? theme.text_on_primary : theme.text);
}

// The filter box in its band: the editor while typing, else the text or a muted "Filter"; the Fuzzy
// button, and an x at the right end that clears it (table_input_detail::on_clear_button).
void paint_filter_box(DrawList& dl, const TableState& ts, const Theme& theme) {
    float h = ts.row_height.raw();
    const Rect box = filter_text_box(ts);
    const auto& text = filter_text(ts);
    if (ts.filter_edit) {
        draw_line_editor(dl, *ts.filter_edit, false, box, table_font, theme, ts.text_view);
    } else {
        delegate_detail::fill_box(dl, box, theme.surface, theme.corner_radius);
        dl.text(text.empty() ? std::string("Filter") : text, Point{X{8.f}, Y{4.f}}, table_font,
                text.empty() ? theme.text_muted : theme.text);
    }
    if (!text.empty())
        dl.text("\u00d7", Point{X{ts.viewport_w.raw() - h + 6.f}, Y{3.f}}, 16.f, theme.text_muted);
    paint_fuzzy_button(dl, ts, theme);
}

// Renders the filter box and the header cells into overlay_draws (picked up by table flatten).
void render_table_header(WidgetNode& node, const TableState& ts, const std::vector<float>& edges, const Theme& theme) {
    node.overlay_draws.clear();
    if (ts.filter_shown) paint_filter_box(node.overlay_draws, ts, theme);
    float top = filter_band_height(ts).raw();
    auto sort = ts.sort.get();
    float dx = -ts.scroll_x.raw();
    auto shown = shown_columns(ts);
    for (size_t pos = 0; pos < shown.size(); ++pos) {
        size_t c = shown[pos];
        X cx{edges[pos] + dx};
        X right{edges[pos + 1] + dx};
        Width cw{edges[pos + 1] - edges[pos]};
        node.overlay_draws.clip_push(Point{cx, Y{top}}, Size{cw, ts.row_height});  // origin moves to (cx, top)
        const bool sorted = sort && sort->column == c;
        const float text_right = cw.raw() - (sorted ? 20.f : 4.f);   // the sort arrow's room
        auto title = fit_text(theme.measurer, ts.column_header(c), text_right - 4.f, table_font);
        const X at = column_text_x(ts, c, title, X{4.f}, text_right, theme);
        node.overlay_draws.text(std::move(title), Point{at, Y{4.f}}, table_font, theme.table_header_text);
        if (sorted)
            draw_sort_arrow(node.overlay_draws, X{cw.raw()}, sort->descending, theme.table_header_text);
        node.overlay_draws.clip_pop();
        node.overlay_draws.filled_rect(Rect{Point{right, Y{top + 4.f}},
                                            Size{Width{1.f}, ts.row_height - Height{8.f}}},
                                       theme.table_header_divider);
    }
    if (ts.header_drag && ts.header_drag->moving) draw_drop_marker(node.overlay_draws, ts, edges, dx, theme);
}

} // namespace prism::app::widget_detail
