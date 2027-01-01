#pragma once

#include <prism/ui/filter_words.hpp>
#include <prism/ui/table.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <iterator>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <limits>
#include <utility>
#include <vector>

namespace prism::ui {

inline constexpr float min_column_w = 24.f;
inline constexpr float resize_grip = 4.f;

// ---- Sorting ---------------------------------------------------------------

std::optional<double> leading_number(std::string_view s);

inline SortKey make_sort_key(std::string text) {
    auto n = leading_number(text);
    return SortKey{n, std::move(text)};
}

// Numbers compare by value and come before text; ties and text compare bytewise.
inline int compare_keys(const SortKey& a, const SortKey& b) {
    if (a.number && b.number && *a.number != *b.number)
        return *a.number < *b.number ? -1 : 1;
    if (a.number.has_value() != b.number.has_value())
        return a.number ? -1 : 1;
    return a.text.compare(b.text) < 0 ? -1 : (a.text == b.text ? 0 : 1);
}

inline int compare_cells(std::string_view a, std::string_view b) {
    return compare_keys(make_sort_key(std::string(a)), make_sort_key(std::string(b)));
}

// Stable, so equal cells keep data order in both directions.
namespace table_detail {
std::vector<SortKey> sort_keys(const TableSource& src, size_t column);

// Rows by key, equal keys in row order: a total order, so a full sort and a merge of the
// changed rows give the same result.
inline auto row_less(const std::vector<SortKey>& keys, bool descending) {
    return [&keys, descending](size_t a, size_t b) {
        int c = compare_keys(keys[a], keys[b]);
        if (c != 0) return descending ? c > 0 : c < 0;
        return a < b;
    };
}

std::vector<size_t> sorted_rows(const std::vector<SortKey>& keys, bool descending);
} // namespace table_detail

inline std::vector<size_t> sort_order(const TableSource& src, SortSpec spec) {
    return table_detail::sorted_rows(table_detail::sort_keys(src, spec.column), spec.descending);
}

SortSpec next_sort(std::optional<SortSpec> current, size_t column);

// ---- Filtering ---------------------------------------------------------------

namespace table_detail {
using filter_match::filter_words;

// Whether `word` is a substring of the row's text in any of `columns`.
bool word_in_row(const TableSource& src, size_t row, std::span<const size_t> columns,
                 const std::string& word, bool fuzzy);

// Whether every word is a substring of the cell_text of at least one of `columns` in `row`.
bool row_matches(const TableSource& src, size_t row, std::span<const size_t> columns,
                 std::span<const std::string> words, bool fuzzy);
} // namespace table_detail

// The source rows matching `text`, ascending; every row when `text` has no words.
std::vector<size_t> matching_rows(const TableSource& src, std::span<const size_t> columns,
                                  std::string_view text, bool fuzzy = false);

// The selected rows: the app's field when it gave one (vb.table(...).selection), else the table's.
inline Field<std::vector<size_t>>& rows_field(TableState& ts) { return ts.app_selection ? *ts.app_selection : ts.selected_rows; }
inline const std::vector<size_t>& selected_rows(const TableState& ts) {
    return ts.app_selection ? ts.app_selection->get() : ts.selected_rows.get();
}

// Drops selected rows past the end of the data (rows were removed).
void prune_selection(TableState& ts);

namespace table_detail {
// The rows updated or appended since the last sort (rows past the old order are the appended
// ones), each once.
std::vector<size_t> rows_to_resort(TableState& ts, size_t n);

// The order kept, the changed rows taken out, re-keyed, sorted and merged back in:
// O(n + k log k) for k changed rows, against O(n log n) and n keys built for a full sort.
void resort_rows(TableState& ts, const std::vector<size_t>& rows, SortSpec spec, size_t n);

// Whether the kept order and keys can be patched: same sort, no change rows cannot tell
// (order_stale), no row removed, and few enough changed rows that merging beats sorting.
// simplify: a removal, an insert before the end, and any change to a column-storage table
// still re-sort everything (100k rows: ~20 ms). Patching those needs the source to say which
// rows moved where, as List does for updates and appends.
bool can_patch(const TableState& ts, SortSpec spec, size_t changed, size_t n);
} // namespace table_detail

std::vector<size_t> shown_columns(const TableState& ts);

// The filter's text: the app's field when it gave one (vb.table(...).filter(text)).
inline Field<std::string>& filter_field(TableState& ts) { return ts.app_filter ? *ts.app_filter : ts.filter; }
inline const std::string& filter_text(const TableState& ts) {
    return ts.app_filter ? ts.app_filter->get() : ts.filter.get();
}
// The Fuzzy toggle's width: its label, measured, and padding; the clear button, one row wide, is right of it.
inline constexpr float filter_fuzzy_label_size = 12.f;
inline constexpr float table_font = 14.f;   // the cells' and the filter's text
inline float fuzzy_button_width(const TextMeasurer* measurer) {
    return text_width(measurer, "Fuzzy", filter_fuzzy_label_size) + 10.f;
}
// The box keeps at least this much room for typing; a table without it shows no Fuzzy button.
inline constexpr float filter_box_min_w = 40.f;
// The box the filter's text is typed in, left of its buttons.
std::optional<float> fuzzy_button_left(const TableState& ts);
Rect filter_text_box(const TableState& ts);
// Whether the filter matches letters in order: the app's field when it gave one.
inline Field<bool>& fuzzy_field(TableState& ts) { return ts.app_fuzzy ? *ts.app_fuzzy : ts.filter_fuzzy; }
inline bool filter_is_fuzzy(const TableState& ts) {
    return ts.app_fuzzy ? ts.app_fuzzy->get() : ts.filter_fuzzy.get();
}
// Where the Fuzzy button starts; nothing while there is no text for it to act on, or when the table
// is too narrow for it.
std::optional<float> fuzzy_button_left(const TableState& ts);

// The rank of a row the filter hides.
inline constexpr size_t hidden_row = static_cast<size_t>(-1);

namespace table_detail {
void rank_order(TableState& ts, size_t hidden, size_t rows);

inline constexpr size_t rows_a_slice = 512;

void read_texts_to(TableState& ts, size_t column, size_t last);

// Reads `columns` of a source whose calls are slow, slice after slice, for ts.read_time (to the end with `whole`):
// how many of its `rows` rows are read.
size_t read_texts(TableState& ts, const std::vector<size_t>& columns, size_t rows, bool whole);

// The source itself, or, when its calls are slow, the texts kept of it. Valid while `ts` is.
TableSource filter_source(const TableState& ts);

// The rows matching among the `last` first ones, in sort order when sorted: those not searched yet are searched,
// sorted and merged into ts.found.
void search_rows_to(TableState& ts, std::span<const size_t> shown, std::optional<SortSpec> spec, size_t last);

void search_again(TableState& ts);

// Whether the filter asks what ts.order was built for: only the data can have changed.
bool same_question(const TableState& ts, std::optional<SortSpec> spec);

// The matching rows, in sort order when sorted: the view of a filtered table. Of a slow source, those of the rows
// read so far. simplify: data that changes while it is read is read to its end at once, as nothing would ever show
// of a source that changes faster than it is read.
void filter_order(TableState& ts, std::optional<SortSpec> spec, size_t rows, bool whole);

// A current row the filter hides moves to the first row shown; the selection keeps it.
void keep_current_shown(TableState& ts);
} // namespace table_detail

namespace table_detail {
bool each_once(std::span<const size_t> rows, size_t count);

// In the source's own order when it has one; an answer that is not every row once is not taken.
void sort_all(TableState& ts, SortSpec spec, size_t count);
} // namespace table_detail

// An outline's rows (TableSource::row_depth): whether a row has children, and whether they show.
inline bool folds(const TableState& ts) { return static_cast<bool>(ts.source.row_depth); }
inline constexpr float fold_arrow_w = 16.f;   // the arrow's room at the left of an outline's first column
inline bool has_child_rows(const TableState& ts, size_t row) {
    return folds(ts) && row + 1 < ts.row_count() && ts.source.row_depth(row + 1) > ts.source.row_depth(row);
}
inline bool row_is_open(const TableState& ts, size_t row) { return !ts.source.row_open || ts.source.row_open(row); }

// Opens or closes a row with children, through the source; false when there is nothing to do.
bool set_row_open(TableState& ts, size_t row, bool open);

namespace table_detail {
// The rows an outline shows: every row but those under a closed one.
void fold_order(TableState& ts, size_t count);
} // namespace table_detail

// Of a slow source being filtered, some rows are read (ts.reading: the next call goes on); `whole` reads them all.
void refresh_order(TableState& ts, bool whole = false);

inline size_t source_row(const TableState& ts, size_t view_pos) {
    return view_pos < ts.order.size() ? ts.order[view_pos] : view_pos;
}

inline size_t view_position(const TableState& ts, size_t row) {
    return row < ts.rank.size() ? ts.rank[row] : row;
}

// ---- Columns ---------------------------------------------------------------

inline Field<std::vector<size_t>>& columns_field(TableState& ts) { return ts.app_columns ? *ts.app_columns : ts.own_columns; }
inline const Field<std::vector<size_t>>& columns_field(const TableState& ts) {
    return ts.app_columns ? *ts.app_columns : ts.own_columns;
}

// The source columns on screen, left to right.
std::vector<size_t> shown_columns(const TableState& ts);

// Where source column `c` is on screen; nullopt when hidden.
std::optional<size_t> screen_position(const TableState& ts, size_t c);

// Where the column at screen position `from` lands when dropped at content x `x`: before the
// first other column whose middle is right of x.
size_t drop_position(const std::vector<float>& edges, size_t from, float x);

// Moves the column at screen position `from` to `to` (in the order without it).
void move_column(TableState& ts, size_t from, size_t to);

// The width the table's source asks for; else the one every column gets.
float default_column_width(const TableState& ts, size_t c);

// What the other columns shown leave of the table's width, and no less than a column of its own.
float stretched_width(const TableState& ts, size_t c);

inline float column_width(const TableState& ts, size_t c) {
    if (c < ts.column_widths.size() && ts.column_widths[c] > 0) return ts.column_widths[c];
    return ts.stretch_column == c ? stretched_width(ts, c) : default_column_width(ts, c);
}

// Left edge of every column on screen plus the right edge of the last one (n + 1 entries).
std::vector<float> column_edges(const TableState& ts);

std::optional<size_t> column_at(const std::vector<float>& edges, float x);

// The column whose right edge is within the grip of x.
std::optional<size_t> resize_handle_at(const std::vector<float>& edges, float x);

void set_column_width(TableState& ts, size_t c, float w);

inline float max_scroll_x(const TableState& ts) {
    return std::max(0.f, column_edges(ts).back() - ts.viewport_w.raw());
}

// ---- Selection -------------------------------------------------------------

inline bool is_selected(const TableState& ts, size_t row) {
    return ts.selected_row.get() == row || std::ranges::binary_search(selected_rows(ts), row);
}

void clear_selection(TableState& ts);

void select_single(TableState& ts, size_t row);

// Every row between the anchor and view_pos, in view order -- the rows the user sees.
void select_range_to(TableState& ts, size_t view_pos);

void toggle_row(TableState& ts, size_t row);

bool only_selected(const TableState& ts, size_t row);

void select_all(TableState& ts);

// ---- Editing cells ----------------------------------------------------------

// Hands the source a cell's new text; false: it refuses it.
bool write_cell(TableState& ts, size_t row, size_t column, std::string_view text);
inline bool editable(const TableState& ts) { return static_cast<bool>(ts.source.set_cell); }

inline bool column_editable(const TableState& ts, size_t column) {
    return editable(ts) && column < ts.columns() && (!ts.source.column_editable || ts.source.column_editable(column));
}

inline bool is_check_cell(const TableState& ts, size_t row, size_t column) {
    return ts.source.cell_check && row < ts.row_count() && ts.source.cell_check(row, column).has_value();
}

// The values the cell may take, if it is an editable choice cell (TableSource::cell_choices);
// empty for free text, a checkbox, or a column that takes no edits.
std::vector<std::string> cell_choice_values(const TableState& ts, size_t row, size_t column);

// Whether an edit may start on a cell: an editable column, not a checkbox. It opens the text
// editor, or the list of values for a choice cell.
inline bool cell_editable(const TableState& ts, std::optional<size_t> row, size_t column) {
    return column_editable(ts, column) && !(row && is_check_cell(ts, *row, column));
}

// The column right (or, `step` -1, left) of `from` on screen whose cell in `row` takes text.
std::optional<size_t> next_editable_column(const TableState& ts, size_t from, int step,
                                           std::optional<size_t> row = std::nullopt);

std::optional<size_t> first_editable_column(const TableState& ts, std::optional<size_t> row = std::nullopt);

// Flips a checkbox cell through set_cell; false when the cell has no box, the column takes no
// edits, or the source refuses.
bool toggle_check(TableState& ts, size_t row, size_t column);

// Scrolls sideways just enough to show column `c` (its left edge, if it is wider than the view).
void reveal_column(TableState& ts, size_t column);

// Opens the list of values on a cell, the cell's current text highlighted (the first if none is).
void open_choices(TableState& ts, size_t row, size_t column, std::vector<std::string> options);

// Opens the editor on a cell (source row, column), its text all selected, scrolled into view;
// on a choice cell, the list of its values instead.
void begin_edit(TableState& ts, size_t row, size_t column);

inline void cancel_edit(TableState& ts) { ts.editing.reset(); }

inline void cancel_choice(TableState& ts) { ts.choosing.reset(); }

// Closes the list and hands the source the option `index`; false if it refuses or there is none.
bool pick_choice(TableState& ts, size_t index);

void move_choice(TableState& ts, int step);

// Highlights the next option (after the highlighted one, wrapping) that starts with `letter`.
void jump_choice(TableState& ts, char letter);

// The open list's rows are as tall as the Choice widget's (dropdown_detail::dd_option_h).
inline constexpr float choice_option_h = 28.f;

// The cell the open list hangs from, in the table's coordinates.
Rect cell_rect(const TableState& ts, size_t row, size_t column);
inline Rect choice_cell_rect(const TableState& ts) { return cell_rect(ts, ts.choosing->row, ts.choosing->column); }

// The open list where it starts, under its cell and as wide as the column (at least 80 px); the
// tree then moves it inside the window, above the cell if there is no room below.
Rect choice_list_below(const TableState& ts);

// Whether the cell is an editable choice cell: it shows the arrow. The source is asked once per
// cell until its data changes.
bool shows_choice_arrow(const TableState& ts, size_t row, size_t column);

// Hands the typed text to the source: true and closed if it took it, false and marked if not.
bool commit_edit(TableState& ts);

} // namespace prism::ui
