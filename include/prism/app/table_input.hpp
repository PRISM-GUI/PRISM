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

inline void reveal_current(TableState& ts) {
    auto row = ts.selected_row.get();
    if (!row || view_position(ts, *row) == hidden_row) return;
    DY top{static_cast<float>(view_position(ts, *row)) * ts.row_height.raw()};
    ts.scroll_y = widget_detail::reveal_row_offset(top, ts.row_height, ts.scroll_y, ts.viewport_h, max_scroll_y(ts));
}

// The row the app asked to see (vb.table(...).reveal), once the table has a size and its rows are read.
inline void reveal_asked(TableState& ts) {
    if (!ts.app_reveal || !ts.app_reveal->get() || ts.viewport_h.raw() <= 0.f || ts.reading) return;
    const size_t row = *ts.app_reveal->get();
    if (row < ts.row_count() && view_position(ts, row) == hidden_row) {   // shown by the next frame
        filter_field(ts).set("");
        if (ts.filter_edit) ts.filter_edit = TextEdit{};
        return;
    }
    ts.app_reveal->set(std::nullopt);
    if (row >= ts.row_count()) return;
    select_single(ts, row);
    reveal_current(ts);
}

inline bool in_filter_box(const TableState& ts, Point local) { return local.y.raw() < filter_band_height(ts).raw(); }
inline bool in_header(const TableState& ts, Point local) {
    return !in_filter_box(ts, local) && local.y.raw() < header_height(ts).raw();
}
inline bool in_body(const TableState& ts, Point local) { return local.y.raw() >= header_height(ts).raw(); }
inline float content_x(const TableState& ts, Point local) { return local.x.raw() + ts.scroll_x.raw(); }

inline CursorShape hover_cursor(const TableState& ts, Point local) {
    bool on_edge = in_header(ts, local) && resize_handle_at(column_edges(ts), content_x(ts, local));
    return on_edge || ts.resizing ? CursorShape::ResizeEW : CursorShape::Default;
}

inline TableInputResult header_press(TableState& ts, Point local) {
    auto edges = column_edges(ts);
    float x = content_x(ts, local);
    if (auto c = resize_handle_at(edges, x)) {
        ts.resizing = ColumnResize{*c, x - edges[*c + 1]};
        return {false, CursorShape::ResizeEW};
    }
    if (auto c = column_at(edges, x)) ts.header_drag = HeaderDrag{*c, x, x};   // sorts or moves on release
    return {false, CursorShape::Default};
}

// A header released: a click sorts by its column, a drag drops the column where it is.
inline TableInputResult header_release(TableState& ts) {
    auto d = *ts.header_drag;
    ts.header_drag.reset();
    auto shown = shown_columns(ts);
    if (d.position >= shown.size()) return {true, std::nullopt};
    if (d.moving) move_column(ts, d.position, drop_position(column_edges(ts), d.position, d.x));
    else ts.sort.set(next_sort(ts.sort.get(), shown[d.position]));
    return {true, std::nullopt};
}

// Beyond this many pixels, a pressed header is dragged, not clicked.
inline constexpr float header_drag_slop = 4.f;

// The column whose checkbox (4 to 20 px into the cell) is under `local`, in source row `row`.
// simplify: Space does not toggle a box yet (the keys move rows); add it with a current cell.
inline std::optional<size_t> check_box_at(const TableState& ts, size_t row, Point local) {
    auto edges = column_edges(ts);
    float x = content_x(ts, local);
    auto pos = column_at(edges, x);
    if (!pos) return std::nullopt;
    size_t c = shown_columns(ts)[*pos];
    float in = x - edges[*pos] - (ts.folded && *pos == 0 ? fold_arrow_w : 0.f);
    return is_check_cell(ts, row, c) && in >= 4.f && in < 20.f ? std::optional<size_t>{c} : std::nullopt;
}

// Whether `local` is on the arrow of source row `row` that opens and closes it (an outline's first column).
inline bool on_fold_arrow(const TableState& ts, size_t row, Point local) {
    const auto edges = column_edges(ts);
    const float in = content_x(ts, local) - edges.front();
    return ts.folded && has_child_rows(ts, row) && in >= 0.f && in < fold_arrow_w + 4.f;
}

