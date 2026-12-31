#pragma once

#include <prism/core/field.hpp>
#include <prism/core/list.hpp>
#include <prism/core/traits.hpp>
#include <prism/core/types.hpp>
#include <prism/core/reflect_annotations.hpp>
#include <prism/core/reflect_leaf.hpp>
#include <prism/core/visibility.hpp>
#include <prism/ui/cell_graph.hpp>
#include <prism/ui/text_edit.hpp>
#include <prism/ui/widget_node.hpp>

#include <fmt/format.h>
#include <cassert>
#include <charconv>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if __cpp_impl_reflection
#include <meta>
#endif

namespace prism::ui {
using namespace prism::core;


struct TableSource {
    std::function<size_t()> column_count;
    std::function<size_t()> row_count;
    std::function<std::string(size_t row, size_t col)> cell_text;
    std::function<std::string_view(size_t col)> header;
    // Takes the text the user typed into a cell; false refuses it (not a number, say), and the
    // editor stays open. Unset: the table is read-only.
    std::function<bool(size_t row, size_t col, std::string_view text)> set_cell{};
    // Which columns take edits; unset: all of them (when set_cell is set).
    std::function<bool(size_t col)> column_editable{};
    // A cell holding a checkbox (nullopt: a plain cell): it draws the box instead of its text,
    // and a click toggles it through set_cell, with "true" or "false".
    std::function<std::optional<bool>(size_t row, size_t col)> cell_check{};
    // An icon drawn before the cell's text (nullptr: none).
    std::function<std::shared_ptr<const Image>(size_t row, size_t col)> cell_image{};
    // A history drawn before the cell's text: lanes, a dot, labels (an empty one: nothing).
    std::function<CellGraph(size_t row, size_t col)> cell_graph{};
    // What is painted behind a cell's text, over the row's own colour: one that lets it show (a low alpha) reads
    // on a light and on a dark look.
    std::function<std::optional<Color>(size_t row, size_t col)> cell_fill{};
    // What the pointer resting on the cell says; empty: its text when it is cut.
    std::function<std::string(size_t row, size_t col)> cell_tooltip{};
    // The values an editable cell takes (empty: free text). Editing such a cell opens a drop-down
    // list of them, the current text highlighted; picking one goes through set_cell.
    std::function<std::vector<std::string>(size_t row, size_t col)> cell_choices{};
    // The columns whose text ends at their right edge (numbers, so their digits line up); unset: none.
    std::function<bool(size_t col)> align_right{};
    // A column's width until the user drags its edge (the least one of the stretched column); 0, or unset: the
    // table's own choice.
    std::function<float(size_t col)> column_width{};
    // The texts of `count` cells of a column, from row `first`, in one go: for a source where a call costs more
    // than the text (Python's). What the filter reads through it is kept until the source says it changed, and is
    // read a slice a frame: typing a word reads the cells once, and never holds the window.
    std::function<std::vector<std::string>(size_t col, size_t first, size_t count)> column_texts{};
    // Every row in the order of a column's values, for a source that sorts faster than the table can read its texts,
    // or by something else than them (dates, sizes); nullopt: the table sorts by the texts. A filtered table does too.
    std::function<std::optional<std::vector<size_t>>(size_t col, bool descending)> sorted_rows{};
    // Rows that fold, an outline: a row's depth (0: the top), the deeper rows right after it are its children,
    // shown while it is open. An arrow in the first column opens and closes it, Right and Left too, through
    // set_row_open: the source keeps what is open (unset row_open: everything). Unset row_depth: a flat table.
    // simplify: a filtered or sorted table shows its rows flat; fold them in a filter's matches if it is asked.
    std::function<int(size_t row)> row_depth{};
    std::function<bool(size_t row)> row_open{};
    std::function<void(size_t row, bool open)> set_row_open{};
};

template <typename T>
concept ColumnStorage = requires(const T& t, size_t r, size_t c) {
    { t.column_count() } -> std::convertible_to<size_t>;
    { t.row_count() } -> std::convertible_to<size_t>;
    { t.cell_text(r, c) } -> std::convertible_to<std::string>;
    { t.header(c) } -> std::convertible_to<std::string_view>;
};

// The source's set_cell, if it has one (bool set_cell(row, col, text)): its tables are editable.
template <ColumnStorage T>
std::function<bool(size_t, size_t, std::string_view)> column_set_cell(T& data) {
    if constexpr (requires(size_t r, std::string_view t) { { data.set_cell(r, r, t) } -> std::convertible_to<bool>; })
        return [d = &data](size_t r, size_t c, std::string_view t) { return static_cast<bool>(d->set_cell(r, c, t)); };
    else
        return {};
}

// The source's column_texts(col, first, count), if it has one.
template <ColumnStorage T>
std::function<std::vector<std::string>(size_t, size_t, size_t)> column_slice_texts(T& data) {
    if constexpr (requires(size_t n) { { data.column_texts(n, n, n) } -> std::convertible_to<std::vector<std::string>>; })
        return [d = &data](size_t c, size_t first, size_t count) -> std::vector<std::string> { return d->column_texts(c, first, count); };
    else
        return {};
}

// The source's sorted_rows(col, descending), if it has one.
template <ColumnStorage T>
std::function<std::optional<std::vector<size_t>>(size_t, bool)> column_sorted_rows(T& data) {
    if constexpr (requires(size_t c) { { data.sorted_rows(c, true) } -> std::convertible_to<std::optional<std::vector<size_t>>>; })
        return [d = &data](size_t c, bool descending) -> std::optional<std::vector<size_t>> { return d->sorted_rows(c, descending); };
    else
        return {};
}

// The source's editable(col), if it has one: which columns take edits.
template <ColumnStorage T>
std::function<bool(size_t)> column_editable_of(T& data) {
    if constexpr (requires(size_t c) { { data.editable(c) } -> std::convertible_to<bool>; })
        return [d = &data](size_t c) { return static_cast<bool>(d->editable(c)); };
    else
        return {};
}

// The source's align_right(col), if it has one.
template <ColumnStorage T>
std::function<bool(size_t)> column_align_right_of(T& data) {
    if constexpr (requires(size_t c) { { data.align_right(c) } -> std::convertible_to<bool>; })
        return [d = &data](size_t c) { return static_cast<bool>(d->align_right(c)); };
    else
        return {};
}

// The source's column_width(col), if it has one.
template <ColumnStorage T>
std::function<float(size_t)> column_width_of(T& data) {
    if constexpr (requires(size_t c) { { data.column_width(c) } -> std::convertible_to<float>; })
        return [d = &data](size_t c) { return static_cast<float>(d->column_width(c)); };
    else
        return {};
}

// The source's cell_check(row, col) and cell_image(row, col), if it has them.
template <ColumnStorage T>
std::function<std::optional<bool>(size_t, size_t)> column_cell_check(T& data) {
    if constexpr (requires(size_t r) { { data.cell_check(r, r) } -> std::convertible_to<std::optional<bool>>; })
        return [d = &data](size_t r, size_t c) -> std::optional<bool> { return d->cell_check(r, c); };
    else
        return {};
}

template <ColumnStorage T>
std::function<std::shared_ptr<const Image>(size_t, size_t)> column_cell_image(T& data) {
    if constexpr (requires(size_t r) { { data.cell_image(r, r) } -> std::convertible_to<std::shared_ptr<const Image>>; })
        return [d = &data](size_t r, size_t c) -> std::shared_ptr<const Image> { return d->cell_image(r, c); };
    else
        return {};
}

template <ColumnStorage T>
std::function<CellGraph(size_t, size_t)> column_cell_graph(T& data) {
    if constexpr (requires(size_t r) { { data.cell_graph(r, r) } -> std::convertible_to<CellGraph>; })
        return [d = &data](size_t r, size_t c) -> CellGraph { return d->cell_graph(r, c); };
    else
        return {};
}

// The source's outline (TableSource::row_depth): row_depth(row), and row_open(row) and set_row_open(row, open) if it
// has them. A source that says folds() false, though it has the methods (a binding's), is flat.
template <ColumnStorage T>
std::function<int(size_t)> column_row_depth(T& data) {
    if constexpr (requires(size_t r) { { data.row_depth(r) } -> std::convertible_to<int>; }) {
        if constexpr (requires { { data.folds() } -> std::convertible_to<bool>; })
            if (!data.folds()) return {};
        return [d = &data](size_t r) -> int { return d->row_depth(r); };
    } else {
        return {};
    }
}

template <ColumnStorage T>
std::function<bool(size_t)> column_row_open(T& data) {
    if constexpr (requires(size_t r) { { data.row_open(r) } -> std::convertible_to<bool>; })
        return [d = &data](size_t r) -> bool { return d->row_open(r); };
    else
        return {};
}

template <ColumnStorage T>
std::function<void(size_t, bool)> column_set_row_open(T& data) {
    if constexpr (requires(size_t r) { data.set_row_open(r, true); })
        return [d = &data](size_t r, bool open) { d->set_row_open(r, open); };
    else
        return {};
}

template <ColumnStorage T>
std::function<std::optional<Color>(size_t, size_t)> column_cell_fill(T& data) {
    if constexpr (requires(size_t r) { { data.cell_fill(r, r) } -> std::convertible_to<std::optional<Color>>; })
        return [d = &data](size_t r, size_t c) -> std::optional<Color> { return d->cell_fill(r, c); };
    else
        return {};
}

template <ColumnStorage T>
std::function<std::string(size_t, size_t)> column_cell_tooltip(T& data) {
    if constexpr (requires(size_t r) { { data.cell_tooltip(r, r) } -> std::convertible_to<std::string>; })
        return [d = &data](size_t r, size_t c) -> std::string { return d->cell_tooltip(r, c); };
    else
        return {};
}

template <ColumnStorage T>
std::function<std::vector<std::string>(size_t, size_t)> column_cell_choices(T& data) {
    if constexpr (requires(size_t r) { { data.cell_choices(r, r) } -> std::convertible_to<std::vector<std::string>>; })
        return [d = &data](size_t r, size_t c) -> std::vector<std::string> { return d->cell_choices(r, c); };
    else
        return {};
}

template <ColumnStorage T>
TableSource wrap_column_storage(T& data) {
    return TableSource{
        .column_count = [&data] { return data.column_count(); },
        .row_count = [&data] { return data.row_count(); },
        .cell_text = [&data](size_t r, size_t c) -> std::string {
            return std::string(data.cell_text(r, c));
        },
        .header = [&data](size_t c) -> std::string_view {
            return data.header(c);
        },
        .set_cell = column_set_cell(data),
        .column_editable = column_editable_of(data),
        .cell_check = column_cell_check(data),
        .cell_image = column_cell_image(data),
        .cell_graph = column_cell_graph(data),
        .cell_fill = column_cell_fill(data),
        .cell_tooltip = column_cell_tooltip(data),
        .cell_choices = column_cell_choices(data),
        .align_right = column_align_right_of(data),
        .column_width = column_width_of(data),
        .column_texts = column_slice_texts(data),
        .sorted_rows = column_sorted_rows(data),
        .row_depth = column_row_depth(data),
        .row_open = column_row_open(data),
        .set_row_open = column_set_row_open(data),
    };
}

// Intentionally minimal: only gates overload selection. The actual row-element
// constraints are enforced by wrap_row_storage (Task 3) via reflection.
template <typename T>
concept RowStorage = requires {
    requires is_list_v<std::remove_cvref_t<T>>;
};

#if __cpp_impl_reflection

namespace table_detail {
template <typename T>
std::string field_to_string(const Field<T>& f) {
    if constexpr (LeafType<T>)
        return format_leaf_value(f.get());
    else
        return "?";
}

// Reads a cell's text into a column's value: a string as is, a number or a bool parsed whole
// (surrounding spaces allowed). False, and `out` untouched, for text that is not one.
template <typename T>
bool parse_cell(std::string_view text, T& out) {
    auto first = text.find_first_not_of(' '), last = text.find_last_not_of(' ');
    std::string_view t = first == std::string_view::npos ? std::string_view{} : text.substr(first, last - first + 1);
    if constexpr (std::is_same_v<T, std::string>) {
        out = std::string(text);
        return true;
    } else if constexpr (std::is_same_v<T, bool>) {
        if (t == "true" || t == "1" || t == "yes") { out = true; return true; }
        if (t == "false" || t == "0" || t == "no") { out = false; return true; }
        return false;
    } else if constexpr (std::is_arithmetic_v<T>) {
        T v{};
        auto [p, ec] = std::from_chars(t.data(), t.data() + t.size(), v);
        if (t.empty() || ec != std::errc{} || p != t.data() + t.size()) return false;
        out = v;
        return true;
    } else {
        if constexpr (ScopedEnum<T>)
            for (size_t i = 0; i < enum_count<T>(); ++i)
                if (t == enum_label<T>(i)) { out = enum_from_index<T>(i); return true; }
        return false;
    }
}

template <typename T>
std::vector<std::string> enum_names() {
    std::vector<std::string> names;
    if constexpr (ScopedEnum<T>)
        for (size_t i = 0; i < enum_count<T>(); ++i) names.push_back(enum_label<T>(i));
    return names;
}

template <typename Row>
consteval bool has_any_field_member() {
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^Row, std::meta::access_context::unchecked()));
    bool found = false;
    template for (constexpr auto m : members) {
        using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
        if constexpr (is_field_v<M>) found = true;
    }
    return found;
}
} // namespace table_detail

