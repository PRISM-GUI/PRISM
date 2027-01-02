# Python reference

Every public name in the `prism` module, grouped by job. Each entry says what it is, gives a short
example and names the C++ type underneath. Read [Python](python.md) first for the ideas.

Thread rules in one place:

- **Any thread** may assign `.value`, call `observe`, `send`, `push` and the other mutations: they
  are posted to the logic thread.
- **Reads** (`.value`, `size()`, `rows()`...) ask the logic thread and wait for the answer.
- **Callbacks** (observers, `on_change` methods, derived functions, `on_choice`) run on the logic
  thread.

## The model

### prism.Model

The base class of every model. Fields are class attributes; each instance gets its own:

```python
class Counter(prism.Model):
    count = prism.field(0)

    def view(self, vb):          # optional: without it, fields are stacked in order
        vb.widget(self.count)
```

A class attribute annotated with `typing.Annotated[int | float | str | bool, ...]` and a plain
default becomes a field with that validation (needs pydantic):

```python
class Settings(prism.Model):
    gain: Annotated[int, PField(ge=0, le=100)] = 50
```

### Handles

`m.count` is a *handle*. Every value handle has:

| Member | What it does |
|---|---|
| `.value` | Read or assign the value. |
| `get()`, `set(v)` | The same as reading and assigning `.value`. |
| `observe(callback)` | `callback(value)` runs on each change. Returns a `Connection`. |
| `add(n)` | Plain number fields: adds `n` on the logic thread. Safe from many threads. |

`prism.Connection.disconnect()` ends an observer early. A `Connection` is also a context manager:
the observer ends with the `with` block. Otherwise it lives as long as the handle or its model.

## Plain values

| Function | C++ | `.value` | Shown as |
|---|---|---|---|
| `field(default, validator=None, *, tooltip=None)` | `Field<int>`, `Field<double>`, `Field<std::string>`, `Field<bool>` | the value | An input: a spin box for a number, a text field, a checkbox. |
| `shared(default, validator=None, *, tooltip=None)` | `Shared<T>` | the latest value | Its text. |
| `channel(type_hint=0)` | `Channel<T>` | (none: `send(v)`) | Nothing. |
| `derived(fn, *deps, type_hint=None, tooltip=None)` | `Derived<T>` | the computed value, read-only | Its text. |
| `list_field(default=None, toned=False)` | `List<T>` | (see below) | A list, with `vb.list`. |

```python
class Board(prism.Model):
    total = prism.field(0)
    latest = prism.shared(0.0)       # any thread; only the newest value is kept
    events = prism.channel("")       # any thread; every value, in order
    double = prism.derived(lambda self: self.total.value * 2)
    names = prism.list_field(["ada"])
```

- `shared`: writes apply at once, from any thread. If they come faster than the screen, the ones
  in between are dropped.
- `channel`: `m.events.send(v)` from any thread; `m.events.observe(cb)` gets every value, in
  order. `type_hint` sets the element type: `0`, `0.0`, `""` or `False`.
- `derived`: with no `deps` it follows the fields the function reads. `derived(fn, "a", "b")` or
  `derived(fn, a, b)` lists them instead. `type_hint` gives the type when the first value cannot
  tell (`type_hint=0.0`). Used as `@prism.derived("a")` on a method, the method computes it.
- `list_field`: elements are all `int`, all `float` or all `str`, or all `(text, tone)` tuples,
  a log whose rows are drawn in a colour (`toned=True` makes an empty one). The tone is
  `"normal"`, `"muted"`, `"error"`, `"warning"` or `"info"`; any other name raises `ValueError`.

List handle:

| Member | What it does |
|---|---|
| `push(v)`, `erase(i)`, `set(i, v)`, `replace_all(values)` | Each is one atomic change, from any thread. |
| `move(from, to)` | Puts the item at `from` at index `to`, shifting the others; the tab drag calls it. |
| `size()`, `get(i)`, `to_list()` | Reads. A toned list gives `(text, tone)` tuples, and `push`, `set` and `replace_all` take them. |
| `observe_insert(cb)` | `cb(index, value)` on each insert. |
| `observe_remove(cb)` | `cb(index)` on each removal. |
| `observe_update(cb)` | `cb(index, value)` on each change of a row. |
| `selected` | The selected row, or `None` (with `vb.list(h, selectable=True)`). Assignable. |
| `observe_selected(cb)` | `cb(row)` when the selection changes. |
| `observe_click(cb)` | `cb(row)` at each left click on a row, also on the one already selected. Keys do not call it. |

## Input widgets

Each takes `tooltip="..."` as a keyword. `model.set_tooltip(handle, text)` gives another one. Either may also be a str
field, or a callable returning a str (or `None` for none): it is read each time the pointer comes to rest on the
widget, so a button each row of `vb.each` builds can say which row it acts on:

```python
def stop(self, name):
    return self.new_field(prism.button("Stop", tooltip=lambda: f"Stop {name}'s agent"), f"stop_{name}")
```

| Function | C++ | `.value` |
|---|---|---|
| `slider(default, min=0.0, max=1.0, validator=None, *, orientation="horizontal", step=0.0, label="", unit="")` | `Field<Slider<double>>` | the number |
| `checkbox(default, label=None, validator=None)` | `Field<Checkbox>` | `True` or `False` |
| `radio(default, options, validator=None)` | `Field<RadioGroup>` | the chosen option |
| `choice(options, default=None, placeholder="")` | `Field<Choice>` | the chosen option, or `None` |
| `combobox(default="", options=(), placeholder="", validator=None)` | `Field<ComboBox>` | the text, typed or picked |
| `spinbox(default, min=0, max=100, step=1, validator=None)` | `Field<SpinBox<int64_t>>` or `<double>` | the number, kept in range |
| `text_field(default="", placeholder="", password=False, max_length=0)` | `Field<TextField<>>`, or `Field<Password<>>` with `password=True` | the text |
| `text_area(default="", rows=6, read_only=False, placeholder="", *, max_rows=0, mono=None)` | `Field<TextArea<>>` | the text; with `max_rows` it grows with it |
| `button(text, icon=None, *, shortcut="", checked=None, primary=True)` | `Field<Button>` | the click count |
| `link(text, url="")` | `Field<Link>` | the click count |
| `chip(text, thumbnail=None, closable=True)` | `Field<Chip>` | the click count; `on_close(cb)` hears its x (`cb(n)`, n the presses so far), `.closes` counts them; `.text` and `.closable` may be set, `set_thumbnail()` takes a path, bytes or None. |
| `command_link(text, note="", icon=None, keys="")` | `Field<CommandLink>` | the click count; `.text`, `.note` and `.keys` may be set, the icon with `set_icon(icon)` |
| `color(value="#000000")` | `Field<Color>` | `"#RRGGBB"` |
| `date(value)` | `Field<year_month_day>` | `"YYYY-MM-DD"` |
| `time_of_day(value="00:00")` | `Field<TimeOfDay>` | `"HH:MM"` |

```python
class Form(prism.Model):
    volume = prism.slider(60, min=0, max=100, step=1, label="Volume", unit="%")
    notify = prism.checkbox(True, label="Notify me")
    size = prism.radio("M", options=["S", "M", "L"])
    port = prism.choice(["COM1", "COM3"], placeholder="Port")
    name = prism.text_field("ada", placeholder="Name")
    secret = prism.text_field(placeholder="Password", password=True)
    city = prism.combobox("", options=["Paris", "Lyon"], placeholder="City")
    copies = prism.spinbox(1, min=1, max=99)
    notes = prism.text_area("", rows=4, placeholder="Notes")
    save = prism.button("Save", shortcut="Ctrl+S")
    bold = prism.button("Bold", checked=False)       # a toggle
    docs = prism.link("Documentation", url="https://prism-gui.readthedocs.io")
    accent = prism.color("#3366cc")
    due = prism.date("2026-12-01")
    alarm = prism.time_of_day("07:30")
```

Extra members:

