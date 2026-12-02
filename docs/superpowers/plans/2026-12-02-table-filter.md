# Table Filter Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** An opt-in filter box built into PRISM tables: typing narrows the rows; sorting, selection, scrolling and keys work on the rows left.

**Architecture:** The filter restricts the table's existing view mapping (`TableState::order`/`rank`, read through `source_row`/`view_position`), so every caller follows it once the code that means "rows on screen" asks `view_count(ts)` instead of `row_count()`. The box is a band of `row_height` above the header, drawn into the header overlay and edited with the `TextEdit` and `draw_line_editor` cell editing already uses.

**Tech Stack:** C++26 header code (`include/prism/ui/table*.hpp`, `include/prism/app/table_*.hpp`), doctest, nanobind (`python/src/prism_ext.cpp`), pytest.

**Spec:** `docs/superpowers/specs/2026-12-02-table-filter-design.md`

## Global Constraints

- Opt-in: a table without `.filter()` draws, lays out and costs exactly what it does today.
- Matching: ASCII case fold; text split on whitespace; a row matches when every word is a substring of the `cell_text` of some **shown** column (`shown_columns(ts)`); empty text matches every row.
- Placeholder text `"Filter"`; Ctrl+F focuses the box; Escape clears, a second Escape leaves; Down or Enter goes to the first row shown.
- A selected row the filter hides stays in `selected_rows`; the current row (`selected_row`) moves to the first row shown when hidden; Shift ranges take only rows shown.
- Builds and tests run on the Coder workspace `prism`, one at a time, foreground (`ninja -C builddir && meson test -C builddir`). Agents other than Claude do not build there: they syntax-check locally (below) and Claude runs the suite.
- Local syntax check for one test file: `g++ -std=c++26 -fsyntax-only -Iinclude -Isubprojects/doctest-2.4.12 -DPRISM_NO_SDL tests/<file>.cpp` (adjust the doctest folder name to what `ls subprojects` shows).
- No bare `detail` namespace (AGENTS.md): helpers go in `table_detail`.

## Review Focus

1. A filter that hides every row: the table shows no rows, no crash on keys, Enter/Down do nothing, the current row is `nullopt`.
2. Data rows removed while filtered (source shrinks): no `order` entry past `row_count()`.
3. A hidden column holding the only match: the row is not shown (matching reads shown columns only).
4. Editing a cell so it no longer matches: the edit commits, the row leaves the view on the next refresh, selection stays valid.
5. Scroll position past the end after narrowing: `scroll_y` clamps to the new extent.

---

### Task 1: Matching (pure) — delegated to Qwen

**Files:**
- Modify: `include/prism/ui/table_ops.hpp` (next to the sort helpers, namespace `prism::ui` / `table_detail`)
- Test: `tests/test_table_ops.cpp`

**Interfaces:**
- Produces:
  - `std::vector<std::string> table_detail::filter_words(std::string_view text)` — lower-cased (ASCII) words, split on any whitespace, empty strings dropped.
  - `bool table_detail::row_matches(const TableSource& src, size_t row, std::span<const size_t> columns, std::span<const std::string> words)`
  - `std::vector<size_t> matching_rows(const TableSource& src, std::span<const size_t> columns, std::string_view text)` — ascending source rows; all rows for empty text.