// Right opens the current row, or goes to its first child; Left closes it, or goes to its parent.
inline bool fold_key(TableState& ts, const KeyPress& kp, size_t row) {
    if (!ts.folded || (kp.key != keys::right && kp.key != keys::left) || kp.mods) return false;
    const bool right = kp.key == keys::right;
    if (has_child_rows(ts, row) && row_is_open(ts, row) != right) return set_row_open(ts, row, right);
    const int depth = ts.source.row_depth(row);
    std::optional<size_t> to;
    if (right && has_child_rows(ts, row)) to = row + 1;
    for (size_t r = row; !right && !to && r-- > 0;)
        if (ts.source.row_depth(r) < depth) to = r;
    if (!to) return false;
    select_single(ts, *to);
    reveal_current(ts);
    return true;
}

// ---- The filter box --------------------------------------------------------

// The clear button: the box's right end, one row wide, while there is text.
inline bool on_clear_button(const TableState& ts, Point local) {
    return !filter_text(ts).empty() && local.x.raw() >= ts.viewport_w.raw() - ts.row_height.raw();
}

// The Fuzzy button: left of the clear button.
inline bool on_fuzzy_button(const TableState& ts, Point local) {
    const auto left = fuzzy_button_left(ts);
    return left && local.x.raw() >= *left && local.x.raw() < ts.viewport_w.raw() - ts.row_height.raw();
}

inline void toggle_fuzzy(TableState& ts) { fuzzy_field(ts).set(!filter_is_fuzzy(ts)); }

inline void begin_filter_edit(TableState& ts) {
    if (ts.editing && !commit_edit(ts)) cancel_edit(ts);
    const auto& text = filter_text(ts);
    ts.filter_edit = text_edit::move_to(TextEdit{text}, text.size(), false);
    ts.text_view = {};
}

inline void set_filter(TableState& ts, TextEdit edit) {
    filter_field(ts).set(edit.text);
    ts.filter_edit = std::move(edit);
}

// The mouse in the editor being typed in, the filter's or a cell's: the caret, the selection.
inline void edit_with_mouse(TableState& ts, const input::InputEvent& ev) {
    TextEdit* e = ts.filter_edit ? &*ts.filter_edit : ts.editing ? &ts.editing->text : nullptr;
    if (!e) { ts.text_view.dragging = false; return; }
    const Rect box = ts.filter_edit ? filter_text_box(ts) : cell_rect(ts, ts.editing->row, ts.editing->column);
    if (auto after = text_detail::line_editor_mouse(ts.measurer, *e, ts.text_view, ev, box.origin.x.raw(), box.extent.w.raw(), table_font))
        *e = *after;
}

inline TableInputResult filter_press(TableState& ts, const MouseButton& mb) {
    const Point local = mb.position;
    if (on_fuzzy_button(ts, local)) {
        toggle_fuzzy(ts);
        return {true, CursorShape::Default};
    }
    if (on_clear_button(ts, local)) {
        filter_field(ts).set("");
        if (ts.filter_edit) ts.filter_edit = TextEdit{};
        return {true, CursorShape::Default};
    }
    if (!ts.filter_edit) begin_filter_edit(ts);
    edit_with_mouse(ts, mb);
    return {true, CursorShape::Default};
}

// Down or Enter: from the box to the first row shown, if any.
inline void leave_filter_for_rows(TableState& ts) {
    ts.filter_edit.reset();
    refresh_order(ts, true);   // the text changed since the last frame
    if (view_count(ts) == 0) return;
    select_single(ts, source_row(ts, 0));
    reveal_current(ts);
}

// Keys while the box has the keyboard: Escape clears the text, then leaves; Down and Enter go
// to the rows; the rest edit the text.
inline TableInputResult filter_key(TableState& ts, const KeyPress& kp) {
    auto& e = *ts.filter_edit;
    if (kp.key == keys::escape) {
        if (e.text.empty()) ts.filter_edit.reset();
        else set_filter(ts, TextEdit{});
    } else if (kp.key == keys::z && (kp.mods & mods::alt) && !(kp.mods & mods::ctrl)) {
        toggle_fuzzy(ts);
    } else if (kp.key == keys::down || kp.key == keys::enter) {
        leave_filter_for_rows(ts);
    } else if (auto after = text_detail::common_edit_key(e, kp)) {
        set_filter(ts, *after);
    } else {
        return {};
    }
    return {true, std::nullopt};
}

// ---- The list of a choice cell ----------------------------------------------