| Handle | Member | Meaning |
|---|---|---|
| slider | `range` | `(min, max)`; assign a tuple to change it. |
| slider | `label`, `unit`, `step` | Read-only. |
| choice, combobox | `options` | The list; assignable. A choice no longer listed becomes `None`. |
| text_field, text_area | `on_submit(cb)` | `cb(text)` when Enter is pressed in the field; in a text area, Shift+Enter then starts a new line. |
| text_field, text_area | `on_paste_image(cb)` | `cb(mime, data)` when a picture is pasted: `data` is the bytes of an image file, `mime` its kind (`"image/png"`). |
| text_field, text_area | `on_files_dropped(cb)` | `cb(paths)` when files are dropped on the field from outside the app: its text is left alone, the app attaches them, say. `prism.on_file_drop` still hears every drop on the window. |
| text_field, text_area | `on_paste_files(cb)` | `cb(paths)` when files copied in a file manager are pasted with Cmd/Ctrl+V: the text is left alone. Without it, the clipboard's text is pasted. |
| text_field, text_area | `simulate_drop(paths)` | Drops files on the field's widget as if from a file manager, for a test: `on_files_dropped` hears it. `prism._set_clipboard_files(paths, text="")` puts copied files on the test clipboard. |
| chip | `close()` | Presses its x, for a test: `on_close` hears it. Does nothing to a chip that is not `closable`. |
| text_field, text_area | `on_key(cb)` | `cb("Up" / "Down" / "PageUp" / "PageDown") -> bool`: `True` means the field leaves the key alone, so a list can drive it. |
| text_field, text_area, password | `focus()` | Puts the keyboard in the field, a one-line field's text selected; when its panel is not shown yet, as soon as it is. |
| text_field | `keep_history(entries=[])` | Up and Down walk the lines entered before, and Enter adds the line; `entries` are lines from before, oldest first. Returns a `Connection`, which ends the arrows and Enter alike. |
| text_field | `on_caret(cb)` | `cb(text, caret)` after each edit or caret move of the user's, just before `.value` takes the text: a completion learns which word is being typed. |
| text_field | `set_text(text, caret)` | Sets `.value` with the caret at an index in it; setting `.value` alone puts it at the end. |
| button | `checked` | A toggle's state, or `None` for a plain button. Assignable. |
| button | `text` | The label; assigning it changes what is drawn. |
| button | `primary`, `has_icon` | Read-only. `primary`: the filled main button, `False` the quieter one. |
| link | `url` | Assignable. |

Notes:

- A slider accepts a `.value` outside its range; only a drag clamps.
- `radio`, `choice`, `color`, `date`, `time_of_day` raise `ValueError` for a value they cannot
  hold.
- A button's or link's `observe` runs on each click. A `shortcut` presses the button from
  anywhere in the window. `icon` is an image file (PNG, JPEG, SVG).

## Display widgets

| Function | C++ | `.value` |
|---|---|---|
| `label(text="", heading=False, *, wrap=False)` | `Field<Label<>>` | the text |
| `progress(default=0.0, min=0.0, max=1.0, label="", validator=None, *, busy=False)` | `Field<ProgressBar>` | the progress |
| `picture(path=None, *, width=None, height=None, description="")` | `Field<Picture>` | |

```python
class Status(prism.Model):
    title = prism.label("Export", heading=True)
    bar = prism.progress(0.0, label="Exporting")
    logo = prism.picture("logo.svg", width=64, height=64, description="The logo")
```

- `progress.busy = True` shows a moving segment when the length is unknown.
- `picture.load(path)` shows another file; `description` is read by assistive tech; `has_image` says whether there is one.

## Containers and popups

| Function | Placed with | `.value` |
|---|---|---|
| `tabs(selected=0)` | `vb.tabs(h, [(title, fn), ...])` | the selected page's index. `.marks` is a dict, by tab title, of the tone of a dot before it (`"info"`, `"warning"`, `"added"`, `"error"`, `"muted"`, the tones of a tree's icons); `.mark(title, tone)` sets one, `None` takes it off; for `vb.document_tabs` too |
| `floating_bar(shown=True)` | `vb.with_bar(h, fn, over)` | whether it shows. The user drags it by its grip; `.place` is `(across, down)`, 0 to 1 each. |
| `expander(title, open=False)` | `vb.section(h, fn)` | `True` while open |
| `popup(modal=True, width=320)` | `vb.popup(h, fn)` | whether it is open (also `.open`). A `label(..., wrap=True)` in it wraps at `width` |
| `dialog(title, message="", buttons=("OK",))` | `vb.dialog(h, content=None)` | whether it is open (also `.open`) |
| `menu(title, items)` | `vb.widget(h)` (menus side by side make a menu bar) | the number of choices |
| `context_menu(items)` | `vb.context_menu(h)` | the number of choices |
| `dock_layout(default)` | `vb.dock(h, [(name, title, fn), ...])`, or `(name, title, fn, icon)` with a glyph for the side bars | the layout, as nested dicts |

Each `fn` receives the `ViewBuilder` and places the page's widgets.
A dock's `tab_menu=fn(name)` gives the app's items for a tab's right-click menu (strings, `"-"` a
separator), after its Close and Close others; `on_tab_menu=fn(name, item)` hears the pick.

```python
class App(prism.Model):
    pages = prism.tabs()
    more = prism.expander("Advanced")
    confirm = prism.dialog("Delete?", "This cannot be undone.", buttons=("Delete", "Cancel"))
    file_menu = prism.menu("&File", ["Open", {"text": "&Save", "shortcut": "Ctrl+S"}, "-", "Quit"])
    level = prism.slider(0.5)

    def view(self, vb):
        vb.widget(self.file_menu)
        vb.tabs(self.pages, [
            ("Main", lambda vb: vb.widget(self.level)),
            ("About", lambda vb: None),
        ])
        vb.section(self.more, lambda vb: vb.widget(self.level))
        vb.dialog(self.confirm)

m = App()
m.file_menu.on_choice(lambda label: print("chose", label))
m.confirm.on_choice(lambda button: print("answer", button))
```

Menu items: a string, `"-"` for a separator, or a dict
`{"text": "&Save", "shortcut": "Ctrl+S", "enabled": True, "checked": None, "icon": "save.svg",
"items": [...]}` (`items` opens a submenu). `&` before a letter makes Alt plus that letter open
it. A shortcut is modifiers (`Ctrl`, `Shift`, `Alt`; `Cmd` is Ctrl) then one key: a letter, a digit,
a punctuation character (`"Ctrl+."`), `F1` to `F12` or a named key (`Enter`, `PgDown`, `Left`...).

A context menu replaces and answers its items:
`handle.items = [...]` replaces them (same format as `prism.context_menu`).
`handle.on_open(cb)` answers them just before each open: `cb()` returns a list, or `None` to keep
the current ones; it runs on the logic thread after the row under the pointer has been selected, so
the items fit what was right-clicked.

Menu: `set_enabled(label, on)` greys an item out or back, `checked(label)` is its check mark.
Dialog: set `.open = True` to ask. `on_choice(cb)` gets the button's text; `.chosen` is the last
answer, `None` after Escape.

Dock layouts are built from:

| Function | What it makes |
|---|---|
| `dock_group(*panels, active=0)` | Panels, by name, as tabs; `active` shown. |
| `dock_split(*parts, vertical=False, sizes=None)` | Groups or splits side by side, or stacked if `vertical`. |
| `dock_layout(default)` | The field holding the layout. `.floating` lists the panels in windows of their own; `.closed` the panels kept out of the dock (closed by the user, or hidden by the app: take one out of `.value` and list it here, and the dock leaves it out until it is no longer listed); `.auto_hidden` the panels on the side bars, as dicts `{"name", "side": "left"\|"right"\|"top"\|"bottom", "size", "mates", "beside"}` (all but the name may be left out); `.auto_open` the one shown over the dock, or `""`; `.shown` the panels in sight, and `.observe_shown(cb)` calls `cb(names)` when they change, to fill a panel only once it is looked at; `.news` the panels with something not seen yet, a dot on their tab until they are shown (`.add_news(name, says="")` adds one, unless it is shown now; `says`: what the pointer resting on the tab reads until then, kept in `.news_says`); `.busy` the panels where something is at work (a build): a ring turns on their tab or side bar icon until you take it off; `.marked` the panels with a dot until you take it off (files not saved); `.set_tooltip(name, text)` what it reads otherwise, on the tab or the side bar's icon (`""` gives back the tooltip of the dock; `.tooltips` lists them); `.set_tab(name, title="", icon="", tone="normal")` the tab's title instead of the panel's, a glyph before it and the icon's colour (the title's without one), changed without building the panel again (`.tabs` lists them, `{name: (title, icon, tone)}`); `.places` where the floating panels' cards sit once moved, as dicts `{"name", "x", "y", "width", "height"}` (all but the name may be left out), so an app can save and restore them. |

```python
layout = prism.dock_layout(prism.dock_split(prism.dock_group("files"),
                                            prism.dock_group("editor", "log"), sizes=[0.3, 0.7]))
```

### A chooser

`prism.Chooser()` is a popup to choose one thing by typing a part of its name (a file to open, a
command to run). Place it with `vb.chooser(chooser)`.

```python
class App(prism.Model):
    commands = prism.button("Commands")
    heard = prism.list_field([])

    def __init__(self):
        super().__init__()
        self.chooser = prism.Chooser()
        self.commands.observe(lambda clicks: self.chooser.open(self.rows(), title="What to do"))

    def rows(self):
        return [("Build", lambda: self.heard.push("building")),
                ("Run tests", lambda: self.heard.push("testing"))]

    def view(self, vb):
        vb.vstack(lambda: (vb.widget(self.commands), vb.list(self.heard), vb.chooser(self.chooser)))
```

| Call | What it does |
|---|---|
| `open(rows, title="")` | Asks among the rows, `(text, fn)` pairs, in their order until something is typed; `fn` of the row taken runs on the logic thread. |
| `open(find, title="")` | `find(typed)` gives the rows each time the text changes, in the order it chooses. |
| `close()` | Closes it, with nothing chosen. |
| `is_open` | Whether it is asking. |

Typing narrows the rows to those holding its letters in order, best first; Enter or a click takes
the one highlighted, Escape none. A row may call `open` again, to ask a second question. The rows'
functions are let go once it closes. Any thread: writes are posted to the logic
thread, reads wait for it.

## Data widgets

### Tables

`table_field(source)` shows any object with these methods:

```python
class People(prism.TableSource):
    rows = [["ada", "36"], ["alan", "41"]]
    def column_count(self): return 2
    def row_count(self): return len(self.rows)
    def cell_text(self, row, col): return self.rows[row][col]
    def header(self, col): return ["Name", "Age"][col]          # optional
    def set_cell(self, row, col, text):                         # optional: makes cells editable
        self.rows[row][col] = text

class App(prism.Model):
    table = prism.table_field(People())
    def view(self, vb):
        vb.table(self.table, sort_column=0)
```

| Source method | Meaning |
|---|---|
| `column_count()`, `row_count()`, `cell_text(row, col)` | Required. |
| `header(col)` | The column's title. |
| `align_right(col)` | `True` for a column of numbers: its text ends at its right edge. |
| `column_width(col)` | The column's width in points, until its edge is dragged. |
| `set_cell(row, col, text)` | Edits are allowed (double-click or F2). Return `False` to refuse the text. |
| `editable(col)` | Limits editing to some columns. |
| `cell_check(row, col)` | A checkbox in that cell: `True`, `False`, or `None` for none. |
| `cell_image(row, col)` | An icon's file path, or `None`. |
| `cell_graph(row, col)` | A history before the text, or `None`: `{"dot": 0, "color": 0, "hollow": False, "lines": [(0, 1, "below", 1)], "labels": [("main", 0)]}`. A line goes from a lane to a lane; its span is `"through"`, `"above"` (to the dot) or `"below"` (from it). A `"tone"` (`"error"`, `"warning"`, `"info"`, `"added"`, `"modified"`, `"deleted"`, `"muted"`) colours the dot instead of `"color"`, and a line `(from, to, span, color, tone)` or a label `(text, color, tone)`; `"pulse": True` makes a halo grow from the dot and fade, again and again (the step going on now). |
| `row_depth(row)` | The rows are an outline: a row deeper than the one above it is its child. The first column shows an arrow on a row with children, and closed rows leave theirs out, in place; a graph's lanes stay where they are, only the text is indented. |
| `row_open(row)`, `set_row_open(row, open)` | Whether a row's children show (without `row_open`: all are), and what a click on its arrow, Right or Left calls; the source keeps it. Filtered or sorted, the rows show flat. |
| `cell_fill(row, col)` | A colour behind the text, `"#RRGGBB"` or `"#RRGGBBAA"`, or `None`. |
| `cell_tooltip(row, col)` | What the pointer resting on the cell says; `None` or `""`: its text when it is cut. |
| `sorted_rows(col, descending)` | Every row number, in the order of the column, when the source sorts faster than the table can read its texts, or by something else (a date); `None`: the table sorts by the texts, as it always does while filtered. |
| `cell_choices(row, col)` | The values an editable cell takes, as a list of `str`, or `None` for free text. Editing the cell (double-click or F2) opens a drop-down of them; picking one calls `set_cell`. Asked when an edit starts, and once per cell for the arrow until the data changes (`refresh()`). |

Handle: `refresh()` after the data changed; `columns` lists the columns shown, by index, in order
(`[]`: all); `filter` (a str) reads and sets the filter box's text; `selection` reads and sets the
selected rows, as the source numbers them, and `observe_selection(cb)` calls `cb(rows)` when they
change; `observe_activate(cb)` calls `cb(row)` when a row is opened (a double-click, Enter), and
`observe_cell_click(cb)` calls `cb(row, column)` on a plain click on a cell; `reveal(row)` selects a row alone and scrolls to it, clearing the filter when it hides it.
`vb.table(h,
sort_column=None, descending=False, filter=False)` places it; `filter=True` shows a box above the header that
filters the rows.

### Trees

`tree_field(source)` shows a tree: a nested `dict`, or any object with these methods (`prism.TreeSource` names them, for a type checker).
Ids are any integers the source chooses:

| Source method | Meaning |
|---|---|
| `root_count()`, `root_at(i)` | The top-level nodes. |
| `child_count(id)`, `child_at(id, i)` | A node's children. |
| `label(id)`, `has_children(id)` | Its text, and whether it unfolds. |
| `attributes(id)` | A dict shown in the detail pane. Optional. |
| `icon(id)` | A glyph, or `None`. Optional. |
| `note(id)` | A few dimmed words after the label, or `None`. Optional. |
| `parent(id)` | The node above, `None` for a root. Optional: `reveal` and `expand` need it in a tree of more than 4096 nodes. |
| `tone(id)` | The icon's colour: `"info"`, `"warning"`, `"error"`, `"added"`, `"modified"`, `"deleted"`, `"muted"`, or `None`. Optional. |
| `label_tone(id)`, `bold(id)` | The label's colour (the same names; `None`: the text's), and `True` for a bold label. Optional. |
| `drag(id)` | What the row carries when dragged out of the tree, any Python object (`None`: nothing): `vb.widget(h, drop=..., accepts=type)` takes it. A row of a selection drags only itself; return the selection's paths to carry them all. Optional. |
| `checked(id)`, `set_checked(id, on)` | A checkbox per node (`None`: none). Optional. |
| `partly_checked(id)` | `True` puts a dash in the box of a node that is not ticked: some of what is under it is. Optional. |
| `rename(id, name)` | F2 renames; return `False` to refuse. Optional. |
| `actions(id)` | Small buttons after the row's words, shown while hovered (`None`: none). Optional. |
| `run_action(id, index)` | What a click on the row's i-th button does. Optional. |

Handle: `refresh()`, `selected` (an id or `None`; assignable), `selection` (every selected id),
`observe_selection(cb)`, `observe_activate(cb)` (`cb(id)` when a row is activated: a double
click or Enter; a single click only selects; rows open with their arrow, a double click or Right),
`expand(id)` (opens the node and its ancestors, asking the source for the children as the arrow does; a leaf only gets its ancestors opened, an unknown id does nothing; it does not
scroll, nor does setting `selected`; the source's `child_count` runs on every refresh, so cache what it
fetches), `reveal(id)` (opens the nodes above it, clears a filter that hides it, selects it alone and
scrolls it into view: "show in files"), `collapse(id)`, `is_expanded(id)` (open nodes survive `refresh()`; `expand`, `reveal` and `collapse`
run on any thread, `is_expanded` is a dispatched read), `rows()` (the visible rows as
`TreeRow(label, depth, has_children, expanded, selected)`). `prism.TreeHandle(source)` is a
standalone tree, for tests. To open the node the app cares about: `tree.expand(thread_id)`, then
`tree.selected = frame_id`. To open many: `expand_all(ids)`, which reads the rows again once.

### Diagrams

A read-only board of cards and links, such as a call graph. `prism.Diagram()` is a standalone
handle; show it with `vb.diagram(d)`, which keeps it alive (`height=300` in a scroll area, where there is no space to fill).

```python
d = prism.Diagram()
main = d.add(title="main", subtitle="app.py:3", family="function")
parse = d.add(title="parse", subtitle="app.py:12", family="function")
d.link(main, parse)                 # main calls parse
d.tidy(pinned={main: 0})            # layers the cards; callers of main land to its left
d.on_click(lambda card_id: print(card_id))
d.on_activate(lambda card_id: print("open", card_id))   # double click, or Enter

class Calls(prism.Model):
    def view(self, vb):
        vb.diagram(d)
```

`add(title, subtitle, family, at, tooltip, lines, group, emphasis, shape)` returns an int id (without `at` cards start stacked at (0, 0): call `tidy()`); `link(from_, to)`, `clear()`, `cards()`,
`position(id)` (`(x, y)`, `IndexError` for an unknown id), `tidy(pinned={})` and `fit()`.
`png(max_side=1600)` returns the whole diagram as a PNG file's bytes, drawn without a window, for a
report or an agent. It uses the diagram's own zoom and pan: draw a diagram that no window shows. `svg()` gives the same as SVG text.
`connect(from_, to, label="", style="solid", head="arrow", emphasis="normal", both_ways=False, from_group=0, to_group=0)` returns a link id
and, unlike `link()`, makes another link when the pair repeats; `links_between(from_, to)` lists
the ids (those of `link()` too). `style` is `"solid"`, `"dashed"` or `"thick"`; `head` is
`"arrow"`, `"triangle"`, `"diamond"`, `"open_diamond"` or `"none"` (uses, extends, owns, has), `"open"` or `"cross"` (a message nobody waits for, one that is lost);
`both_ways=True` puts a head at each end; `from_group` and `to_group` make the link leave, or enter, the frame of the group that holds the card;
`emphasis` is `"normal"`, `"flagged"` or `"muted"`, also in `add()`, `set_card_emphasis(card, e)`
and `set_link_emphasis(link, e)`. An unknown string raises `ValueError` naming the allowed ones.
`add_group(title, parent=0, direction=None)` returns a group id; cards added with `group=id` are framed
together, and groups nest; a `direction` is the way that group alone runs. `connect(..., span=2)` puts the
target two ranks further, and `style="hidden"` makes a link that only `tidy()` sees. `set_direction("left_to_right" | "top_to_bottom")` sets the way
`tidy()` lays the cards out. `set_dependencies(True)` is for a map of what uses what: `tidy()`
puts what everything uses last, implied links are faint, those that close a circle are in the error colour.
`set_legend(links, families)` says what the colours mean, in the board's corner and in pictures: `[("flagged", "not found")]`,
`[("class", "classes")]`; only what the diagram shows is listed. `on_link_click(callback)` calls `callback(link_id)` when a link
or its label is clicked, and `selected_link()` returns that id (`None` when none). `selected_card()`
returns the id of the card last clicked (`None` when none); a click on the background clears both. `select(card_id)` selects one
from the program.

