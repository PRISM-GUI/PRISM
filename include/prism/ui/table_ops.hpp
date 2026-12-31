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

inline std::optional<double> leading_number(std::string_view s) {
    auto first = s.find_first_not_of(" \t");
    if (first == std::string_view::npos) return std::nullopt;
    if (s[first] == '+') ++first;  // from_chars rejects it; "+5" and "-5" must group together
    double v = 0;
    auto [ptr, ec] = std::from_chars(s.data() + first, s.data() + s.size(), v);
    if (ec != std::errc{} || std::isnan(v)) return std::nullopt;
    return v;
}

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
inline std::vector<SortKey> sort_keys(const TableSource& src, size_t column) {
    size_t n = src.row_count();
    std::vector<SortKey> keys;
    keys.reserve(n);
    if (src.column_texts) {
        for (std::string& text : src.column_texts(column, 0, n)) keys.push_back(make_sort_key(std::move(text)));
        keys.resize(n);
        return keys;
    }
    for (size_t r = 0; r < n; ++r) keys.push_back(make_sort_key(src.cell_text(r, column)));
    return keys;
}

// Rows by key, equal keys in row order: a total order, so a full sort and a merge of the
// changed rows give the same result.
inline auto row_less(const std::vector<SortKey>& keys, bool descending) {
    return [&keys, descending](size_t a, size_t b) {
        int c = compare_keys(keys[a], keys[b]);
        if (c != 0) return descending ? c > 0 : c < 0;
        return a < b;
    };
}

inline std::vector<size_t> sorted_rows(const std::vector<SortKey>& keys, bool descending) {
    std::vector<size_t> order(keys.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::ranges::sort(order, row_less(keys, descending));
    return order;
}
} // namespace table_detail

inline std::vector<size_t> sort_order(const TableSource& src, SortSpec spec) {
    return table_detail::sorted_rows(table_detail::sort_keys(src, spec.column), spec.descending);
}

inline SortSpec next_sort(std::optional<SortSpec> current, size_t column) {
    if (current && current->column == column) return {column, !current->descending};
    return {column, false};
}

// ---- Filtering ---------------------------------------------------------------

namespace table_detail {
using filter_match::filter_words;

// Whether `word` is a substring of the row's text in any of `columns`.
inline bool word_in_row(const TableSource& src, size_t row, std::span<const size_t> columns,
                        const std::string& word, bool fuzzy) {
    return std::ranges::any_of(columns, [&](size_t c) {
        return filter_match::holds_word(src.cell_text(row, c), word, fuzzy);
    });
}

// Whether every word is a substring of the cell_text of at least one of `columns` in `row`.
inline bool row_matches(const TableSource& src, size_t row, std::span<const size_t> columns,
                        std::span<const std::string> words, bool fuzzy) {
    return std::ranges::all_of(words, [&](const std::string& w) { return word_in_row(src, row, columns, w, fuzzy); });
}
} // namespace table_detail

// The source rows matching `text`, ascending; every row when `text` has no words.
inline std::vector<size_t> matching_rows(const TableSource& src, std::span<const size_t> columns,
                                         std::string_view text, bool fuzzy = false) {
    auto words = table_detail::filter_words(text);
    std::vector<size_t> rows;
    if (words.empty()) {
        rows.resize(src.row_count());
        std::iota(rows.begin(), rows.end(), size_t{0});
        return rows;
    }
    for (size_t r = 0, n = src.row_count(); r < n; ++r)
        if (table_detail::row_matches(src, r, columns, words, fuzzy)) rows.push_back(r);
    return rows;
}

// The selected rows: the app's field when it gave one (vb.table(...).selection), else the table's.
inline Field<std::vector<size_t>>& rows_field(TableState& ts) { return ts.app_selection ? *ts.app_selection : ts.selected_rows; }
inline const std::vector<size_t>& selected_rows(const TableState& ts) {
    return ts.app_selection ? ts.app_selection->get() : ts.selected_rows.get();
}