// The option under `local`, if the open list is there.
inline std::optional<size_t> choice_at(const TableState& ts, Point local) {
    if (!ts.choosing) return std::nullopt;
    Rect list = ts.choosing->area;
    if (!list.contains(local)) return std::nullopt;
    return static_cast<size_t>((local.y.raw() - list.origin.y.raw()) / choice_option_h);
}

// A press with the list open: on an option it picks it; anywhere else it only closes the list
// (and goes on to do what it would have done).
inline std::optional<TableInputResult> choice_press(TableState& ts, Point local) {
    if (auto i = choice_at(ts, local)) {
        pick_choice(ts, *i);
        return TableInputResult{true, CursorShape::Default};
    }
    cancel_choice(ts);
    return std::nullopt;
}

// Keys while the list is open: the arrows move, a letter jumps, Enter picks, Escape closes.
inline TableInputResult choice_key(TableState& ts, const KeyPress& kp) {
    bool letter = kp.key >= 'a' && kp.key <= 'z' && !mods::shortcut(kp.mods);
    if (letter) jump_choice(ts, static_cast<char>(kp.key));
    else if (kp.key == keys::down) move_choice(ts, +1);
    else if (kp.key == keys::up) move_choice(ts, -1);
    else if (kp.key == keys::enter) pick_choice(ts, ts.choosing->highlighted);
    else if (kp.key == keys::escape) cancel_choice(ts);
    else return {};
    return {true, std::nullopt};
}

inline std::optional<CellPlace> cell_at(const TableState& ts, size_t row, Point local) {
    const auto shown = column_at(column_edges(ts), content_x(ts, local));
    return shown ? std::optional{CellPlace{row, shown_columns(ts)[*shown]}} : std::nullopt;
}

inline std::optional<size_t> view_row_at(const TableState& ts, Point local) {
    const float body_y = local.y.raw() - header_height(ts).raw() + ts.scroll_y.raw();
    if (body_y < 0.f) return std::nullopt;
    const auto pos = static_cast<size_t>(body_y / ts.row_height.raw());
    return pos < view_count(ts) ? std::optional{pos} : std::nullopt;
}

inline TableInputResult body_press(TableState& ts, Point local, uint16_t m, uint8_t clicks) {
    if (ts.editing && !commit_edit(ts)) cancel_edit(ts);   // a click elsewhere ends the edit
    auto pos = view_row_at(ts, local);
    if (!pos) return {true, CursorShape::Default};
    size_t row = source_row(ts, *pos);
    if (on_fold_arrow(ts, row, local)) {
        set_row_open(ts, row, !row_is_open(ts, row));
        return {true, CursorShape::Default};
    }
    if (auto c = check_box_at(ts, row, local)) {   // every click on a box flips it
        toggle_check(ts, row, *c);
        return {true, CursorShape::Default};
    }
    if (clicks >= 2) {   // a double-click edits the cell, or opens the row
        select_single(ts, row);
        if (auto cell = cell_at(ts, row, local)) begin_edit(ts, row, cell->column);
        const bool edits = ts.editing || ts.choosing;
        return {true, CursorShape::Default, edits ? std::nullopt : std::optional{row}};
    }
    if (m & mods::shift)
        select_range_to(ts, *pos);
    else if (mods::shortcut(m))
        toggle_row(ts, row);
    else if (only_selected(ts, row))
        clear_selection(ts);
    else
        select_single(ts, row);
    const bool plain = !(m & mods::shift) && !mods::shortcut(m);
    return {true, CursorShape::Default, std::nullopt, plain ? cell_at(ts, row, local) : std::nullopt};
}

// A right press on a row selects it, unless it is selected already: the table's context menu
// acts on the selection.
inline TableInputResult context_press(TableState& ts, Point local) {
    if (in_filter_box(ts, local) || in_header(ts, local)) return {};
    auto pos = view_row_at(ts, local);
    if (!pos) return {};
    if (size_t row = source_row(ts, *pos); !is_selected(ts, row)) select_single(ts, row);
    return {true, CursorShape::Default};
}