`set_sequence()` makes it a [sequence diagram](../widgets/data/diagram.md#sequence-diagrams): the cards are its heads
and each `connect()` a message, in order. `note(text, from_, to=None, side="over")`, `open_frame(title)`,
`section(title)` and `close_frame()` go between the messages.

```python
a = d.add(title="Shape", lines=["area(): float"], group=d.add_group("geometry"))
b = d.add(title="Circle")
d.connect(b, a, label="extends", head="triangle", style="dashed")
d.set_direction("top_to_bottom")
d.on_link_click(lambda link_id: print("link", link_id))
```

A family's colour is set by name with `prism.set_family_color(name, dark, light=None)` (`"#RRGGBB"`;
`light` defaults to `dark`; `ValueError` if malformed). It is global, like the C++
`ui::set_family_color`, and a family never set keeps the default grey. A link
with an unknown id is ignored. Every call works from any thread: writes are posted to the logic
thread, reads wait for it. Callbacks run on the logic thread with the GIL; an exception goes to
`prism.on_error`. They live as long as the board does, so `d` may go out of scope after
`vb.diagram(d)`; a callback may `clear()` and rebuild the diagram, or set another callback.

### A picture to look at closely

`prism.image_view()` makes the field; place it with `vb.canvas(self.picture)`. The wheel zooms where the pointer is, a
drag moves the picture, a double click goes from all of it to its real size and back.

| Member | What it does |
|---|---|
| `set_image(data)` | Shows the bytes of an image file, or nothing with `None`. Another picture of the same size keeps the zoom. |
| `set_spots(spots)` | Places that one can click, each `(x, y, width, height, tip)` in the picture's pixels: outlined under the pointer, where the tip is said. Another picture has none until it is given its own. |
| `show_spot(index)` | Outlines one of them until another is given, or `None`, and brings it to the middle when the picture is larger than the view. |
| `observe_spot_click(cb)` | `cb(index)` when one is clicked. Where two lie over each other, the last one is meant. |
| `zoom` | How large a pixel of the picture is drawn; `None`: all of it is shown. Read it or set it. |
| `size` | `(width, height)` of the picture, or `None`. |

### The pages of a document

`prism.page_view()` makes the field; place it with `vb.canvas(self.pages)`. It shows the pages of a PDF or of a scanned book one
under another. It knows only their sizes, and asks for the pictures of those in sight.

```python
class Reader(prism.Model):
    pages = prism.page_view()

    def __init__(self, book):
        self.kept = self.pages.on_wanted(lambda pages, scale: worker.submit(self.draw, book, pages, scale))
        self.pages.show(book.sizes)

    def draw(self, book, pages, scale):   # on a thread of yours
        for page in pages:
            rgba, width, height = book.draw(page, 2 * scale)
            self.pages.set_picture(page, rgba, width, height, scale)

    def view(self, vb):
        vb.canvas(self.pages)
```

| Member | What it does |
|---|---|
| `show(sizes)` | The `(width, height)` of each page, in any unit. The place and the zoom are kept: for another document, call `go_to(0)` too. |
| `on_wanted(cb)` | `cb(pages, scale)`: the pages that lack a picture for how large they are drawn. Each call takes the place of the one before. |
| `set_picture(page, rgba, width, height, scale)` | What a page looks like, from any thread. `scale` is the one that was asked for. |
| `set_text(page, letters)`, `selection`, `clear_selection()` | `(x, y, width, height, text)` for each letter of a page: the user can then select and copy its text. Give it with the picture. |
| `go_to(page, y=0)`, `page`, `on_page(cb)` | The page that is read. |
| `on_click(cb)` | `cb(page, x, y, ctrl)`, in the page's units. |
| `set_marks(page, boxes)`, `clear_marks()` | Lights places of a page: what was looked for. |
| `zoom` | How large a unit of the pages is drawn; `None`: they take the width there is. |

### Plots

```python
class Scope(prism.Model):
    plot = prism.plot_field()
    def view(self, vb):
        vb.canvas(self.plot)

m = Scope()
m.plot.replace_series([0, 1, 2, 3], [0, 1, 4, 9], color="#33cc66")
m.plot.set_labels(x="time (s)", y="value")
```

| Member | What it does |
|---|---|
| `add_series(xs, ys, color="", thickness=2.0, fill=False, name="")` | Adds a series. `color` is `"#rrggbb"`. A series with a `name` is in the plot's legend. `xs` and `ys` are lists or numpy arrays of one length, else `ValueError`. |
| `replace_series(xs, ys)` or `replace_series([(xs, ys, color, name), ...])` | Replaces every series in one step. `color` and `name` may be left out. |
| `clear_series()` | Removes them all. |
| `set_labels(x=None, y=None)`, `x_label`, `y_label` | The axes' titles. |
| `set_date_axis(on=True)` | The x are seconds since 1970 (UTC): round dates and times on the axis, and in full at the pointer and the cursors. |
| `set_log10_axes(x=False, y=False)` | The x, the y, you give are base 10 logarithms (`numpy.log10(values)`): the axis writes the values they stand for, as powers of ten. |
| `reset_view()` | Fits the view to the data. |
| `series_count()`, `series_len(i)` | Reads. |
| `notify()` | Redraw after changing series in place. |
| `set_point_tips(xs, texts)`, `observe_point_click(cb)` | Names a chart's points: the pointer shows the nearest one's text, and a click calls `cb(index)`. |

A plot also shows one graph at a time, next to its series. Each call replaces the graph before it:

| Member | What it shows | A click gives |
|---|---|---|
| `set_flame_graph(stacks, *, unit="", roots="top", row_height=20)` | Where time or memory went. `stacks` is folded text (`"main;load;read 12"` a line), `{("main", "load"): 12}` or a list of `(frames, weight)`. | `FrameHit`: `name`, `path`, `total`, `own`, `share` |
| `set_timeline(tracks, *, unit="s", row_height=20)` | `{"main": [(start, end, label), ...], ...}`, or a list of `(name, intervals)`. | `IntervalHit`: `track`, `track_index`, `index`, `start`, `end`, `label` |
| `set_spans(starts, ends, *, lanes=None, labels=None, lane_names=None, colors=None, tips=None, unit="s", row_height=20)` | Rectangles in rows you choose, each with a colour and a tooltip of its own if you give them. | `SpanHit`: `index`, `start`, `end`, `lane`, `label` |
| `set_bars(names, values, *, colors=None, horizontal=False, unit="")` | A bar for each name. The tooltip gives the whole name. `horizontal=True` makes a list to scroll, for long names. | `BarHit`: `index`, `name`, `value` |
| `set_histogram(samples, *, bins=None, range=None, unit="")` | How many samples fall in each interval. | `BarHit`, with `start` and `end` |
| `set_grid(values, *, rows=None, columns=None, colors="viridis", scale="linear", range=None, reduce="max", waterfall=False, unit="")` | `values[row][column]` as colours: a spectrogram, a heat map. `scale="log10"` colours by the logarithm and writes powers of ten; `"log"` writes dB, `"db"` for values that are dB already. | `CellHit`: `row`, `column`, `value`, `x`, `y` |
| `set_waves(waves, *, end=None, tick=None, row_height=20, gap=2)` | Digital signals, one a row, `gap` pixels apart (taken from the rows): `[(name, times, values)]`. `values` is a `str` for a bit, a letter a change (`"01xz"`), or a list of texts for a bus. A signal is also a `dict` with more: see [Plot](../widgets/graphics/plot.md). `end`: until when the last values hold. `tick`: seconds in a unit of the times. | `WaveHit`: `index`, `name`, `value`, `time`, `start`, `end` |
| `clear_graph()` | Nothing; the series stay. | |