template <RowStorage L>
TableSource wrap_row_storage(L& list) {
    using Row = typename std::remove_cvref_t<L>::value_type;
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^Row, std::meta::access_context::unchecked()));
    static constexpr bool any_field_member = table_detail::has_any_field_member<Row>();

    // Build header names at static-init time
    static const auto headers = [] {
        std::vector<std::string> h;
        template for (constexpr auto m : members) {
            using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
            if constexpr (any_field_member) {
                if constexpr (is_field_v<M>) {
                    h.emplace_back(std::meta::identifier_of(m));
                }
            } else if constexpr (!has_annotation<m, decltype(skip)>() && LeafType<M>) {
                constexpr auto override_label = extract_string_annotation<m, label_t>();
                if constexpr (!override_label.empty())
                    h.emplace_back(override_label);
                else
                    h.emplace_back(std::meta::identifier_of(m));
            }
        }
        return h;
    }();

    return TableSource{
        .column_count = [&list] { return headers.size(); },
        .row_count = [&list] { return list.size(); },
        .cell_text = [&list](size_t row, size_t col) -> std::string {
            size_t idx = 0;
            std::string result;
            const auto& r = list[row];
            template for (constexpr auto m : members) {
                auto& member = r.[:m:];
                using M = std::remove_cvref_t<decltype(member)>;
                if constexpr (any_field_member) {
                    if constexpr (is_field_v<M>) {
                        if (idx == col)
                            result = table_detail::field_to_string(member);
                        ++idx;
                    }
                } else if constexpr (!has_annotation<m, decltype(skip)>() && LeafType<M>) {
                    if (idx == col)
                        result = format_leaf_value(member);
                    ++idx;
                }
            }
            return result;
        },
        .header = [](size_t col) -> std::string_view {
            return headers[col];
        },
        // Plain rows: copied, the column parsed into its member, set back (the List reports the
        // row as updated). simplify: rows of Field members stay read-only -- a Field cannot be
        // copied, and setting one in place would not tell the List the row changed.
        .set_cell = [l = &list] {
            std::function<bool(size_t, size_t, std::string_view)> set;
            if constexpr (!any_field_member && std::is_copy_constructible_v<Row>)
                set = [l](size_t row, size_t col, std::string_view text) {
                    auto& list = *l;
                    if (row >= list.size()) return false;
                    Row copy = list[row];
                    size_t idx = 0;
                    bool ok = false;
                    template for (constexpr auto m : members) {
                        using M = std::remove_cvref_t<decltype(copy.[:m:])>;
                        if constexpr (!has_annotation<m, decltype(skip)>() && LeafType<M>) {
                            if (idx == col) ok = table_detail::parse_cell(text, copy.[:m:]);
                            ++idx;
                        }
                    }
                    if (ok) list.set(row, std::move(copy));
                    return ok;
                };
            return set;
        }(),
        // A bool column is a checkbox column.
        .cell_check = [&list](size_t row, size_t col) -> std::optional<bool> {
            size_t idx = 0;
            std::optional<bool> result;
            const auto& r = list[row];
            template for (constexpr auto m : members) {
                using M = std::remove_cvref_t<decltype(r.[:m:])>;
                if constexpr (any_field_member) {
                    if constexpr (is_field_v<M>) {
                        if constexpr (std::is_same_v<M, Field<bool>>)
                            if (idx == col) result = r.[:m:].get();
                        ++idx;
                    }
                } else if constexpr (!has_annotation<m, decltype(skip)>() && LeafType<M>) {
                    if constexpr (std::is_same_v<M, bool>)
                        if (idx == col) result = r.[:m:];
                    ++idx;
                }
            }
            return result;
        },
        // An enum column is picked from its names.
        .cell_choices = [](size_t, size_t col) {
            std::vector<std::string> names;
            size_t idx = 0;
            template for (constexpr auto m : members) {
                using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
                if constexpr (!any_field_member && !has_annotation<m, decltype(skip)>() && LeafType<M>) {
                    if (idx == col) names = table_detail::enum_names<M>();
                    ++idx;
                }
            }
            return names;
        },
    };
}