inline TableInputResult on_button(TableState& ts, const MouseButton& mb) {
    if (mb.button == buttons::right) return mb.pressed ? context_press(ts, mb.position) : TableInputResult{};
    if (mb.button != buttons::left) return {};
    if (!mb.pressed && ts.header_drag) return header_release(ts);
    if (!mb.pressed) {
        ts.text_view.dragging = false;
        bool was_resizing = ts.resizing.has_value();
        ts.resizing.reset();
        return {was_resizing, hover_cursor(ts, mb.position)};
    }
    if (ts.choosing)
        if (auto picked = choice_press(ts, mb.position)) return *picked;
    if (in_filter_box(ts, mb.position)) return filter_press(ts, mb);
    ts.filter_edit.reset();   // a press elsewhere leaves the box; its text stays
    if (ts.editing && in_body(ts, mb.position) && cell_rect(ts, ts.editing->row, ts.editing->column).contains(mb.position)) {
        edit_with_mouse(ts, mb);
        return {true, CursorShape::Default};
    }
    return in_header(ts, mb.position) ? header_press(ts, mb.position) : body_press(ts, mb.position, mb.mods, mb.clicks);
}

inline TableInputResult on_move(TableState& ts, const MouseMove& mm) {
    if (auto i = choice_at(ts, mm.position)) {   // the list follows the pointer
        bool moved = ts.choosing->highlighted != *i;
        ts.choosing->highlighted = *i;
        return {moved, CursorShape::Default};
    }
    if (ts.text_view.dragging) {
        edit_with_mouse(ts, mm);
        return {true, CursorShape::Default};
    }
    if (!(mm.buttons & buttons::left)) ts.header_drag.reset();             // release was lost
    if (ts.header_drag) {
        auto& d = *ts.header_drag;
        d.x = content_x(ts, mm.position);
        d.moving = d.moving || std::abs(d.x - d.press_x) > header_drag_slop;
        return {d.moving, CursorShape::Default};
    }
    if (ts.resizing && !(mm.buttons & buttons::left)) ts.resizing.reset();  // release was lost
    if (!ts.resizing) return {false, hover_cursor(ts, mm.position)};
    size_t c = ts.resizing->column;
    float left = column_edges(ts)[c];
    set_column_width(ts, shown_columns(ts)[c], content_x(ts, mm.position) - ts.resizing->grab_dx - left);
    return {true, CursorShape::ResizeEW};
}

// Horizontal only: the vertical wheel goes through WidgetTree::scroll_at, like every
// scrollable, which also shows the scrollbar and bubbles to the parent at the ends.
inline TableInputResult on_scroll(TableState& ts, const MouseScroll& ms) {
    cancel_choice(ts);   // the list hangs from a cell that moves
    DX x{std::clamp(ts.scroll_x.raw() + ms.dx.raw() * 20.f, 0.f, max_scroll_x(ts))};
    bool moved = x != ts.scroll_x;
    ts.scroll_x = x;
    return {moved, std::nullopt};
}

inline void move_current(TableState& ts, size_t pos, bool extend) {
    if (extend && ts.anchor_row)
        select_range_to(ts, pos);
    else
        select_single(ts, source_row(ts, pos));
}

// Keys while a cell is edited: Enter commits, Escape cancels, Tab commits and edits the next
// cell (Shift+Tab the previous one); the rest edit the text.
inline TableInputResult edit_key(TableState& ts, const KeyPress& kp) {
    auto& e = *ts.editing;
    if (kp.key == keys::enter) commit_edit(ts);
    else if (kp.key == keys::escape) cancel_edit(ts);
    else if (kp.key == keys::tab) {
        size_t row = e.row, col = e.column;
        auto next = next_editable_column(ts, col, (kp.mods & mods::shift) ? -1 : +1, row);
        if (commit_edit(ts) && next) begin_edit(ts, row, *next);
    } else if (auto after = text_detail::common_edit_key(e.text, kp)) {
        e.text = *after;
    } else {
        return {};
    }
    return {true, std::nullopt};
}

inline bool apply_navigation_key(TableState& ts, const KeyPress& kp, std::optional<size_t> pos, size_t n) {
    const bool extend = (kp.mods & mods::shift) != 0;
    DY page{ts.viewport_h.raw()};
    if (kp.key == keys::down) move_current(ts, pos ? std::min(*pos + 1, n - 1) : 0, extend);
    else if (kp.key == keys::up && pos) move_current(ts, *pos > 0 ? *pos - 1 : 0, extend);
    else if (kp.key == keys::home) move_current(ts, 0, extend);
    else if (kp.key == keys::end) move_current(ts, n - 1, extend);
    else if (kp.key == keys::page_down)
        ts.scroll_y = DY{std::min(ts.scroll_y.raw() + page.raw(), max_scroll_y(ts).raw())};
    else if (kp.key == keys::page_up)
        ts.scroll_y = DY{std::max(ts.scroll_y.raw() - page.raw(), 0.f)};
    else
        return false;
    if (kp.key != keys::page_down && kp.key != keys::page_up) reveal_current(ts);
    return true;
}