| Member | What it does |
|---|---|
| `x_range`, `observe_x_range(cb)` | The x shown now, `(low, high)`; set it to zoom there, `None` to show everything. `cb(low, high)` when it changes, by the user or the app. |
| `y_range` | The y shown now, `(low, high)`, as `x_range`. The rows of `set_spans()` go down from 0: row 2 is from -3 to -2. |
| `link(*others)` | These plots, one below the other, show the same x with the same margins: a zoom of one is a zoom of all. `link()` alone takes the plot out. |
| `cursors`, `observe_cursors(cb)` | The two cursors of a waves graph, `(first, second)`, each a time or `None`; `cb(first, second)` when one moves. |
| `picked_row`, `observe_picked_row(callback)` | The row last clicked in a waves graph, or `None`; set it to pick another. |
| `observe_row_name_click(callback)`, `observe_row_moved(callback)` | In a waves graph, a click on a name, `callback(row)`, and a name dragged elsewhere, `callback(row, to)`: show the rows in their new order. |
| `pointer` | `(x, y)` under the pointer, `None` when it is elsewhere. |
| `right_click_resets` | `False` where a right click opens a menu instead of showing the whole plot. |

```python
class Build(prism.Model):
    plot = prism.plot_field()
    def view(self, vb):
        vb.canvas(self.plot)

files = {"src/app/widget_tree.cpp": 31.2, "src/widgets/plot.cpp": 24.8, "src/ui/theme.cpp": 4.2}
m = Build()
m.plot.set_bars(list(files), list(files.values()), unit="s")
m.plot.observe_click(lambda hit: print("open", hit.name))
```

`observe_click(cb)` calls `cb(hit)`. `observe_hover(cb)` calls it when the pointer comes on another
item, and `cb(None)` when it is on none. Both run on the logic thread and last as long as the plot
does. Numbers are lists, tuples or numpy arrays. Wrong data raises `TypeError` or `ValueError` at
the call, and says which item. Every call works from any thread. `unit` prints the amounts: `"s"`
as `4 ms`, another as `12 MB`. A grid's colours follow its values, less a few far from the others:
`range="full"` counts them all, `range=(low, high)` holds the colours. The kinds are the C++ ones: see [Plot](../widgets/graphics/plot.md).

`prism.PlotHandle()` is a standalone plot, for tests.

### Documents

```python
class Notes(prism.Model):
    doc = prism.document("# Hello\n\nSome *text*.", markdown=True)
    def view(self, vb):
        vb.text_editor(self.doc, rich=True)
```