namespace table_detail {
template <typename T>
struct IsLeafVector : std::false_type {};
template <typename X>
struct IsLeafVector<std::vector<X>> : std::bool_constant<LeafType<X>> {};

template <typename T>
consteval bool has_any_soa_column() {
    if constexpr (!std::is_class_v<T>) {
        return false;
    } else {
        static constexpr auto members = std::define_static_array(
            std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));
        bool found = false;
        template for (constexpr auto m : members) {
            using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
            if constexpr (!has_annotation<m, decltype(skip)>() && IsLeafVector<M>::value) {
                found = true;
            }
        }
        return found;
    }
}
} // namespace table_detail

template <typename T>
inline constexpr bool is_soa_struct_v = table_detail::has_any_soa_column<std::remove_cvref_t<T>>();

// Order matters: !is_list_v<T> must be checked (and short-circuit) before
// is_soa_struct_v<T>, or a List<T> would have its private items_ member
// (a std::vector<T>) reflected via access_context::unchecked() and
// spuriously match IsLeafVector, misclassifying every List<LeafType> as
// SOA-shaped. Likewise !ColumnStorage<T> must precede is_soa_struct_v so a
// hand-written ColumnStorage type with vector members isn't reclassified.
template <typename T>
concept SoaStorage = !is_list_v<std::remove_cvref_t<T>>
                      && !ColumnStorage<T>
                      && is_soa_struct_v<T>;