// Drops selected rows past the end of the data (rows were removed).
inline void prune_selection(TableState& ts) {
    size_t n = ts.row_count();
    auto& rows = selected_rows(ts);
    if (!rows.empty() && rows.back() >= n)
        rows_field(ts).set(std::vector<size_t>(rows.begin(), std::ranges::lower_bound(rows, n)));
    if (ts.selected_row.get() >= n) ts.selected_row.set(std::nullopt);  // nullopt compares less
    if (ts.anchor_row >= n) ts.anchor_row.reset();
}

namespace table_detail {
// The rows updated or appended since the last sort (rows past the old order are the appended
// ones), each once.
inline std::vector<size_t> rows_to_resort(TableState& ts, size_t n) {
    auto rows = std::move(ts.changed_rows);
    for (size_t r = ts.order.size(); r < n; ++r) rows.push_back(r);
    std::erase_if(rows, [n](size_t r) { return r >= n; });
    std::ranges::sort(rows);
    rows.erase(std::ranges::unique(rows).begin(), rows.end());
    return rows;
}

// The order kept, the changed rows taken out, re-keyed, sorted and merged back in:
// O(n + k log k) for k changed rows, against O(n log n) and n keys built for a full sort.
inline void resort_rows(TableState& ts, const std::vector<size_t>& rows, SortSpec spec, size_t n) {
    ts.keys.resize(n);
    std::vector<bool> moved(n);
    for (auto r : rows) {
        ts.keys[r] = make_sort_key(ts.source.cell_text(r, spec.column));
        moved[r] = true;
    }
    std::erase_if(ts.order, [&](size_t r) { return moved[r]; });
    auto sorted = rows;
    auto less = row_less(ts.keys, spec.descending);
    std::ranges::sort(sorted, less);
    std::vector<size_t> order;
    order.reserve(n);
    std::ranges::merge(ts.order, sorted, std::back_inserter(order), less);
    ts.order = std::move(order);
}

// Whether the kept order and keys can be patched: same sort, no change rows cannot tell
// (order_stale), no row removed, and few enough changed rows that merging beats sorting.
// simplify: a removal, an insert before the end, and any change to a column-storage table
// still re-sort everything (100k rows: ~20 ms). Patching those needs the source to say which
// rows moved where, as List does for updates and appends.
inline bool can_patch(const TableState& ts, SortSpec spec, size_t changed, size_t n) {
    return !ts.order_stale && ts.order_spec == spec && ts.keys.size() == ts.order.size()
        && ts.order.size() <= n && changed <= n / 4;
}
} // namespace table_detail

inline std::vector<size_t> shown_columns(const TableState& ts);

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
inline std::optional<float> fuzzy_button_left(const TableState& ts);
inline Rect filter_text_box(const TableState& ts) {
    const float h = ts.row_height.raw(), right = fuzzy_button_left(ts).value_or(ts.viewport_w.raw() - h);
    return Rect{Point{X{4.f}, Y{2.f}}, Size{Width{std::max(0.f, right - 4.f)}, Height{h - 4.f}}};
}
// Whether the filter matches letters in order: the app's field when it gave one.
inline Field<bool>& fuzzy_field(TableState& ts) { return ts.app_fuzzy ? *ts.app_fuzzy : ts.filter_fuzzy; }
inline bool filter_is_fuzzy(const TableState& ts) {
    return ts.app_fuzzy ? ts.app_fuzzy->get() : ts.filter_fuzzy.get();
}
// Where the Fuzzy button starts; nothing while there is no text for it to act on, or when the table
// is too narrow for it.
inline std::optional<float> fuzzy_button_left(const TableState& ts) {
    if (filter_text(ts).empty()) return std::nullopt;
    const float left = ts.viewport_w.raw() - ts.row_height.raw() - ts.fuzzy_button_w.raw();
    return left >= filter_box_min_w ? std::optional{left} : std::nullopt;
}

// The rank of a row the filter hides.
inline constexpr size_t hidden_row = static_cast<size_t>(-1);