| Member | What it does |
|---|---|
| `text` | The whole text. |
| `set_text(text, markdown=False)` | Loads new text (no undo back). Only what differs from the text there is replaced: a chat reply streamed by setting its whole Markdown again lays out its changed end only, and keeps a selection and a scroll above it. Markdown's `<div data-bubble="right" data-time="14:02">` draws a chat's bubble ([Documents](../widgets/documents.md#chat-bubbles)). |
| `to_markdown()` | The document as Markdown. |
| `images()` | The addresses of a Markdown document's images, each once, as written; both of one written for light and for dark themes. PRISM loads none of them: read those you trust. |
| `set_image(address, data=None, scale=1, depth=None)` | Shows an image file (its `bytes`) wherever the document has that address, also after a later `set_text`; `None` shows its words again. `scale=2` for one made twice as large, sharp on a dense screen. `depth`: in a line of text, how far it goes below the line the letters stand on, as a formula does; without it, its bottom is the text's. An animated GIF or PNG plays. `ValueError` for a file that cannot be read. |
| `find_all(needle, case_sensitive=True, whole_word=False, fuzzy=False)` | Every match, as `(start, end)` byte offsets. `fuzzy`: typo-tolerant (Bitap, up to 2 errors for 8 letters or more); the other two flags are ignored. |
| `set_close_pairs(on)` | Whether a code editor closes the brackets and quotes typed in it (on at first). Any thread: posted. |
| `set_indent_guides(on)`, `indent_guides` | Whether every view draws a thin line at each step of the indentation (not at first). Any thread: posted. |
| `set_spaces_shown(on)`, `spaces_shown` | Whether every view shows spaces as dots and tabs as arrows, and underlines no-break spaces (not at first). Any thread: posted. |
| `suggest(block, byte, text)`, `suggestion` | Propose a text for what comes next there, one line or several, drawn greyed at the caret: Tab writes it, Ctrl+Right its next word, Escape or any other edit drops it. `suggestion` is `(block, byte, text)`, or None. Any thread: posted. |
| `go_to_bracket(select=False)` | From the bracket at the caret of the editor last used to the one that goes with it, or to the one open around the caret; `select=True` selects from one to the other. Any thread: posted. |
| `set_wrap(on)` | Whether long lines go on in the next row, in every view of the document. Until then a code editor and a log do not. Any thread: posted. |
| `sections`, `close_section(line)`, `open_section(line)`, `close_sections()`, `open_sections()` | The parts that can be closed, `[(head, count, closed)]`; close or open one by its first line, or all. Any thread: posted. |
| `observe_sections(callback)` | `callback(sections)` when sections were opened or closed, by the user or the app, with `sections` as they are then: `[(head, count, closed)]`. |
| `section_ids`, `observe_section_ids(callback)` | Of a Markdown text's `<details id="...">` folds, `{id: closed}`; `callback({id: closed})` when one is opened or closed. Through `set_text()` a fold keeps its state by its id, wherever it moves. |
| `set_lit_lines(lines)`, `lit_lines` | Lines the app points at, by their numbers from 0, shaded in a colour of their own; those lit now. They follow the edits. |
| `set_uses(uses)`, `uses` | The other uses of the name under the caret: `[(line, begin, end)]`, a wash behind them until the next edit; those lit now. |
| `set_call_hint(at, text, lit=(0, 0), note="")` | What a call takes, on a card above `at`, the place of its opening bracket. The bytes `lit` of `text`, the argument typed now, are bold. |
| `end_call_hint()`, `call_hint` | Takes the card away (Escape does too); the text shown, or `None`. |
| `set_indent(width, tabs=False)` | How the document is indented: what Tab types, and how far apart its tab stops are (4 spaces at first). Any thread: posted. |
| `edit_lines(what)` | Edits the lines selected in the editor last used, as one undo step: `"indent"`, `"unindent"`, `"comment"` (on or off), `"move_up"`, `"move_down"`, `"duplicate"`, `"remove"`. Any thread: posted. |
| `add_carets(where)` | Another caret in the editor last used: `"above"`, `"below"`, on the `"next_match"` of what is selected (first the word at the caret is), or on `"all_matches"`. Typing goes to each; Escape leaves one. Any thread: posted. |
| `insert_snippet(source)` | Puts a snippet in place of the selection in the editor last used, as language servers write them: `"for ${1:x} in ${2:xs}:\n\t$0"`. Tab and Shift+Tab go from stop to stop; a number at several places is typed at all of them; Escape or the last stop ends it. Any thread: posted. |
| `set_selections(ranges)` | Selects in the editor last used, as `selections` gives them, the main one last. Any thread: posted. |
| `set_key_handler(handler)` | `handler(kind, value)` gets what is pressed (`"key"`, `"Ctrl+D"`), typed (`"text"`) or pasted (`"paste"`) in the document's editors before the menus and the editor; `True` takes it. A press that types comes only as text. `None` takes the handler away. Logic thread: do not block. |
| `set_caret_shape(shape)` | `"bar"`, `"block"` or `"underline"`, as wide as the character under it. Any thread: posted. |
| `visible_lines` | The lines wholly in sight in the editor last used, as `(first, count)`. A read, like `caret`. |
| `scroll_to_line(block, place="middle")` | Brings a line to the `"top"`, `"middle"` or `"bottom"` of the editor last used; the caret stays. Any thread: posted. |
| `complete(asked=False)` | Opens the completions at the caret as a typed letter does; `asked=True` as Ctrl+Space. Any thread: posted. |
| `open_find(query=None, replace=False)` | Opens the find bar of the editor showing the document that was last used (else the first), on `query` (default: the selection, else the last query), draws it and gives that editor the keyboard. Any thread: posted. |
| `find_step(direction)` | Next (`1`) or previous (`-1`) match on that bar; a closed bar opens first, on the selection when it is within one line, else the last query, and lands on the first match at or after the caret (the next one when a match is selected). Nothing happens when no editor shows the document. Any thread: posted. |
| `close_find()` | Closes the find bars of every editor showing the document, and a view shown later starts without one; the query and toggles are remembered for the next Ctrl+F. For an app that closes the file; a view rebuilt while the document stays shown keeps its bar. Any thread: posted. |
| `replace_all(needle, with_, case_sensitive=True, whole_word=False)` | Replaces every match as one undo step; returns how many. A `with_` holding a line break raises `ValueError`. |
| `replace(start, end, with_)` | Replaces the range `(block, byte)` to `(block, byte)` by `with_`, which may hold newlines, as one undo step: a formatter's edits, or any edit list, made into one change. A range outside the document or ending before it begins raises `ValueError`. |
| `undo()` / `redo()` | Takes back the last edit, or makes the last undone one again, as Ctrl+Z and Ctrl+Shift+Z do in the editor: for an Edit menu. Returns `False` when there is nothing to take back or make again. |
| `break_undo_group()` | What was edited until now and what comes next are undone apart. An edit on the lines the last one changed joins its undo step otherwise: call it before and after an edit of the app's own, or Ctrl+Z also takes back what was typed just before. |
| `replace_each(ranges, with_)` | Replaces each range `((block, byte), (block, byte))` by `with_` as one undo step (a rename); any order, each within one line, none overlapping, and `with_` holding no line break, else `ValueError` and nothing changes. Returns how many. |
| `observe(cb)` | `cb()` after each change. |
| `caret` | The caret of the editor showing it, as `(block, byte)`. When no editor shows it, the caret the next editor opens at: one set with `set_caret`, or where the last editor left it. A read. |
| `selection` | The selected text's two ends, `((block, byte), (block, byte))` in document order; both ends are the caret when nothing is selected. A read, like `caret`. |
| `selections` | Every selection of the editor last used, each `((block, byte), (block, byte))`: where it started, then its caret. The newest last. |
| `set_caret(block, byte, extend=False)` | Moves the caret of every editor showing the document and scrolls it into view. With `extend=True` the anchor stays where the caret was, so the text between is selected: set the caret at a name's start, then at its end with `extend=True`, to select it. Works before an editor shows the document too. Posted to the logic thread. |
| `focus()` | Gives the keyboard to the editor showing the document, so that typing goes to the text: for a file just opened. Works before an editor shows it too. Any thread: posted. |
| `jump_to(block, byte, end=None)` | Goes to a place the user asked for (a definition, a search hit, an error): every editor showing the document brings its line to the middle, unless it is near it already, and lights it for about a second. `end`, a `(block, byte)`: the text up to there is selected. Works before an editor shows the document too. Posted to the logic thread. |
| `observe_caret(cb)` | `cb((block, byte))` after the caret moves. |
| `observe_selection(cb)` | `cb(((block, byte), (block, byte)))` when what is selected changes, in document order; `cb(None)` when nothing is selected any more. A page to read (`text_view`, a transcript) tells it too. |
| `has_selection`, `selected_text` | Whether text is selected in the view last used, a page's too, and that text (empty: none). A read. |
| `observe_focus(cb)` | `cb()` when the keyboard comes to an editor or a page showing it: a click, Tab, `focus()`. |
| `set_marks(marks)` | Replaces the document's diagnostics, each `(block, begin, end, kind, message)` with kind `"error"`, `"warning"` or `"info"`: an underline in the kind's colour plus a gutter dot in every view. Marks follow edits before them; an edit that touches a mark clears it. Posted. |
| `set_line_changes(changes)`, `line_changes` | Lines changed since a reference, each `(first_block, count, kind)` with kind `"added"`, `"modified"` or `"deleted"` (count 0, before `first_block`): bars in a code editor's gutter. `tint=True` shades the changed lines across the text too; `line_changes_tinted` reads it back. Posted. |
| `set_phantom_lines(lines)`, `phantom_lines` | Read-only rows above a block, `[(block, kind, rows, tag)]`: kind `"removed"` (one row per string, lines gone from the text) or `"header"` (the words of a heading row); `block` equal to the line count puts them after the last line; `tag` is your int. Not selected or copied; edits move them. Another kind raises `ValueError`. `phantom_lines` reads them back. Posted. |
| `set_phantom_click(fn)` | `fn(tag, word)` when a word of a header is pressed, `word` the clicked string; the press moves no caret. Logic thread. |
| `set_completer(fn)` | `fn(block, byte)` returns the completions, each `(label, insert, detail)`, `(label, insert, detail, snippet)` (`True`: `insert` is a snippet, see `insert_snippet`), these four and `(before, after)`, the bytes around the caret that it replaces instead of the word typed (`None`: the word), and a sixth, `True` when taking it does more than write it, so that it is offered even when typed whole, or a label alone. Called when completion opens (typing a word, Ctrl+Space), so answer at once from a cache; call `refresh_completion()` when the real answer arrives. |
| `set_completes_after(endings)` | Once one of these is typed, the list opens by itself, as after a letter: `[".", "->", "::"]` for members. With nothing typed it is in the completer's order. |
| `set_completion_about(source, markdown=False)` | What is known of the completion picked, shown beside the list: `source((label, insert, detail, snippet))` returns a string or `None`. `refresh_completion_about()` asks again when a later answer arrives. |
| `set_line_coverage(covered, missed)`, `line_coverage` | Lines a test ran and lines none did: their numbers are coloured in a code editor's gutter. `line_coverage` is `[(line, covered)]`, as the edits left them. Any thread: posted. |
| `observe_follow(cb)` | `cb((block, byte))` on a Ctrl+click (Cmd+click) in an editor: go to the definition of the name there. |
| `observe_completing(cb)` | `cb((label, insert, detail, snippet))` once a completion was taken, just before it is written. What `cb` changes in the document undoes with it: the import that the name needs. |
| `refresh_completion()` | Asks the completer again; an open completion list updates. Posted. |
| `set_hover(fn)` | `fn(block, byte)` returns a tooltip string (or `None`), asked once the pointer rests on text. Answer at once from a cache; call `refresh_hover()` when the answer arrives. |
| `set_gutter_hover(fn)` | `fn(block)` returns a tooltip string (or `None`), asked once the pointer rests on a line's number gutter: the line's diagnostics. `markdown=True` as for `set_hover`. `refresh_hover()` asks it again. |
| `set_gutter_click(fn)` | `fn(block)` when a line's number gutter is pressed; the press moves no caret and selects nothing. A debugger toggles a breakpoint here. |
| `set_gutter_marks(marks)` | The marks beside the line numbers, `[(block, kind)]` or `[(block, kind, tag)]` (`tag`: an int of your choosing, kept with its dot through every edit) with kind `"breakpoint"` (filled), `"breakpoint-disabled"` (hollow), `"breakpoint-conditional"` (a dot with a mark inside), `"logpoint"` (a diamond) or `"bookmark"` (a ribbon left of the number, beside any other mark); any other kind raises `ValueError`. A breakpoint hides a diagnostic's dot on its line; an edit above moves the dot with its line. Posted. |
| `set_margin_texts(texts, limit=30)`, `margin_texts` | Short muted texts in a column left of the line numbers, `[(first, count, text)]` or `[(first, count, text, tooltip)]`: who wrote those lines and when. Neighbours saying the same show it once; the column is as wide as the longest, `limit` characters at most. Edits move them; a new line has none. `[]` takes the column away. Posted. |
| `set_margin_click(fn)` | `fn(block)` when a line's margin text is pressed; the press moves no caret. |
| `set_inlay_hints(hints)`, `inlay_hints` | Small muted texts within the lines, `[(block, byte, text)]`: types, the names of arguments. No part of the text: the caret, a selection, a copy and the find pass over them; long lines wrap with them. Write the spaces in `text`. Edits move them. Each call replaces all of them. Posted. |
| `set_semantic_spans(spans)`, `semantic_spans` | Colours laid over the language's, `[(block, begin, end, style)]`, bytes and the style names of `highlighted`: a language server's semantic tokens. They win where they are; `highlighted` does not know of them. Edits move them, and take those whose text they change. Each call replaces all of them. `ValueError` for an unknown style. Posted. |
| `gutter_marks()` / `paused_line()` | The dots, as `(block, kind, tag)` triples (`tag` is `None` when you gave none), and the paused line, now, after edits moved them. A read. |
| `observe_gutter_marks(fn)` | `fn([(block, kind, tag)])` after an edit moved or dropped a breakpoint (not for your own `set_gutter_marks`). Logic thread. |
| `set_line_notes(notes)` | Notes after the end of lines, `[(block, text)]` or `[(block, text, tone)]`: a debugger's inline values (`"x = 42"`). `tone` is `"muted"` (the default, the theme's note colour), `"normal"`, `"error"`, `"warning"` or `"info"` (the colours of a toned list row; an unknown name raises `ValueError`); joined notes take the most severe tone. After the line's last row (with word wrap too), clipped at the view's right edge; not part of the text, not selected or copied. Several notes on one line are joined into one, two spaces apart. Each call replaces all of them and they do not follow edits: set them again, or `[]` to clear them (on every resume). Posted. |
| `set_paused_line(block)` | Shades the whole line and puts an arrow in its gutter; every editor scrolls it into view. `None` clears it. Posted. |
| `refresh_hover()` | Asks the hover source (text or gutter) again. Posted. |
| `set_language(name)` / `language` | The language the code editors showing it highlight by (`"cpp"`, `"python"`, ...); every one of them follows, whatever it was built with. Posted to the logic thread. |
| `highlighted(block)` | One block's spans, as `(start, end, style)` tuples (`"keyword"`, `"comment"`, ...). A read. |

`prism.has_markdown` is `True` when PRISM was built with Markdown support. `prism.has_bubbles` is `True` when it draws chat bubbles (`<div data-bubble>`, with Markdown support).
`prism.features` is the set of what this build does, by name, for an app to ask instead of guessing:
`"bubbles"`, `"live_tooltips"`, `"graph_tones"`, `"graph_pulse"`, `"folding_rows"`, `"each_in_flow"`, `"rect"`,
and `"markdown"`, `"syntax"`, `"terminal"` as built. Names are only ever added.

KDE syntax definitions, when `prism.has_syntax` is `True` (see [Code and syntax colors](../widgets/text/code.md)):
`prism.syntax_folder(path)` adds a folder of them, `prism.syntax_for(file_name)` gives the name
of the definition for a file name (or `None`), and `prism.syntax_names()` lists the loaded ones.
`prism.remove_syntax_folder(path)` forgets those of a folder.
It can be called from any thread, while an app runs; it returns once the folder is loaded.

Marks, the completer and the hover source belong to the document, not to one editor: every view
of it shows them, and an editor opened later picks them up. A go-to-definition key needs no new
API: a `prism.menu` item with `"shortcut": "F12"` runs while the code editor has focus, and
answers with `doc.set_caret(block, byte)`.

```python
class Ide(prism.Model):
    doc = prism.document("")
    navigation = prism.menu("&Navigation", [{"text": "Definition", "shortcut": "F12"}])

    def view(self, vb):
        vb.widget(self.navigation)
        vb.code_editor(self.doc, "python")

m = Ide()
m.navigation.on_choice(lambda label: m.doc.set_caret(*m.definition_of(m.doc.caret)))
```

A field whose existence depends on what is shown, a check box per file say, is made at run time with
`m.new_field(prism.checkbox(False), "keep_a.py")`: any of the fields a class can declare, under a name of your
own. The same name gives the same handle again.

A file opened at run time gets its own document, and its own undo, from `m.new_document(text,
markdown=False)`: the same handle `prism.document(...)` gives, for a file the app opens later.
Shown one per tab by `vb.document_tabs`:

```python
class Editor(prism.Model):
    files = prism.list_field(["main.cpp"])
    shown = prism.tabs()

    def view(self, vb):
        def page(vb, name):
            vb.code_editor(self.docs[name], "cpp")
        vb.document_tabs(self.files, self.shown, page)

m = Editor()
m.docs = {"main.cpp": m.new_document("int main() {}\n")}
m.docs["util.h"] = m.new_document("")   # a file opened later...
m.files.push("util.h")                  # ...shows its tab
```

`vb.document_tabs(files, shown, build, closable=True, reorderable=True, title=None)`: one tab per item of
`files` (a `list_field` of file names, also the tab's title unless `title=` gives one), the shown tab's page placed
by `build(vb, name)`; `shown.value` is the shown item's index. Each tab has a close button (and a
middle click) that erases its item from the list, and `reorderable` lets a dragged tab move its
item (`files.move(from, to)`); the selection stays on its file, moving to the next one when the
shown file closes. Closing a tab does not destroy its document: it stays alive as long as the
model holds the handle, and `files.observe_remove(cb)` tells the app that the tab is gone.

`title=` gives a tab a text apart from its item: `title(name) -> str`. The items are then keys that
never change (a session's id), and a new title shows after `files.set(i, files.get(i))`. The shown
page is kept, widgets and state, while the list changes around its item. Marks (`shown.mark`) are
by the title shown.

### Fuzzy ranking

`prism.fuzzy_rank(candidates, query, limit=None, key=None)` ranks strings against typed letters
(a quick-open box, a command palette): the candidates holding the query's letters in order, best
first, as `(candidate, positions)` with the positions indexing the string.
`key(candidate)` gives the text, as for `sorted`; an empty query keeps the order. It ranks without
the GIL (see [Fuzzy matching](../widgets/text/find.md#fuzzy-matching)).

```python
prism.fuzzy_rank(["glow", "get_widget", "button"], "gw")[0]   # ("get_widget", [0, 4])
```

### Terminals

`prism.terminal(scrollback=10_000, font_size=13.0, app_keys=(...))` makes the field; place it with `vb.terminal(self.term)`.
`m.new_terminal(...)` makes one at run time. `prism.has_terminal` tells whether this build has them: the wheels do, on Windows too.
What it does is in [Terminal](../widgets/text/terminal.md).

| Call | What it does |
|---|---|
| `run(command, cwd="", env={})` | Runs a program of this computer in it, `["bash"]` or `["pwsh"]`. `OSError` when it cannot start. |
| `stop()` | Hangs up on it, as closing a terminal window does. |
| `running`, `busy` | Whether it runs; whether a shell is running a command. |
| `feed(data)` | Shows bytes that come from elsewhere. Any thread. |
| `send(data)`, `paste(text)` | Types bytes; pastes text without asking `on_risky_paste`. |
| `text`, `selected_text`, `title`, `size` | What it shows, and `(columns, rows)`. |
| `on_exit(fn)` | `fn(code)`: 128 plus the signal that ended it; on Windows, Windows' own code. |
| `on_input`, `on_resize` | What to send to a program that runs elsewhere. |
| `on_title`, `on_status`, `on_bell`, `on_copy`, `on_risky_paste`, `on_link` | What the program or the user did. |
| `clear()`, `focus()`, `open_find()`, `set_app_keys(keys)` | As in the menus of a terminal's window. |

On Windows it needs Windows 10 1809, and was never run outside Wine yet.

## The ViewBuilder

`view(self, vb)` receives it. Container functions take either handles or one function:

| Call | What it does |
|---|---|
| `widget(h, enabled=None, drag=None, drop=None, accepts=None, visible=None, focus_on_open=False)` | Places a handle's widget. `focus_on_open`: in a popup, it has the keyboard when the popup opens, not the first widget: a form's main button, so that Enter presses it. `enabled`: a bool field or checkbox that greys it out while false. `visible`: the same kinds; while false the widget takes no space and no input. `drag`: a function giving the object a drag carries. `drop`: `fn(value, x, y)` for objects of type `accepts` dropped here. |
| `hstack(h1, h2, ...)` or `hstack(fn)` | Side by side. |
| `flow(fn, max_height=None)` | What `fn` places side by side, onto a new line when the next one does not fit: a row of chips. As tall as its lines; with `max_height`, up to that, then it scrolls. |
| `vstack(h1, h2, ...)` or `vstack(fn)` | Stacked. |
| `form(fn)` | A form: a column of `form_row` rows — every label as wide as the widest, so the fields start at the same x. |
| `form_row(label, h)` | A form row: the label, then `h`'s widget beside it. |
| `group(title, fn)` | Outlined, under a title. |
| `toolbar(fn)`, `status_bar(fn)` | A row of tools; a row of status texts. |
| `menu_bar(fn)` | The window's menus side by side; on macOS, in the system's menu bar. |
| `card(fn)` | A raised, outlined surface. |
| `part(fn, chosen=None, note=None, on_press=None, reveal=None)`, `with_corner(fn, over)`, `with_bar(bar, fn, over)` | A part of a page the user chooses; tools in its corner; tools in a bar over it. See [Groups, sections and bars](../widgets/layout/frames.md). |
| `split(panes, sizes=[], on_resize=None, vertical=False)` | Parts with a bar between each two that the user drags ([Splits](../widgets/layout/stacks.md#splits)). |
| `gap(points)` | A fixed space. |
| `spacer()` | Elastic space: pushes what follows to the row's (or column's) far edge. |
| `enabled_if(flag, fn)` | Greys out what `fn` places while `flag` is false. |
| `shortcuts(keys, fn)` | What `fn` places has [shortcuts of its own](../concepts/views.md#shortcuts-of-one-part), acting while the focus is in it: `vb.shortcuts({"Delete": self.remove, "Ctrl+K Ctrl+C": self.comment}, body)`. The functions run on the logic thread. A function returning the dict, instead of the dict, is asked at each key press. |
| `measured(on_width, fn)` | A column holding what `fn` places; `on_width(points)` gets its width with the first frame, then when it has changed (once a frame at most). Set a field there and use `visible_if` to show another layout when there is less room. |
| `visible_if(flag, fn)` | Takes what `fn` places out of the layout while `flag` is false: `vb.visible_if(self.has_filters, lambda: vb.widget(self.filters))` shows a section only when there is something to show. |
| `list(h, reorderable=False, selectable=False, follow_tail=False, rows=None, max_rows=None)` | A list. `follow_tail` keeps the newest row in sight, like a terminal. `rows="fit"`: as tall as its rows, up to `max_rows` of them, then it scrolls; no room at all without rows (in a column). Without it, the list takes the room there is. |
| `table(h, sort_column=None, descending=False, filter=False, fuzzy=False, stretch=None)` | A table; `filter=True` adds a filter box (the handle's `filter` holds its text); `fuzzy=True` starts its Fuzzy toggle on (the handle's `filter_fuzzy`); `stretch`: the column that takes the width the others leave. |
| `tree(h, detail=True, filter=False, fuzzy=False, rows=None, max_rows=None)` | A tree; `filter=True` adds a filter box (the handle's `filter` holds its text); `fuzzy=True` starts its Fuzzy toggle on (the handle's `filter_fuzzy`). `rows="fit"` with `detail=False`: as tall as its rows, up to `max_rows`, then it scrolls; no room without rows. |
| `when_empty(words)` | Right after a list, table, tree, text or log: what it says, muted, while it has nothing in it. `words`: text, or a label or field of text whose words change. |
| `log_view(h, rows=0, fuzzy=False, grows=False)` | A read-only log; Ctrl+F opens the find bar, `fuzzy=True` starts its fuzzy toggle on. |
| `canvas(h)` | A plot. |
| `diagram(d, height=None)`, `terminal(t)`, `chooser(c)` | See *Diagrams*, *Terminal* and *A chooser*. |
| `tabs(h, pages)`, `section(h, fn)`, `popup(h, fn)`, `dialog(h, content=None)`, `context_menu(h)`, `dock(h, panels)` | See *Containers and popups*. |
| `document_tabs(files, shown, build, closable=True, reorderable=True, title=None)` | One tab per file name in `files`, `build(vb, name)` placing the shown tab's page, `title(name)` its text. See *Documents*. |
| `text_editor(h, rich=False, read_only=False, rows=0, fuzzy=False, grows=False)` | Edits a document. Ctrl+F opens a find bar; `fuzzy=True` starts its fuzzy toggle on. `rich`: Ctrl+B/I/E style the selection, `# ` and `- ` start a heading or a list item. `rows=0` fills the space; `grows=True` makes it as tall as its text, for several in a `scroll`, which follows the caret. |
| `code_editor(h, language="", rows=0, preview=None, preview_shown=True, read_only=False, fuzzy=False, minimap=True, grows=False, tinted=False, preview_button="Preview", line_numbers=True)` | Edits a document as code: `"python"`, `"cpp"`, `"sql"`... ([every language](../widgets/text/code.md#built-in-languages)). `preview(vb)` builds a preview beside it, shown or hidden by a button in its corner. `read_only=True`: typing, paste, cut and delete do nothing; the caret, selection, copy, find, scrolling and gutter clicks work, and Tab moves the focus on; with a `preview` it raises `ValueError`. |
| `scroll(fn, scrollbar="auto", max_height=None)` | What `fn` places, as tall as it needs to be, in an area that scrolls. With `max_height`, the area is as tall as what it holds, up to that. |
| `each(keys, build)` | A part for each name of `keys` (a `list_field()`), one above another: `build(vb, name)` places it. As the list changes, a part whose name stays keeps its widgets, their state and the keyboard: a notebook's cells. |
| `text_view(h, rows=0, follow_editor=False, follow_tail=False, grows=False)` | Shows a document to read: the user selects, copies, finds in it (Ctrl+F) and follows its links (`set_link_click`, else web addresses in the browser); `follow_editor=True` in a code_editor preview scrolls with the editor; `follow_tail=True` keeps the bottom in sight as text is added. |

## Running

| Function | What it does |
|---|---|
| `run(model, title="PRISM App", headless_seconds=None, until=None, *, width=800, height=600, maximized=False, remember=None, ui_font="", mono_font="")` | Opens the window and blocks until it closes. `remember`: a file that keeps how the user left the window. With `headless_seconds`, runs without a display for that long, or until `until()` is true. `ui_font` and `mono_font`: font files to use for the interface and for code; what they lack (PRISM's icons) comes from the bundled ones. |
| `quit()` | Any thread. Ends the running app without asking `on_close_request`, so `run` returns (a start window that hands over to another, a Quit menu item). Without a running app, does nothing. |
| `headless(model, *, timeout=10.0)` | A context manager running the model without a display; yields an `App`. |
| `App.wait_until(predicate, timeout=None, poll=0.005)` | Waits until `predicate()` is true. `TimeoutError` after `timeout`. Not from an observer. |
| `App.press_keys(keys)`, `App.type_text(text)` | Sends one key or a list of them (`"Tab"`, `"Ctrl+S"`, ...) or typed text to the running app's focused widget, and waits for it to be handled. |
| `App.rect(handle, timeout=5)`, `prism._rect(model, handle, width=400, height=300)` | Where the widget showing `handle` (a field, a list, a tree) is laid out in the window, as `(x, y, width, height)`, for a test: "this list is as tall as its rows". `App.rect` asks the running app (`None` when it is not shown), `_rect` lays the model out in a window of that size without running it. A widget in a scroll area: where it lies before the scroll. |
| `shortcut_text(keys)` | Keys as a menu shows them on this system: `"Ctrl+S"`, `"Cmd+S"` on a Mac. |
| `raise_window()` | Any thread. Brings the main window to the front, un-minimised. Some systems (Wayland) only let it ask for attention. |
| `App.quit()`, `App.is_running` | Ends the app; whether it runs. |
| `transaction()` | `with prism.transaction():` the writes inside are applied together, with one notification. No rollback. |
| `on_change(*deps, immediate=False)` | Method decorator: runs the method when one of `deps` changes. |
| `worker(fn, *, interval=None, repeat=None, daemon=True, name=None)` | Runs `fn` on its own thread; returns a `Worker`. |
| `on_error(handler)` | `handler(exception)` gets errors from observers, derived functions and workers. `None`: print them. |
| `post(call)` | `call()` runs on the logic thread, once what your thread wrote before is applied. `False` when no app runs. |
| `is_logic_thread()` | Whether the caller runs on the logic thread. |
| `validator_for(type_hint)` | A validator from an `Annotated` type, for `field(validator=...)`. |
| `features` | A `frozenset` of names: what this build can do. `"terminal" in prism.features`, for example. |
| `project_template_dir()` | The folder of the project templates the wheel carries, for Copier ([The `prism` tool](../start/tooling.md#prism-new)). |

`worker`: `fn` takes no argument or a `stop` event. Without `interval` it runs once. With
`interval` it waits that long before each call; with `repeat` it stops after that many calls.
`Worker.stop()` ends it; `is_alive` tells; a `Worker` is also a context manager. Workers still
running stop when `run` returns.

## While an app runs

These need a running app; call them from any thread.

| Function | What it does |
|---|---|
| `set_theme(name, *, compact=None)` | `"light"`, `"dark"`, `"system"`, `"classic_light"` or `"classic_dark"`. `compact=True`: tighter margins and gaps; `None` leaves them as they are. |
| `theme()` | `"light"` or `"dark"`: what the windows really show, also when they follow the system. |
| `on_theme_change(callback)` | `callback(name)` when the windows turn `"light"` or `"dark"`, by `set_theme` or with the system. For pictures and colours the app makes itself. `None` removes it. |
| `set_zoom(factor)` | Everything in every window larger or smaller, 0.5 to 3 (1.25 is 25% larger). |
| `set_mono_font(path)` | The font of the code editors, logs, terminals and mono text areas of every window: a font file, or `""` for the one the app started with. `ValueError` when the file is no font. |
| `mono_fonts()` | The fixed-width families installed, `{name: file}`, to offer for it. Needs no running app; it opens every font file, so call it from a worker thread. |
| `open_window(model, title="PRISM", width=480, height=360)` | Shows another model in a window of its own (desktop only). |
| `choose_files(on_done, kind="open", title="", filters=[], start="")` | The system's file dialog. `on_done(paths, error)` on the logic thread. `kind`: `"open"`, `"open_many"`, `"save"`, `"folder"`. `filters`: `[("Text", "txt;md")]`. |
| `request_attention()` | Calls the user to the window while they work in another app: its icon blinks (bounces on macOS) until they come. |
| `in_front()` | Whether one of the app's windows is the one the user works in. |
| `show_message(text, title="", kind="info")` | The system's message box: `"info"`, `"warning"` or `"error"`. |
| `copy_text(text)` | Puts `text` on the clipboard. Does nothing when no app runs or the backend has no clipboard. |
| `read_clipboard(on_text)` | `on_text(text)` on the logic thread, soon, with the text on the clipboard; `""` when it holds none. Never called when no app runs. |
| `paste()` | Pastes the clipboard into the focused widget of the main window, as Ctrl/Cmd+V does. Does nothing when no app runs. |
| `on_close_request(callback)` | `callback()` when the user closes the main window or quits the app. `False` keeps it open: ask, then call `quit()`. |
| `on_file_drop(callback)` | `callback(paths, x, y)` for files dropped on the window. Set it before or during `run`. |
| `settings_dir(org, app)` | The folder for this user's settings (no app needed). Save your own files there. |

## Watching folders

`prism.watch(root, on_change, *, skip=None, depth=-1, batch=0.05, poll=None)` returns a `prism.Watcher`, and needs no running app. `on_change(batch)`
gets `[(path, kind)]` on the watcher's thread, `kind` being `"created"`, `"modified"`, `"removed"` or
`"rescan"`. `skip` answers for each folder found, `poll` walks the tree at that interval instead of
the system's own way, `depth` limits how far down it goes. `Watcher.stop()` ends it, from any thread.
The C++ type is `io::FileWatcher`; [File watching](file-watching.md) has the rest.

## Pitfalls

- `m.f.value += 1` from a worker can lose an update. Use `m.f.add(1)`.
- An observer ends when its handle and model are gone, even if you kept the `Connection`.