template <SoaStorage T>
TableSource wrap_soa_columns(T& data) {
    using Row = std::remove_cvref_t<T>;
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^Row, std::meta::access_context::unchecked()));

    static const auto headers = [] {
        std::vector<std::string> h;
        template for (constexpr auto m : members) {
            using M = std::remove_cvref_t<typename[:std::meta::type_of(m):]>;
            if constexpr (!has_annotation<m, decltype(skip)>() && table_detail::IsLeafVector<M>::value) {
                constexpr auto override_label = extract_string_annotation<m, label_t>();
                if constexpr (!override_label.empty())
                    h.emplace_back(override_label);
                else
                    h.emplace_back(std::meta::identifier_of(m));
            }
        }
        return h;
    }();

    return TableSource{
        .column_count = [] { return headers.size(); },
        .row_count = [&data] {
            size_t n = 0;
            bool found = false;
            template for (constexpr auto m : members) {
                auto& member = data.[:m:];
                using M = std::remove_cvref_t<decltype(member)>;
                if constexpr (!has_annotation<m, decltype(skip)>() && table_detail::IsLeafVector<M>::value) {
                    if (!found) { n = member.size(); found = true; }
                    else assert(member.size() == n && "SOA columns must all be the same size");
                }
            }
            return n;
        },
        .cell_text = [&data](size_t row, size_t col) -> std::string {
            size_t idx = 0;
            std::string result;
            template for (constexpr auto m : members) {
                auto& member = data.[:m:];
                using M = std::remove_cvref_t<decltype(member)>;
                if constexpr (!has_annotation<m, decltype(skip)>() && table_detail::IsLeafVector<M>::value) {
                    if (idx == col)
                        result = format_leaf_value(member[row]);
                    ++idx;
                }
            }
            return result;
        },
        .header = [](size_t col) -> std::string_view {
            return headers[col];
        },
    };
}

