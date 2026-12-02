# Table filter: an opt-in filter box built into PRISM tables

## Intent

Long tables (Candide's Meson options: ~200 rows on PRISM) need a quick way to find rows. The user
wants it as a general rule: an opt-in filter built into PRISM's data views, not one each app
wires by hand. Tables first; trees may follow with the same rules.

## Goals

- One opt-in call gives a table a filter box: C++ `vb.table(data).filter()`, Python
  `vb.table(h, filter=True)`.
- Typing narrows the rows shown; sorting, selection, scrolling, editing and keyboard movement work
  on the rows left.
- The app can read and set the filter text (tests, a saved state, a "show errors" button).

## Non-goals

- Per-column filters, regex, fuzzy matching, highlighting the matched text.
- Trees (later, same matching rules).

## Anti-goals

- A filter that costs anything for tables that do not opt in.
- Hidden rows that keyboard movement or range selection still walks over.

## Approaches (picked: A)

- **A. A row inside the table, above the header, drawn and edited by the table.** *(User: "an
  opt-in built-in filter".)* Reuses the line editor cell editing already uses (`TextEdit`,
  `draw_line_editor`), so it looks like the table's own editor. One node, nothing for the app to
  place.
- B. The builder places a text field above the table. The table is one node and `TableBuilder`
  holds a reference to it: wrapping it after the fact is fragile.
- C. The app supplies its own field. Rejected by the user: every app would wire it differently.

## The design

**State** (`ui::TableState`): `Field<std::string> filter` (the text), `bool filter_shown`,
`std::optional<TextEdit> filter_edit` while the box has focus. With a non-empty filter the view is
`order` restricted to matching rows: `order`/`rank` are built even when unsorted, and a hidden
row's rank is `npos`. A `view_count(ts)` replaces `row_count()` wherever the code means rows on
screen (paint, scroll extent, keyboard movement, range selection, hit-testing).

**Matching** (pure, `table_ops.hpp`): case-insensitive (ASCII fold); the text split on whitespace;
a row matches when every word is a substring of some shown column's `cell_text`. Empty text:
every row. Re-run when the text or the data changes, merged with the sort (`refresh_order`).
`simplify:` a full O(rows x columns) pass per keystroke; incremental narrowing (a longer text only
scans the rows still shown) when a 100k-row table needs it (perf_lab).

**The box**: a band of `row_height` above the header, `"Filter"` placeholder in the muted text
colour, a clear button (x) when not empty. Click it, or press Ctrl+F in the table, to type there;
Escape clears it (a second Escape leaves it); Down or Enter moves focus to the first row shown.

**Selection**: kept in data rows as today. A selected row the filter hides stays selected
(clearing the filter shows it again) but the current row moves to the first row shown when it is
hidden. Ranges (Shift) only take rows shown.

**API**:
- C++: `TableBuilder& filter()`; `TableBuilder& filter(Field<std::string>& text)` (the app owns
  the text; the box still shows).
- Python: `vb.table(h, ..., filter=False)`; handle `filter` (str, read and assignable).
- Docs: `doc/widgets/data/table.md` (the filter section, a complete example) and the gallery's
  table gets `.filter()`.

**Candide**: the Meson options table uses `filter=True`.

## Tests (reproducer-first)

- Pure: `filter_rows` matching (case, several words, words in different columns, empty text,
  hidden columns ignored).
- `TableState`: filtered + sorted order; `view_count`; a data change re-filters; selection rules.
- Input: typing into the box, Escape, Down to the rows, Ctrl+F; keyboard movement skips hidden rows.
- Pixels: the box drawn above the header; a filtered table shows only the matching rows.
- Python: `filter=True`, `handle.filter` set from code narrows the rows.

## Left to the builder

- Exact box metrics and clear-button glyph; which theme colours.
- Whether the box takes focus with a single click or the table's own focus first.