inline TableInputResult on_key(TableState& ts, const KeyPress& kp) {
    if (ts.filter_edit) return filter_key(ts, kp);
    if (ts.editing) return edit_key(ts, kp);
    if (ts.choosing) return choice_key(ts, kp);
    if (kp.key == keys::f && mods::shortcut(kp.mods) && ts.filter_shown) {
        begin_filter_edit(ts);
        return {true, std::nullopt};
    }
    if (kp.key == keys::f2 && ts.selected_row.get()) {
        if (auto c = first_editable_column(ts, *ts.selected_row.get())) begin_edit(ts, *ts.selected_row.get(), *c);
        return {true, std::nullopt};
    }
    size_t n = view_count(ts);
    if (n == 0) return {};
    auto current = ts.selected_row.get();
    auto pos = current ? std::optional{view_position(ts, *current)} : std::nullopt;
    if (kp.key == keys::space && pos && *pos != hidden_row) {   // the row's first box that takes the change
        const bool flipped = std::ranges::any_of(shown_columns(ts), [&](size_t c) { return toggle_check(ts, *current, c); });
        return {flipped, std::nullopt};
    }
    if (kp.key == keys::enter && pos && *pos != hidden_row) return {false, std::nullopt, *current};
    if (current && pos && *pos != hidden_row && fold_key(ts, kp, *current)) return {true, std::nullopt};

    if (kp.key == keys::a && mods::shortcut(kp.mods)) {
        select_all(ts);
        return {true, std::nullopt};
    }
    return apply_navigation_key(ts, kp, pos, n) ? TableInputResult{true, std::nullopt} : TableInputResult{};
}

} // namespace table_input_detail

// Keeps the table's popup (the open list) in step with its state: opened below the cell when a
// list opens, dropped when it closes. The tree moves the popup inside the window.
inline void sync_choice_popup(ui::WidgetNode& node, ui::TableState& ts) {
    if (ts.choosing && !node.popup_area) {
        node.popup_area = ui::choice_list_below(ts);
        node.popup_opened_from = ui::choice_cell_rect(ts);
        node.popup_scroll_closes = true;
    } else if (!ts.choosing && node.popup_area) {
        node.popup_area.reset();
        node.popup_opened_from.reset();
    }
}

inline std::optional<std::string_view> typed_text(const input::InputEvent& ev) {
    if (auto* ti = std::get_if<input::TextInput>(&ev)) return ti->text;
    if (auto* p = std::get_if<input::Paste>(&ev)) return p->text;
    return std::nullopt;
}

// Pointer positions are local to the table widget (the filter box, when shown, at y = 0, then
// the header).
inline TableInputResult handle_table_input(ui::TableState& ts, const input::InputEvent& ev) {
    using namespace table_input_detail;
    if (ts.row_height.raw() <= 0.f) return {};
    if (auto* mb = std::get_if<input::MouseButton>(&ev)) return on_button(ts, *mb);
    if (auto* mm = std::get_if<input::MouseMove>(&ev)) return on_move(ts, *mm);
    if (auto* ms = std::get_if<input::MouseScroll>(&ev)) return on_scroll(ts, *ms);
    if (auto* kp = std::get_if<input::KeyPress>(&ev)) return on_key(ts, *kp);
    if (std::holds_alternative<input::TextDrop>(ev)) {
        edit_with_mouse(ts, ev);
        return {ts.filter_edit || ts.editing, std::nullopt};
    }
    if (auto* composition = std::get_if<input::Composition>(&ev)) {
        if (!ts.filter_edit && !ts.editing) return {};
        ui::text_detail::keep_composition(ts.text_view, *composition);
        return {true, std::nullopt};
    }
    auto text = typed_text(ev);
    if (!text) return {};
    ts.text_view.preedit.clear();
    if (ts.filter_edit) {   // typed or pasted text goes into the box, the cell being edited, or the open list
        set_filter(ts, text_edit::insert(*ts.filter_edit, *text, 0));
    } else if (ts.editing) {
        ts.editing->text = text_edit::insert(ts.editing->text, *text, 0);
        ts.editing->rejected = false;
    } else if (ts.choosing && !text->empty()) {
        jump_choice(ts, text->front());
    } else {
        return {};
    }
    return {true, std::nullopt};
}

} // namespace prism::app