#endif // __cpp_impl_reflection

struct SortKey {
    std::optional<double> number;  // leading number, e.g. 12 for "12 MB"
    std::string text;
};

struct SortSpec {
    size_t column = 0;
    bool descending = false;
    bool operator==(const SortSpec&) const = default;
};

// A cell, by its row and column in the source.
struct CellPlace {
    size_t row = 0;
    size_t column = 0;
    bool operator==(const CellPlace&) const = default;
};

// The cell being edited: the source row and column, and the text being typed (it starts as
// the cell's text, all selected). `rejected`: the source refused the last commit.
struct CellEdit {
    size_t row = 0;
    size_t column = 0;
    TextEdit text{};
    bool rejected = false;
};

// The drop-down list open on a cell (ui::begin_edit): its values, and the one highlighted.
struct CellChoice {
    size_t row = 0;
    size_t column = 0;
    std::vector<std::string> options;
    size_t highlighted = 0;
    Rect area{};   // the list, in the table's coordinates: the tree places it (WidgetNode::popup_area)
};

struct ColumnResize {
    size_t column;  // its position on screen
    float grab_dx;  // pointer offset from the column's right edge when grabbed
};

// A header pressed: a click sorts by it, a drag moves the column.
struct HeaderDrag {
    size_t position;   // the column's position on screen
    float press_x;     // content x of the press
    float x = 0;       // content x now
    bool moving = false;
};

