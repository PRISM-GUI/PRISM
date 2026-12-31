# Table

A table shows rows and columns. The user sorts it, moves and resizes its columns,
selects rows and edits cells.

## From a list of structs

With reflection, a `core::List` of structs is a table: one column per member.

```cpp
struct Reading {
    core::Field<std::string> sensor{""};
    core::Field<double> value{0.0};
};

struct TableShowcase {
    core::List<Reading> readings;

    TableShowcase() {
        readings.push_back(Reading{.sensor = {"battery"}, .value = {3.7}});
        readings.push_back(Reading{.sensor = {"bus"}, .value = {12.1}});
        readings.push_back(Reading{.sensor = {"temp"}, .value = {41.2}});
    }

    void view(app::ViewBuilder& vb) {
        vb.table(readings).headers({"Sensor", "Value"}).sort(1, /*descending=*/true);
    }
};
```

<img src="../../screenshots/table.svg" alt="A table of three sensors sorted by value" width="320"/>

The cells take edits by themselves, each parsed into its member's type.
A `bool` member is a checkbox column; a scoped enum shows its names and is picked from a list of them.
A struct of vectors, one vector per column, works the same way.

## From your own source

Without reflection, or for data that is not in a list (a database, a file, values computed
from the row number), write a source. It is any type with four methods:

```cpp
struct Squares {
    std::size_t column_count() const { return 2; }
    std::size_t row_count() const { return 1000; }
    std::string_view header(std::size_t c) const { return c == 0 ? "n" : "n²"; }
    std::string cell_text(std::size_t r, std::size_t c) const {
        return std::to_string(c == 0 ? r : r * r);
    }
};

struct Maths {
    Squares squares;
    void view(app::ViewBuilder& vb) { vb.table(squares); }
};
```

The table asks only for the rows on screen. Add any of these methods for more:

| Method | Gives |
|---|---|
| `bool set_cell(row, col, std::string_view text)` | the cells take edits; return false to refuse the text (the editor stays open) |
| `bool editable(col)` | only these columns take edits |
| `std::optional<bool> cell_check(row, col)` | a checkbox in the cell; a click hands `set_cell` `"true"` or `"false"` |
| `std::shared_ptr<const render::Image> cell_image(row, col)` | an icon before the cell's text |
| `ui::CellGraph cell_graph(row, col)` | a history before the cell's text: lanes, a dot and labels, see [below](#a-history-in-a-column) |
| `int row_depth(row)`, `bool row_open(row)`, `void set_row_open(row, bool)` | an outline: child rows fold under their parent, see [below](#rows-that-fold) |
| `std::optional<Color> cell_fill(row, col)` | a colour behind the cell's text; with a low alpha it reads on a light and on a dark look |
| `std::string cell_tooltip(row, col)` | what the pointer resting on the cell says; empty: its text when it is cut |
| `std::vector<std::string> cell_choices(row, col)` | the values an editable cell takes; empty: free text |
| `float column_width(col)` | the column's width in pixels until its edge is dragged; the least width of the column that takes the rest; 0 leaves it to the table |
| `bool align_right(col)` | the column's text and title end at its right edge, so the digits of numbers line up |
| `std::vector<std::string> column_texts(col, first, count)` | the texts of `count` cells from row `first` in one call, when a call costs more than the text: the filter then reads each cell once, until the data changes, and a slice a frame: a long table fills in as it is read, without holding the window |
| `std::optional<std::vector<std::size_t>> sorted_rows(col, descending)` | every row, in the order of the column, when the source sorts faster than the table can read its texts, or by something else (a date); empty: the table sorts by the texts, as it always does while filtered |

A text too long for its cell ends in "…", and rests as a tooltip under the pointer.

### A history in a column

`cell_graph` draws what a log of commits needs: the lanes of the branches running from row to row, a dot for the row
and the names standing on it, before the cell's text. Each row says only what crosses it, so a log of 100,000 rows
costs what the rows on screen cost.

```cpp
ui::CellGraph cell_graph(std::size_t row, std::size_t col) const {
    if (col != 0) return {};
    using enum ui::LaneSpan;
    return {.dot = 0,
            .lines = {{0, 0, above, 0}, {0, 0, below, 0}, {0, 1, below, 1}},   // from lane, to lane, span, colour
            .labels = {{"main", 0}}};
}
```

`above` ends at the dot, `below` starts there, `through` crosses the row. A colour is any number: the theme's wire
colours in turn.

A `tone` (`ui::Tone::error`, `warning`, `added`...) gives the dot, a line or a label the theme's colour of a state
instead of a wire colour: a failed step stands out. `.pulse = true` makes a halo grow from the dot and fade, again and
again, for the step going on now; the table draws itself again about thirty times a second while one is on screen.

```cpp
return {.dot = 0, .tone = failed ? std::optional{ui::Tone::error} : std::nullopt, .pulse = row == running,
        .lines = {{0, 0, through, 0}}};
```

PRISM knows no reduced-motion setting yet: a pulsing dot moves whatever the system says.

### Rows that fold

With `row_depth`, the rows are an outline: a row deeper than the one above it is its child. The first column shows
an arrow on a row with children; a click on it, or Right and Left on the current row, call `set_row_open`, and the
rows under a closed one are left out in place. The source keeps what is open (`row_open`; without it, everything
is), and the rows are always all of them, in order: an agent's steps with their tool calls under each.

```cpp
struct Steps {
    std::vector<Step> steps;   // a step, then its tool calls at depth 1
    int row_depth(std::size_t r) const { return steps[r].depth; }
    bool row_open(std::size_t r) const { return steps[r].open; }
    void set_row_open(std::size_t r, bool open) { steps[r].open = open; }
    // column_count, row_count, cell_text, cell_graph...
};
```

A child's text is indented, its graph is not: the lanes run on through the child rows at the same place, so a source
draws them as for any other row. Filtered or sorted, the rows show flat, every one of them.

A cell with choices shows a small arrow. Editing it (double-click or F2, as for text) opens a list of its
values under the cell, the current one highlighted, instead of the text editor. The arrows move,
a letter jumps to the next value starting with it, Enter or a click picks one and hands it to
`set_cell`, and Escape closes the list without calling anything. The list is a popup: a press elsewhere, a
scroll, or a change of the rows closes it too, and it opens above the cell when there is no room below.

The [gallery's Data tab](https://prism-gui.github.io/PRISM/widget_gallery.html) is such a source:
10,000 rows computed from the row number, a checkbox column and a note column picked from a list.

## The handle

| Method | Does |
|---|---|
| `.headers({...})` | column titles that replace the source's |
| `.sort(column, descending = false)` | the starting sort; the user changes it by clicking a header |
| `.sort(field)` | a `Field<std::optional<SortSpec>>` that follows the user's sort, and sorts when set; empty: the source's order |
| `.on_activate(f)` | calls `f(row)`, a source row, when a row is opened: Enter, or a double-click on a cell that is not editable |
| `.on_cell_click(f)` | calls `f(cell)`, with its `row` and `column` in the source, on a plain click on a cell; the click also selects the row, and a box is flipped instead |
| `.reveal(field)` | setting the `Field<std::optional<std::size_t>>` to a source row selects it alone and scrolls to it, clearing a filter that hides it; the table then empties the field. Set before the table shows, it waits for it |
| `.stretch(column)` | this column takes the width the others leave; without it, all share the width equally |
| `.filter()` | a filter box above the header; with `.filter(text)`, the app's `Field<std::string>` holds it (see *Filtering*) |
| `.columns(field)` | a `Field<std::vector<std::size_t>>` of the columns shown, in order; empty: all |
| `.depends_on(a, b...)` | redraws and re-sorts when any of these fields change |
| `.selection(field)` | a `Field<std::vector<std::size_t>>` of the selected rows: the user's selection lands in it, and setting it selects rows; over a `List<T>`, a row inserted or removed moves them with their items |

With `.columns(field)`, the app hides a column by leaving it out of the vector, and saves the
user's order by saving the field. A header drag writes the new order into it.
There is no built-in menu to hide columns: the gallery builds one with a
[context menu](../popups/context-menu.md).

With `.selection(field)`, the app reads what the user selected and selects rows itself:

```cpp
struct Mail {
    std::string from;
    std::string subject;
};

struct Inbox {
    core::List<Mail> mails;
    core::Field<std::vector<std::size_t>> picked;
    core::Field<ui::Button> remove{{.text = "Delete"}};
    core::Wiring wire;

    Inbox() {
        wire.on(remove, [this](const ui::Button&) {
            auto rows = picked.get();
            for (auto r = rows.rbegin(); r != rows.rend(); ++r) mails.erase(*r);   // last first
            picked = std::vector<std::size_t>{};
        });
    }

    void view(app::ViewBuilder& vb) {
        vb.table(mails).selection(picked);
        vb.widget(remove);
    }
};
```

The rows are source rows (the order of your data, not the sorted order on screen), ascending.
When the app sets the field, keep it sorted too.
Rows inserted or removed in the `List` move the remembered indices with them, as a list's own
selection does, so the same items stay picked.

A table over a `List` hears its changes itself. A table over your own source does not know
when your data changes: list the fields it depends on with `.depends_on(...)`.

## Filtering

A filter box above the header narrows the rows: a row stays when every word typed appears in
some shown column, ignoring case. Sorting, selection and the keys work on the rows left.

```cpp
struct Sensor {
    core::Field<std::string> name{""};
    core::Field<double> value{0.0};
};

struct FilteredTable {
    core::List<Sensor> sensors;

    FilteredTable() {
        sensors.push_back(Sensor{.name = {"cpu"}, .value = {62.0}});
        sensors.push_back(Sensor{.name = {"mem"}, .value = {71.0}});
        sensors.push_back(Sensor{.name = {"disk"}, .value = {8.0}});
    }

    void view(app::ViewBuilder& vb) {
        vb.table(sensors).filter().headers({"Name", "Value"});
    }
};
```

The table keeps the box's text itself. With `.filter(text)`, the text lives in a
`Field<std::string>` the app owns: setting it from code narrows the rows too.

In Python, `vb.table(self.table, filter=True)` adds the box, and the handle's `filter`
holds the text:

```python
def view(self, vb):
    vb.table(self.table, filter=True)

# later, from the app:
self.table.filter = "cpu"
```

A Fuzzy button at the box's right, as wide as its label (Alt+Z in the box; a table too narrow to leave the box room to type shows no button) switches the filter to fuzzy: a word then matches
a cell that holds its letters in order, so "gw" keeps `get_widget` (see
[Fuzzy matching](../text/find.md#fuzzy-matching)). `.filter(fuzzy = true)` starts with it on;
`.fuzzy(Field<bool>&)` hands the flag to the app. In Python, `vb.table(h, filter=True, fuzzy=True)`,
and the handle's `filter_fuzzy` reads and sets it.

Ctrl+F in the table goes to the box. Escape clears it; a second Escape leaves it. Down or Enter
goes to the first row shown. An "x" at the right of the box clears it too. A selected row the
filter hides stays selected; the current row moves to the first row shown.

## Using it

- Click a header to sort by that column; click again to reverse. Numbers sort by value.
- Drag a header to move its column; drag a header's edge to resize the column.
- Click selects a row, Ctrl+click adds one, Shift+click selects a range;
  Shift with Up or Down extends it; Ctrl+A selects all.
- Up, Down, Home, End, Page Up and Page Down move the current row.
- Double-click a cell, or press F2 on a row, to edit. Enter keeps the text, Escape drops it,
  Tab goes on to the next editable cell.
- A wide table scrolls sideways.

## See also

- [List](list.md): one column, any widget per row.
- [Tree](tree.md): nested data.