- [ ] **Step 1: Write the failing tests** (`TEST_CASE`s in `tests/test_table_ops.cpp`, over a `TableSource` built from a 3x3 `std::vector<std::vector<std::string>>` like the file's other cases):
  rows `{"cpp_args","-O2","compiler"}`, `{"b_lto","false","base"}`, `{"docs","auto","user"}`.
  - `matching_rows(src, {0,1,2}, "")` == `{0,1,2}`
  - `"LTO"` → `{1}` (case)
  - `"cpp -o2"` → `{0}` (two words, same row); `"cpp base"` → `{}` (words must all match one row)
  - `"lto base"` → `{1}` (words in different columns)
  - columns `{0}` only, text `"compiler"` → `{}` (hidden column ignored)
  - `"  docs   "` → `{2}`; `filter_words("A  b\tC")` == `{"a","b","c"}`
- [ ] **Step 2: Syntax-check locally** (Global Constraints command). Expected: errors only for the missing functions.
- [ ] **Step 3: Implement** the three functions. `simplify:` comment on `matching_rows`: a full pass per text change; scan only the rows still shown when the text grows, when perf_lab's 100k rows need it.
- [ ] **Step 4: Syntax-check locally again.** Expected: clean. (Claude runs the doctest on Coder.)
- [ ] **Step 5: Commit** `feat(table): filter matching: every word in some shown column, case-insensitive`

### Task 2: Filtered view in TableState — Claude

**Files:** `include/prism/ui/table.hpp` (TableState), `include/prism/ui/table_ops.hpp` (`refresh_order`, `source_row`, `view_position`, selection helpers, new `view_count`), `include/prism/app/table_input.hpp`, `include/prism/app/widget_tree_layout.hpp:67,267`, `src/app/widget_tree.cpp:1181`. Tests: `tests/test_table_ops.cpp`, `tests/test_table_selection.cpp`.

**Interfaces:**
- Consumes: `matching_rows` (Task 1).
- Produces: `TableState::filter` (`Field<std::string>`), `TableState::app_filter` (`Field<std::string>*`), `TableState::filter_shown` (`bool`), `std::optional<TextEdit> TableState::filter_edit`; `Field<std::string>& filter_field(TableState&)` (the app's field when set); `size_t view_count(const TableState&)`; `inline constexpr size_t hidden_row = SIZE_MAX` (rank of a hidden row).

- [ ] **Step 1: Failing tests:** filtered+sorted order (sort by column 0 descending, filter `"b"` → view rows in sort order, only matching); `view_count` equals matches; unfiltered table keeps `order` empty (no cost); data change re-filters (`order_stale`); selection: hidden current row moves to the first shown, `selected_rows` keeps the hidden one; Shift range over a filtered view takes only shown rows; Review Focus 1, 2 and 4.
- [ ] **Step 2: Build+run on Coder, see them fail.**
- [ ] **Step 3: Implement:** `refresh_order` builds `order` from `matching_rows` merged with the sort (sorted keys restricted to matching rows) whenever the filter text is non-empty, `rank[r] = hidden_row` for hidden rows; refresh when the text changes (`order_stale`); replace the "rows on screen" uses of `row_count()` with `view_count(ts)` (the sites listed under Files; `row_count()` stays for source bounds); clamp `scroll_y` (Review Focus 5).
- [ ] **Step 4: Full suite on Coder.** Expected: all pass.
- [ ] **Step 5: Commit** `feat(table): a filtered view: rows on screen are the matching rows, in sort order`

### Task 3: The box: draw and input — Claude

**Files:** `include/prism/app/table_paint.hpp` (`render_table_header`), `include/prism/app/table_input.hpp` (`in_header`, presses, keys), `include/prism/app/widget_tree_layout.hpp` (`table_header_h` = 2 rows when `filter_shown`). Tests: `tests/test_table.cpp` (input), `tests/test_pixels.cpp`.

- [ ] **Step 1: Failing tests:** a click in the band starts `filter_edit`; typed text lands in `filter_field`; Escape clears, a second Escape ends the edit; Down moves the current row to the first shown and ends the edit; Ctrl+F in the table starts the edit; a click on the clear button empties it; header clicks still sort (band offset); pixels: the placeholder drawn above the header, a filtered table paints only matching rows.
- [ ] **Step 2: Coder, see them fail.**
- [ ] **Step 3: Implement:** band at y 0, header at y `row_height`; the box with `draw_line_editor` (muted `"Filter"` placeholder when empty and not editing), clear glyph at the right when not empty; key handling reuses the cell editor's `TextEdit` keys.
- [ ] **Step 4: Full suite on Coder.**
- [ ] **Step 5: Commit** `feat(table): the filter box above the header`

### Task 4: API: builder and Python — Claude

**Files:** `include/prism/app/view_builder.hpp` (`TableBuilder::filter()`, `filter(Field<std::string>&)`), `python/src/prism_ext.cpp` (`vb.table(..., filter=False)`, `BoundTable.filter` property), `python/prism/__init__.py` if the handle is wrapped there. Tests: `tests/test_table.cpp`, `python/tests/test_prism_python.py`.

- [ ] **Step 1: Failing tests:** `.filter()` sets `filter_shown`; `.filter(text)` uses the app's field (setting it from code narrows the rows and redraws); Python: `vb.table(h, filter=True)` then `m.table.filter = "x"` narrows `rows` (through a source with known rows), reading it back returns `"x"`.
- [ ] **Step 2: Coder, fail. Step 3: implement** (the filter field is a dependency of the node, as `selection(...)` does). **Step 4: Full suite. Step 5: commit** `feat(table): vb.table(...).filter() and Python filter=True`

### Task 5: Docs, gallery — delegated to Qwen

**Files:** `doc/widgets/data/table.md` (a "Filtering" section with a complete example, C++ and Python), `doc/integrations/python-reference.md` (Tables: `filter=` and the handle's `filter`), `examples/widget_gallery/` (its table gets `.filter()`).

- [ ] Write the docs in the pages' existing style (short sentences, a complete example); `sphinx-build doc /tmp/doc-out` locally must give no warnings. Commit `docs(table): filtering`. Claude builds the gallery on Coder and looks at it in the browser page.

### Task 6: Candide uses it — Claude, after a prism-gui release

- [ ] `vb.table(self.meson_options, filter=True)` in `_build_meson_panel`; Candide's `prism-gui` floor raised to the release; an app test sets `window.meson_options.filter` and checks the shown rows.