// The Fuzzy toggle beside the filter box is this wide until a measurer says otherwise: the label
// at 12 px plus its padding, in the headless 0.6 em font.
inline constexpr float filter_fuzzy_button_w = 46.f;

struct PRISM_SHARED_TYPE TableState {
    PRISM_SHARED_TYPE_TAG
    size_t column_count = 0;
    // The first frame showing rows moved by a data change or a re-sort: a body click hit-tested
    // against an earlier frame is dropped (see WidgetTree::input_frame).
    std::uint64_t shifted_at = 0;

    DY scroll_y{0};
    Height viewport_h{0};
    Height row_height{0};
    ItemIndex visible_start{0};
    ItemIndex visible_end{0};
    ItemCount overscan{2};

    ScrollEventPolicy event_policy{ScrollEventPolicy::BubbleAtBounds};
    uint8_t show_ticks = 0;

    DX scroll_x{0};
    Width viewport_w{0};
    const TextMeasurer* measurer = nullptr;   // the theme's, set when the table is painted: where a click lands in a text
    LineView text_view{};                     // of the filter box's or a cell's editor
    Width fuzzy_button_w{filter_fuzzy_button_w};   // set from the label's measured width when the table is painted
    Width total_columns_w{0};

    // Selection is in data rows (source indices), so it survives re-sorting.
    // selected_row is the current row; selected_rows every selected row, ascending.
    Field<std::optional<size_t>> selected_row{std::nullopt};
    Field<std::vector<size_t>> selected_rows{};
    std::optional<size_t> anchor_row;  // where shift-click / shift+arrow ranges start

    Field<std::optional<SortSpec>> sort{std::nullopt};
    // View position -> data row, and its inverse; both empty when unsorted.
    std::vector<size_t> order;
    std::vector<size_t> rank;
    std::optional<SortSpec> order_spec;  // the spec `order` was built with
    bool order_stale = true;             // set when the data changes in a way rows cannot tell
    // `order` holds the rows an outline shows (TableSource::row_depth), those under a closed row out; `fold_stale`:
    // a row opened or closed since.
    bool folded = false, fold_stale = true;
    // A clock's seconds when the rows are painted, which a pulsing graph dot follows; `pulsing`: one was painted.
    double painted_at = 0.0;
    bool pulsing = false;
    // Re-sorting only what changed (ui::refresh_order): every row's sort key, kept, and the rows
    // updated or appended since. A table over a List<T> reports them (rows_tracked).
    std::vector<SortKey> keys;
    std::vector<size_t> changed_rows;
    bool rows_tracked = false;
    std::vector<Connection> row_watch;   // the List's per-row signals, for changed_rows

    std::optional<CellEdit> editing;   // a cell being edited in place (ui::begin_edit)
    std::optional<CellChoice> choosing;   // a cell's list of values open (ui::begin_edit)
    // Which cells show the choice arrow (ui::shows_choice_arrow), asked of the source once: the
    // data changing clears it.
    mutable std::unordered_map<std::uint64_t, bool> choice_cells;