namespace table_detail {
inline void rank_order(TableState& ts, size_t hidden, size_t rows) {
    ts.rank.assign(rows, hidden);
    for (size_t pos = 0; pos < ts.order.size(); ++pos) ts.rank[ts.order[pos]] = pos;
}

inline constexpr size_t rows_a_slice = 512;

inline void read_texts_to(TableState& ts, size_t column, size_t last) {
    auto& texts = ts.kept_texts[column];
    if (texts.size() >= last) return;
    auto more = ts.source.column_texts(column, texts.size(), last - texts.size());
    texts.insert(texts.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    texts.resize(last);
}

// Reads `columns` of a source whose calls are slow, slice after slice, for ts.read_time (to the end with `whole`):
// how many of its `rows` rows are read.
inline size_t read_texts(TableState& ts, const std::vector<size_t>& columns, size_t rows, bool whole) {
    const auto until = std::chrono::steady_clock::now() + ts.read_time;
    ts.kept_texts.resize(std::max(ts.kept_texts.size(), columns.empty() ? 0 : std::ranges::max(columns) + 1));
    size_t read = rows;
    for (const size_t c : columns) read = std::min(read, ts.kept_texts[c].size());
    while (read < rows) {
        read = std::min(rows, read + rows_a_slice);
        for (const size_t c : columns) read_texts_to(ts, c, read);
        if (!whole && std::chrono::steady_clock::now() >= until) break;
    }
    return read;
}

// The source itself, or, when its calls are slow, the texts kept of it. Valid while `ts` is.
inline TableSource filter_source(const TableState& ts) {
    TableSource read;
    if (ts.source.column_texts)
        read.cell_text = [&texts = ts.kept_texts](size_t r, size_t c) { return texts[c][r]; };
    else
        read.cell_text = ts.source.cell_text;
    return read;
}

// The rows matching among the `last` first ones, in sort order when sorted: those not searched yet are searched,
// sorted and merged into ts.found.
inline void search_rows_to(TableState& ts, std::span<const size_t> shown, std::optional<SortSpec> spec, size_t last) {
    const TableSource source = filter_source(ts);
    const auto words = filter_words(filter_text(ts));
    const bool fuzzy = filter_is_fuzzy(ts);
    const auto before = static_cast<std::ptrdiff_t>(ts.found.size());
    for (size_t r = ts.searched; r < last; ++r)
        if (row_matches(source, r, shown, words, fuzzy)) ts.found.push_back(r);
    ts.searched = last;
    if (!spec) return;
    for (size_t r = ts.keys.size(); r < last; ++r) ts.keys.push_back(make_sort_key(source.cell_text(r, spec->column)));
    const auto less = row_less(ts.keys, spec->descending);
    std::sort(ts.found.begin() + before, ts.found.end(), less);
    std::inplace_merge(ts.found.begin(), ts.found.begin() + before, ts.found.end(), less);
}

inline void search_again(TableState& ts) {
    ts.found.clear();
    ts.searched = 0;
    ts.keys.clear();
}

// Whether the filter asks what ts.order was built for: only the data can have changed.
inline bool same_question(const TableState& ts, std::optional<SortSpec> spec) {
    return ts.filtered && ts.order_spec == spec && ts.order_filter == filter_text(ts)
        && ts.order_fuzzy == filter_is_fuzzy(ts) && ts.order_columns == shown_columns(ts);
}

// The matching rows, in sort order when sorted: the view of a filtered table. Of a slow source, those of the rows
// read so far. simplify: data that changes while it is read is read to its end at once, as nothing would ever show
// of a source that changes faster than it is read.
inline void filter_order(TableState& ts, std::optional<SortSpec> spec, size_t rows, bool whole) {
    const bool changed = ts.order_stale || !ts.changed_rows.empty() || ts.kept_rows != rows;
    const bool same = same_question(ts, spec);
    if (changed) {
        ts.kept_texts.clear();
        ts.kept_rows = rows;
    }
    if (changed || !same || !ts.reading) search_again(ts);
    if (!same) ts.keeps_shown = false;
    else if (!ts.reading) ts.keeps_shown = true;
    const auto shown = shown_columns(ts);
    auto read = shown;
    if (spec) read.push_back(spec->column);
    const size_t last = ts.source.column_texts ? read_texts(ts, read, rows, whole || (changed && ts.reading)) : rows;
    search_rows_to(ts, shown, spec, last);
    ts.reading = last < rows;
    if (!ts.reading) ts.order = std::exchange(ts.found, {});
    else if (!ts.keeps_shown) ts.order = ts.found;
    else std::erase_if(ts.order, [rows](size_t r) { return r >= rows; });
    ts.changed_rows.clear();
    ts.filtered = true;
    rank_order(ts, hidden_row, rows);
}

// A current row the filter hides moves to the first row shown; the selection keeps it.
inline void keep_current_shown(TableState& ts) {
    auto current = ts.selected_row.get();
    if (!current || (*current < ts.rank.size() && ts.rank[*current] != hidden_row)) return;
    ts.selected_row.set(ts.order.empty() ? std::nullopt : std::optional{ts.order.front()});
    if (ts.anchor_row && (*ts.anchor_row >= ts.rank.size() || ts.rank[*ts.anchor_row] == hidden_row)) ts.anchor_row = ts.selected_row.get();
}
} // namespace table_detail

namespace table_detail {
inline bool each_once(std::span<const size_t> rows, size_t count) {
    if (rows.size() != count) return false;
    std::vector<bool> seen(count);
    for (const size_t r : rows) {
        if (r >= count || seen[r]) return false;
        seen[r] = true;
    }
    return true;
}

// In the source's own order when it has one; an answer that is not every row once is not taken.
inline void sort_all(TableState& ts, SortSpec spec, size_t count) {
    ts.keys.clear();
    if (ts.source.sorted_rows)
        if (auto rows = ts.source.sorted_rows(spec.column, spec.descending); rows && each_once(*rows, count)) {
            ts.order = std::move(*rows);
            return;
        }
    ts.keys = sort_keys(ts.source, spec.column);
    ts.order = sorted_rows(ts.keys, spec.descending);
}
} // namespace table_detail

// An outline's rows (TableSource::row_depth): whether a row has children, and whether they show.
inline bool folds(const TableState& ts) { return static_cast<bool>(ts.source.row_depth); }
inline constexpr float fold_arrow_w = 16.f;   // the arrow's room at the left of an outline's first column
inline bool has_child_rows(const TableState& ts, size_t row) {
    return folds(ts) && row + 1 < ts.row_count() && ts.source.row_depth(row + 1) > ts.source.row_depth(row);
}
inline bool row_is_open(const TableState& ts, size_t row) { return !ts.source.row_open || ts.source.row_open(row); }

// Opens or closes a row with children, through the source; false when there is nothing to do.
inline bool set_row_open(TableState& ts, size_t row, bool open) {
    if (!ts.source.set_row_open || !has_child_rows(ts, row) || row_is_open(ts, row) == open) return false;
    ts.source.set_row_open(row, open);
    ts.fold_stale = true;
    return true;
}

namespace table_detail {
// The rows an outline shows: every row but those under a closed one.
inline void fold_order(TableState& ts, size_t count) {
    ts.order.clear();
    int closed_at = std::numeric_limits<int>::max();   // the depth of the closed row whose children are skipped
    for (size_t r = 0; r < count; ++r) {
        const int depth = ts.source.row_depth(r);
        if (depth > closed_at) continue;
        closed_at = std::numeric_limits<int>::max();
        ts.order.push_back(r);
        if (!row_is_open(ts, r) && has_child_rows(ts, r)) closed_at = depth;
    }
    rank_order(ts, hidden_row, count);
    ts.folded = true;
    ts.fold_stale = ts.order_stale = false;
    ts.changed_rows.clear();
    keep_current_shown(ts);
}
} // namespace table_detail

// Of a slow source being filtered, some rows are read (ts.reading: the next call goes on); `whole` reads them all.
inline void refresh_order(TableState& ts, bool whole = false) {
    prune_selection(ts);
    // Counted once: a source another thread fills may say more a moment later, and what is built here must agree.
    const size_t count = ts.row_count();
    auto spec = ts.sort.get();
    if (spec && spec->column >= ts.columns()) spec.reset();
    if (!table_detail::filter_words(filter_text(ts)).empty()) {
        if (std::exchange(ts.folded, false)) ts.order_stale = true;
        if (table_detail::same_question(ts, spec) && !ts.order_stale && !ts.reading && ts.changed_rows.empty()
            && ts.rank.size() == count)
            return;
        table_detail::filter_order(ts, spec, count, whole);
        ts.order_spec = spec;
        ts.order_filter = filter_text(ts);
        ts.order_fuzzy = filter_is_fuzzy(ts);
        ts.order_columns = shown_columns(ts);
        ts.order_stale = false;
        if (!ts.reading) table_detail::keep_current_shown(ts);
        return;
    }
    if (ts.filtered) {   // the filter was cleared: everything below starts over
        ts.filtered = false;
        ts.reading = false;
        ts.order_filter.clear();
        ts.order.clear();
        table_detail::search_again(ts);
        ts.kept_texts.clear();
        ts.order_stale = true;
    }
    if (!spec && folds(ts)) {
        const bool kept = ts.folded && !ts.fold_stale && !ts.order_stale && ts.changed_rows.empty() && ts.rank.size() == count;
        if (!kept) table_detail::fold_order(ts, count);
        ts.order_spec.reset();
        ts.keys.clear();
        return;
    }
    if (std::exchange(ts.folded, false)) {   // sorted now: every row
        ts.order.clear();
        ts.rank.clear();
        ts.order_stale = true;
    }
    if (!spec) {
        ts.order.clear();
        ts.rank.clear();
        ts.keys.clear();
        ts.changed_rows.clear();
        ts.order_spec.reset();
        return;
    }
    auto rows = table_detail::rows_to_resort(ts, count);
    if (!ts.order_stale && ts.order_spec == spec && rows.empty() && ts.order.size() == count) return;
    if (table_detail::can_patch(ts, *spec, rows.size(), count)) {
        table_detail::resort_rows(ts, rows, *spec, count);
    } else {
        table_detail::sort_all(ts, *spec, count);
    }
    table_detail::rank_order(ts, 0, ts.order.size());
    ts.order_spec = spec;
    ts.order_stale = false;
}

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
inline std::vector<size_t> shown_columns(const TableState& ts) {
    const auto& chosen = columns_field(ts).get();
    std::vector<size_t> out;
    if (chosen.empty()) {
        out.resize(ts.columns());
        std::iota(out.begin(), out.end(), size_t{0});
    } else {
        for (size_t c : chosen)
            if (c < ts.columns()) out.push_back(c);
    }
    return out;
}

// Where source column `c` is on screen; nullopt when hidden.
inline std::optional<size_t> screen_position(const TableState& ts, size_t c) {
    auto shown = shown_columns(ts);
    auto it = std::ranges::find(shown, c);
    return it == shown.end() ? std::nullopt : std::optional<size_t>(static_cast<size_t>(it - shown.begin()));
}

// Where the column at screen position `from` lands when dropped at content x `x`: before the
// first other column whose middle is right of x.
inline size_t drop_position(const std::vector<float>& edges, size_t from, float x) {
    size_t to = 0;
    for (size_t p = 0; p + 1 < edges.size(); ++p)
        if (p != from && (edges[p] + edges[p + 1]) / 2 < x) ++to;
    return to;
}

// Moves the column at screen position `from` to `to` (in the order without it).
inline void move_column(TableState& ts, size_t from, size_t to) {
    auto shown = shown_columns(ts);
    if (from >= shown.size()) return;
    size_t c = shown[from];
    shown.erase(shown.begin() + static_cast<std::ptrdiff_t>(from));
    shown.insert(shown.begin() + static_cast<std::ptrdiff_t>(std::min(to, shown.size())), c);
    columns_field(ts).set(std::move(shown));
}

inline float column_width(const TableState& ts, size_t c);

// The width the table's source asks for; else the one every column gets.
inline float default_column_width(const TableState& ts, size_t c) {
    const float asked = ts.source.column_width ? ts.source.column_width(c) : 0.f;
    return asked > 0.f ? std::max(min_column_w, asked) : ts.auto_column_w;
}

// What the other columns shown leave of the table's width, and no less than a column of its own.
inline float stretched_width(const TableState& ts, size_t c) {
    float others = 0.f;
    for (size_t other : shown_columns(ts))
        if (other != c) others += column_width(ts, other);
    return std::max(default_column_width(ts, c), ts.viewport_w.raw() - others);
}

inline float column_width(const TableState& ts, size_t c) {
    if (c < ts.column_widths.size() && ts.column_widths[c] > 0) return ts.column_widths[c];
    return ts.stretch_column == c ? stretched_width(ts, c) : default_column_width(ts, c);
}

// Left edge of every column on screen plus the right edge of the last one (n + 1 entries).
inline std::vector<float> column_edges(const TableState& ts) {
    std::vector<float> edges{0.f};
    for (size_t c : shown_columns(ts)) edges.push_back(edges.back() + column_width(ts, c));
    return edges;
}

inline std::optional<size_t> column_at(const std::vector<float>& edges, float x) {
    auto it = std::ranges::upper_bound(edges, x);
    if (it == edges.begin() || it == edges.end()) return std::nullopt;
    return static_cast<size_t>(it - edges.begin() - 1);
}

// The column whose right edge is within the grip of x.
inline std::optional<size_t> resize_handle_at(const std::vector<float>& edges, float x) {
    for (size_t c = 1; c < edges.size(); ++c)
        if (std::abs(x - edges[c]) <= resize_grip) return c - 1;
    return std::nullopt;
}

inline void set_column_width(TableState& ts, size_t c, float w) {
    if (ts.column_widths.size() <= c) ts.column_widths.resize(c + 1, 0.f);
    ts.column_widths[c] = std::max(min_column_w, w);
}

inline float max_scroll_x(const TableState& ts) {
    return std::max(0.f, column_edges(ts).back() - ts.viewport_w.raw());
}

// ---- Selection -------------------------------------------------------------

inline bool is_selected(const TableState& ts, size_t row) {
    return ts.selected_row.get() == row || std::ranges::binary_search(selected_rows(ts), row);
}

inline void clear_selection(TableState& ts) {
    ts.selected_row.set(std::nullopt);
    rows_field(ts).set({});
    ts.anchor_row.reset();
}

inline void select_single(TableState& ts, size_t row) {
    rows_field(ts).set({row});
    ts.selected_row.set(row);
    ts.anchor_row = row;
}

// Every row between the anchor and view_pos, in view order -- the rows the user sees.
inline void select_range_to(TableState& ts, size_t view_pos) {
    size_t from = view_position(ts, ts.anchor_row.value_or(source_row(ts, view_pos)));
    if (from == hidden_row) from = view_pos;   // the anchor is filtered out
    std::vector<size_t> rows;
    for (size_t p = std::min(from, view_pos); p <= std::max(from, view_pos); ++p)
        rows.push_back(source_row(ts, p));
    std::ranges::sort(rows);
    rows_field(ts).set(std::move(rows));
    ts.selected_row.set(source_row(ts, view_pos));
}

inline void toggle_row(TableState& ts, size_t row) {
    auto rows = selected_rows(ts);
    bool removing = std::ranges::binary_search(rows, row);
    if (removing)
        rows.erase(std::ranges::lower_bound(rows, row));
    else
        rows.insert(std::ranges::lower_bound(rows, row), row);
    rows_field(ts).set(std::move(rows));
    ts.selected_row.set(removing ? std::nullopt : std::optional{row});
    ts.anchor_row = row;
}

inline bool only_selected(const TableState& ts, size_t row) {
    auto& rows = selected_rows(ts);
    return ts.selected_row.get() == row && (rows.empty() || rows == std::vector<size_t>{row});
}

inline void select_all(TableState& ts) {
    std::vector<size_t> rows(view_count(ts));
    for (size_t pos = 0; pos < rows.size(); ++pos) rows[pos] = source_row(ts, pos);
    std::ranges::sort(rows);
    rows_field(ts).set(std::move(rows));
    if (!ts.selected_row.get() && view_count(ts) > 0) {
        ts.selected_row.set(source_row(ts, 0));
        ts.anchor_row = source_row(ts, 0);
    }
}

// ---- Editing cells ----------------------------------------------------------

// Hands the source a cell's new text; false: it refuses it.
inline bool write_cell(TableState& ts, size_t row, size_t column, std::string_view text) {
    ts.kept_texts.clear();
    if (ts.reading) ts.order_stale = true;
    return ts.source.set_cell(row, column, text);
}
inline bool editable(const TableState& ts) { return static_cast<bool>(ts.source.set_cell); }

inline bool column_editable(const TableState& ts, size_t column) {
    return editable(ts) && column < ts.columns() && (!ts.source.column_editable || ts.source.column_editable(column));
}

inline bool is_check_cell(const TableState& ts, size_t row, size_t column) {
    return ts.source.cell_check && row < ts.row_count() && ts.source.cell_check(row, column).has_value();
}

// The values the cell may take, if it is an editable choice cell (TableSource::cell_choices);
// empty for free text, a checkbox, or a column that takes no edits.
inline std::vector<std::string> cell_choice_values(const TableState& ts, size_t row, size_t column) {
    if (!ts.source.cell_choices || row >= ts.row_count() || !column_editable(ts, column) || is_check_cell(ts, row, column))
        return {};
    return ts.source.cell_choices(row, column);
}

// Whether an edit may start on a cell: an editable column, not a checkbox. It opens the text
// editor, or the list of values for a choice cell.
inline bool cell_editable(const TableState& ts, std::optional<size_t> row, size_t column) {
    return column_editable(ts, column) && !(row && is_check_cell(ts, *row, column));
}

// The column right (or, `step` -1, left) of `from` on screen whose cell in `row` takes text.
inline std::optional<size_t> next_editable_column(const TableState& ts, size_t from, int step,
                                                  std::optional<size_t> row = std::nullopt) {
    auto shown = shown_columns(ts);
    auto at = screen_position(ts, from);
    auto n = static_cast<std::ptrdiff_t>(shown.size());
    auto p = at ? static_cast<std::ptrdiff_t>(*at) + step : (step > 0 ? 0 : n - 1);
    for (; p >= 0 && p < n; p += step)
        if (cell_editable(ts, row, shown[static_cast<size_t>(p)])) return shown[static_cast<size_t>(p)];
    return std::nullopt;
}

inline std::optional<size_t> first_editable_column(const TableState& ts, std::optional<size_t> row = std::nullopt) {
    for (size_t c : shown_columns(ts))
        if (cell_editable(ts, row, c)) return c;
    return std::nullopt;
}

// Flips a checkbox cell through set_cell; false when the cell has no box, the column takes no
// edits, or the source refuses.
inline bool toggle_check(TableState& ts, size_t row, size_t column) {
    if (!column_editable(ts, column) || !is_check_cell(ts, row, column)) return false;
    return write_cell(ts, row, column, *ts.source.cell_check(row, column) ? "false" : "true");
}

// Scrolls sideways just enough to show column `c` (its left edge, if it is wider than the view).
inline void reveal_column(TableState& ts, size_t column) {
    auto pos = screen_position(ts, column);
    if (!pos) return;
    size_t c = *pos;
    auto edges = column_edges(ts);
    float view = ts.viewport_w.raw(), x = ts.scroll_x.raw();
    if (edges[c + 1] > x + view) x = edges[c + 1] - view;
    if (edges[c] < x) x = edges[c];
    ts.scroll_x = DX{std::max(0.f, x)};
}

// Opens the list of values on a cell, the cell's current text highlighted (the first if none is).
inline void open_choices(TableState& ts, size_t row, size_t column, std::vector<std::string> options) {
    auto current = std::ranges::find(options, ts.source.cell_text(row, column));
    size_t at = current == options.end() ? 0 : static_cast<size_t>(current - options.begin());
    ts.choosing = CellChoice{row, column, std::move(options), at};
}

// Opens the editor on a cell (source row, column), its text all selected, scrolled into view;
// on a choice cell, the list of its values instead.
inline void begin_edit(TableState& ts, size_t row, size_t column) {
    if (!cell_editable(ts, row, column) || row >= ts.row_count()) return;
    reveal_column(ts, column);
    if (auto options = cell_choice_values(ts, row, column); !options.empty())
        return open_choices(ts, row, column, std::move(options));
    ts.text_view = {};
    ts.editing = CellEdit{row, column, text_edit::select_all(TextEdit{ts.source.cell_text(row, column)})};
}

inline void cancel_edit(TableState& ts) { ts.editing.reset(); }

inline void cancel_choice(TableState& ts) { ts.choosing.reset(); }

// Closes the list and hands the source the option `index`; false if it refuses or there is none.
inline bool pick_choice(TableState& ts, size_t index) {
    if (!ts.choosing) return false;
    auto c = std::move(*ts.choosing);
    ts.choosing.reset();
    return index < c.options.size() && write_cell(ts, c.row, c.column, c.options[index]);
}

inline void move_choice(TableState& ts, int step) {
    auto& c = *ts.choosing;
    auto last = static_cast<int>(c.options.size()) - 1;
    c.highlighted = static_cast<size_t>(std::clamp(static_cast<int>(c.highlighted) + step, 0, last));
}

// Highlights the next option (after the highlighted one, wrapping) that starts with `letter`.
inline void jump_choice(TableState& ts, char letter) {
    auto& c = *ts.choosing;
    auto starts = [&](const std::string& o) {
        return !o.empty() && std::tolower(static_cast<unsigned char>(o[0])) == std::tolower(static_cast<unsigned char>(letter));
    };
    for (size_t step = 1; step <= c.options.size(); ++step) {
        size_t i = (c.highlighted + step) % c.options.size();
        if (starts(c.options[i])) return void(c.highlighted = i);
    }
}

// The open list's rows are as tall as the Choice widget's (dropdown_detail::dd_option_h).
inline constexpr float choice_option_h = 28.f;

// The cell the open list hangs from, in the table's coordinates.
inline Rect cell_rect(const TableState& ts, size_t row, size_t column) {
    auto edges = column_edges(ts);
    auto pos = screen_position(ts, column);
    float left = pos ? edges[*pos] - ts.scroll_x.raw() : 0.f;
    float width = pos ? edges[*pos + 1] - edges[*pos] : 80.f;
    float top = header_height(ts).raw() + static_cast<float>(view_position(ts, row)) * ts.row_height.raw() - ts.scroll_y.raw();
    return Rect{Point{X{left}, Y{top}}, Size{Width{width}, ts.row_height}};
}
inline Rect choice_cell_rect(const TableState& ts) { return cell_rect(ts, ts.choosing->row, ts.choosing->column); }

// The open list where it starts, under its cell and as wide as the column (at least 80 px); the
// tree then moves it inside the window, above the cell if there is no room below.
inline Rect choice_list_below(const TableState& ts) {
    Rect cell = choice_cell_rect(ts);
    float height = static_cast<float>(ts.choosing->options.size()) * choice_option_h;
    return Rect{Point{cell.origin.x, cell.origin.y + DY{cell.extent.h.raw()}}, Size{Width{std::max(cell.extent.w.raw(), 80.f)}, Height{height}}};
}

// Whether the cell is an editable choice cell: it shows the arrow. The source is asked once per
// cell until its data changes.
inline bool shows_choice_arrow(const TableState& ts, size_t row, size_t column) {
    if (!ts.source.cell_choices || !column_editable(ts, column) || is_check_cell(ts, row, column)) return false;
    auto [it, fresh] = ts.choice_cells.try_emplace((static_cast<std::uint64_t>(row) << 32) | column, false);
    if (fresh) it->second = !cell_choice_values(ts, row, column).empty();
    return it->second;
}

// Hands the typed text to the source: true and closed if it took it, false and marked if not.
inline bool commit_edit(TableState& ts) {
    if (!ts.editing) return true;
    auto& e = *ts.editing;
    if (!write_cell(ts, e.row, e.column, e.text.text)) {
        e.rejected = true;
        return false;
    }
    ts.editing.reset();
    return true;
}

} // namespace prism::ui
