#pragma once

#include <prism/app/widget_tree_traversal.hpp>
#include <prism/delegates/text_delegates.hpp>
#include <prism/input/input_event.hpp>
#include <prism/ui/cursor.hpp>
#include <prism/ui/table_ops.hpp>
#include <prism/ui/widget_node.hpp>

#include <optional>

namespace prism::app {

struct TableInputResult {
    bool repaint = false;
    std::optional<ui::CursorShape> cursor;  // set on pointer events
    std::optional<size_t> activated = std::nullopt;   // the source row opened: vb.table(...).on_activate
    std::optional<ui::CellPlace> clicked = std::nullopt;   // vb.table(...).on_cell_click
};

namespace table_input_detail {
using namespace prism::core;
using namespace prism::input;
using namespace prism::ui;

inline DY max_scroll_y(const TableState& ts) {
    return widget_detail::max_scroll(content_height(ts), ts.viewport_h);
}

void reveal_current(TableState& ts);

// The row the app asked to see (vb.table(...).reveal), once the table has a size and its rows are read.
void reveal_asked(TableState& ts);

inline bool in_filter_box(const TableState& ts, Point local) { return local.y.raw() < filter_band_height(ts).raw(); }
inline bool in_header(const TableState& ts, Point local) {
    return !in_filter_box(ts, local) && local.y.raw() < header_height(ts).raw();
}
inline bool in_body(const TableState& ts, Point local) { return local.y.raw() >= header_height(ts).raw(); }
inline float content_x(const TableState& ts, Point local) { return local.x.raw() + ts.scroll_x.raw(); }

CursorShape hover_cursor(const TableState& ts, Point local);

TableInputResult header_press(TableState& ts, Point local);

// A header released: a click sorts by its column, a drag drops the column where it is.
TableInputResult header_release(TableState& ts);

// Beyond this many pixels, a pressed header is dragged, not clicked.
inline constexpr float header_drag_slop = 4.f;

// The column whose checkbox (4 to 20 px into the cell) is under `local`, in source row `row`.
// simplify: Space does not toggle a box yet (the keys move rows); add it with a current cell.
std::optional<size_t> check_box_at(const TableState& ts, size_t row, Point local);

// Whether `local` is on the arrow of source row `row` that opens and closes it (an outline's first column).
bool on_fold_arrow(const TableState& ts, size_t row, Point local);

// Right opens the current row, or goes to its first child; Left closes it, or goes to its parent.
bool fold_key(TableState& ts, const KeyPress& kp, size_t row);

// ---- The filter box --------------------------------------------------------

// The clear button: the box's right end, one row wide, while there is text.
inline bool on_clear_button(const TableState& ts, Point local) {
    return !filter_text(ts).empty() && local.x.raw() >= ts.viewport_w.raw() - ts.row_height.raw();
}

// The Fuzzy button: left of the clear button.
bool on_fuzzy_button(const TableState& ts, Point local);

inline void toggle_fuzzy(TableState& ts) { fuzzy_field(ts).set(!filter_is_fuzzy(ts)); }

void begin_filter_edit(TableState& ts);

void set_filter(TableState& ts, TextEdit edit);

// The mouse in the editor being typed in, the filter's or a cell's: the caret, the selection.
void edit_with_mouse(TableState& ts, const input::InputEvent& ev);

TableInputResult filter_press(TableState& ts, const MouseButton& mb);

// Down or Enter: from the box to the first row shown, if any.
void leave_filter_for_rows(TableState& ts);

// Keys while the box has the keyboard: Escape clears the text, then leaves; Down and Enter go
// to the rows; the rest edit the text.
TableInputResult filter_key(TableState& ts, const KeyPress& kp);

// ---- The list of a choice cell ----------------------------------------------

// The option under `local`, if the open list is there.
std::optional<size_t> choice_at(const TableState& ts, Point local);

// A press with the list open: on an option it picks it; anywhere else it only closes the list
// (and goes on to do what it would have done).
std::optional<TableInputResult> choice_press(TableState& ts, Point local);

// Keys while the list is open: the arrows move, a letter jumps, Enter picks, Escape closes.
TableInputResult choice_key(TableState& ts, const KeyPress& kp);

std::optional<CellPlace> cell_at(const TableState& ts, size_t row, Point local);

std::optional<size_t> view_row_at(const TableState& ts, Point local);

TableInputResult body_press(TableState& ts, Point local, uint16_t m, uint8_t clicks);

// A right press on a row selects it, unless it is selected already: the table's context menu
// acts on the selection.
TableInputResult context_press(TableState& ts, Point local);

TableInputResult on_button(TableState& ts, const MouseButton& mb);

TableInputResult on_move(TableState& ts, const MouseMove& mm);

// Horizontal only: the vertical wheel goes through WidgetTree::scroll_at, like every
// scrollable, which also shows the scrollbar and bubbles to the parent at the ends.
TableInputResult on_scroll(TableState& ts, const MouseScroll& ms);

void move_current(TableState& ts, size_t pos, bool extend);

// Keys while a cell is edited: Enter commits, Escape cancels, Tab commits and edits the next
// cell (Shift+Tab the previous one); the rest edit the text.
TableInputResult edit_key(TableState& ts, const KeyPress& kp);

bool apply_navigation_key(TableState& ts, const KeyPress& kp, std::optional<size_t> pos, size_t n);

TableInputResult on_key(TableState& ts, const KeyPress& kp);

} // namespace table_input_detail

// Keeps the table's popup (the open list) in step with its state: opened below the cell when a
// list opens, dropped when it closes. The tree moves the popup inside the window.
void sync_choice_popup(ui::WidgetNode& node, ui::TableState& ts);

std::optional<std::string_view> typed_text(const input::InputEvent& ev);

// Pointer positions are local to the table widget (the filter box, when shown, at y = 0, then
// the header).
TableInputResult handle_table_input(ui::TableState& ts, const input::InputEvent& ev);

} // namespace prism::app