    // The filter (vb.table(...).filter()): the rows shown are the rows matching its text
    // (ui::refresh_order). `app_filter`: the app's field holds the text instead of `filter`.
    // `filtered` and `order_filter`: what `order` was built with (ui::refresh_order).
    Field<std::string> filter{};
    Field<std::string>* app_filter = nullptr;
    Field<bool> filter_fuzzy{};           // letters in order instead of substrings (the box's Fuzzy button)
    Field<bool>* app_fuzzy = nullptr;     // the app's field holds it instead
    bool filter_shown = false;            // the box above the header
    std::optional<TextEdit> filter_edit;  // the box has the keyboard
    bool filtered = false;
    std::string order_filter;
    bool order_fuzzy = false;
    std::vector<size_t> order_columns;   // the columns it was matched in
    // By source column, the texts read for the filter (TableSource::column_texts) from the first row on, until the
    // data changes; `kept_rows`: how many rows it had.
    std::vector<std::vector<std::string>> kept_texts;
    size_t kept_rows = 0;
    // A slow source is read for this long a frame (ui::refresh_order). `reading`: rows are left to read; `found`:
    // those matching so far, in their order, among the `searched` first ones. `keeps_shown`: the data changed under
    // the same filter, and the rows shown before stay until all is read.
    std::chrono::nanoseconds read_time = std::chrono::milliseconds{8};
    bool reading = false;
    bool keeps_shown = false;
    std::vector<size_t> found;
    size_t searched = 0;

    // The columns shown, by source index, in screen order; empty: all of them, in the source's
    // order. vb.table(...).columns(field) makes the app's field the one used.
    Field<std::vector<size_t>> own_columns{};
    Field<std::vector<size_t>>* app_columns = nullptr;
    // vb.table(...).selection(field): the app's field holds the selected rows instead of
    // selected_rows; the watch keeps the current row among them when the app sets it.
    Field<std::vector<size_t>>* app_selection = nullptr;
    Connection app_selection_watch;
    // Set for a table over a List<T>: selection() subscribes to the list's row signals through it,
    // so the selected rows stay on the same items (insert, remove, move).
    std::function<std::vector<Connection>(Field<std::vector<size_t>>&)> follow_rows;
    std::vector<Connection> row_shift_watch;
    std::optional<HeaderDrag> header_drag;
    // vb.table(...).sort(field): the app's field and `sort` follow each other.
    Connection app_sort_watch, app_sort_report;
    std::function<void(size_t)> on_activate;   // vb.table(...).on_activate
    std::function<void(CellPlace)> on_cell_click;   // vb.table(...).on_cell_click
    Field<std::optional<size_t>>* app_reveal = nullptr;   // vb.table(...).reveal(field): the row to scroll to, taken once shown

    std::vector<float> column_widths;  // by source column: user-resized widths; 0 or missing = auto
    float auto_column_w = 120.f;
    std::optional<size_t> stretch_column;   // the source column taking the width the others leave
    std::optional<ColumnResize> resizing;

    TableSource source;

    std::vector<WidgetNode> pool;

    std::vector<std::string> header_overrides;

    size_t row_count() const {
        return source.row_count ? source.row_count() : 0;
    }

    // Read from the source each time, like the row count: a query result changes shape with
    // each query. `column_count` is only for a source without one.
    size_t columns() const {
        return source.column_count ? source.column_count() : column_count;
    }

    std::string_view column_header(size_t col) const {
        if (col < header_overrides.size() && !header_overrides[col].empty())
            return header_overrides[col];
        return source.header ? source.header(col) : "";
    }
};

// The filter box's band (one row when shown) and, below it, the header: the rows start after both.
inline Height filter_band_height(const TableState& ts) { return ts.filter_shown ? ts.row_height : Height{0.f}; }
inline Height header_height(const TableState& ts) { return filter_band_height(ts) + ts.row_height; }

// The rows on screen: the matching rows when filtered (ui::refresh_order), else every row.
inline size_t view_count(const TableState& ts) { return ts.filtered || ts.folded ? ts.order.size() : ts.row_count(); }

inline Height content_height(const TableState& ts) {
    return Height{static_cast<float>(view_count(ts)) * ts.row_height.raw()};
}

} // namespace prism::ui
