# ViewBuilder

`#include <prism/prism.hpp>` · namespace `prism::app`

`ViewBuilder` is what a `view()` method receives. Each call places a widget or opens a container
at the current position. [Views and layout](../views.md) shows how to use it; this page lists every
call.

```cpp
// open, save: buttons; files, body: text areas; title, status: labels; all fields of the struct
void view(app::ViewBuilder& vb) {
    vb.toolbar([&] { vb.widget(open); vb.widget(save); });
    vb.hstack([&] {
        vb.widget(files);
        vb.handle();
        vb.vstack([&] { vb.widget(title); vb.widget(body); });
    });
    vb.status_bar([&] { vb.widget(status); });
}
```

Containers take a function that places their children. The function runs right away, inside the
container.

## Placing values

| Call | Places |
|---|---|
| `widget(field)` | the field's widget; returns a handle (below) |
| `widget(derived)`, `widget(shared)` | read-only text that follows the value |
| `widget_readonly(field)` | the field's widget, drawn but deaf to input |
| `vstack(a, b, ...)`, `hstack(a, b, ...)` | several values at once: fields, `Derived`s, `Shared`s, blocks. `vstack` opens a column, `hstack` a row |
| `block(s)` | a nested struct, with its own `view()`, or (with reflection) as a column of its fields; also takes a `std::shared_ptr`, which the view then keeps |
| `tooltip_for(value, text)` | the tooltip a value's widget gets wherever it is placed later |
| `tooltips_from(owner, find)` | the same for fields made while the app runs: `find(address of a field)` is asked for the text as each widget is placed |
| `when_empty(words)` | what the list, table, tree or text placed just before says while it has nothing in it; `words`: text, or a function that gives it ([more](../../widgets/common.md)) |

### The widget handle

`widget(field)` returns a handle. Chain its calls in the same statement:

```cpp
// save: a Field<ui::Button>; has_name: a Derived<bool>
vb.widget(save).tooltip("Write the file").enabled(has_name);
```

| Call | Meaning |
|---|---|
| `.tooltip(text)` | help shown when the pointer rests on it: a text, a `Field<std::string>`, or a function asked each time |
| `.enabled(flag)` | greyed out and deaf to input while `flag` (a bool `Field` or `Derived`) is false |
| `.visible(flag)` | out of the layout (no space, no paint, no input) while `flag` is false |
| `.focus_on_open()` | inside a popup or dialog, this widget has the focus when it opens |
| `.drag_source(make)` | pressing and moving drags the value `make()` returns |
| `.drop_target(on_drop)` | takes dropped values of the type `on_drop(const T&, DropPlace)` takes |

Drag and drop is described in [Drag and drop](../../widgets/drag-and-drop.md).

## Rows, columns and space

| Call | Meaning |
|---|---|
| `hstack(fn)` | a row: children left to right |
| `vstack(fn)` | a column: children top to bottom |
| `spacer()` | takes the space left along the row or column |
| `gap(points)` | a fixed space |
| `flow(fn)`, `flow(max_height, fn)` | side by side, onto a new line when the next one does not fit |
| `form(fn)` with `form_row(label, field)` | a label and a field per row, the fields aligned |
| `flush_hstack(fn)`, `flush_vstack(fn)` | a row or column without the theme's spacing: things meant to touch |
| `measured(on_width, fn)` | a column whose width the app is told, for a layout that depends on the room |
| `handle()` | a divider the user drags to resize its neighbours (a split) |
| `remember_split(sizes)` | the current row or column's split sizes live in a `Field<ui::SplitSizes>`; `remember_split({1, 3}, changed)` does without a field |
| `layers(places, fn)` | children over one another: the first fills the area, each later one lies at the rectangle `places()` returns for it |
| `with_bar(bar, fn, over)` | what `fn` places, and the tools of `over` in a bar over it that the user drags |
| `with_corner(fn, over)` | what `fn` places, and what `over` places in its top right corner, as big as it asks |

[Rows, columns and splits](../../widgets/layout/stacks.md) has an example of each.

## Frames

| Call | Looks like | Lays out |
|---|---|---|
| `menu_bar(file, edit, ...)` | the window's menus side by side; on macOS, in the system's menu bar | a row |
| `toolbar(fn)` | a band on the window's chrome color | a row |
| `status_bar(fn)` | a band of short texts | a row |
| `group("Title", fn)` | an outline under a title | a column |
| `card(fn)` | a raised surface, outlined | a column |
| `part(fn)` | an outline; `.chosen(flag)`, `.note(text)`, `.on_press(fn)`, `.reveal(count)` | a column |
| `section(expander, fn)` | a header that folds; `fn(ViewBuilder&)` builds the content only while open | a column |

A block placed in a toolbar or status bar lays its widgets along the bar.

## Scrolling and state

| Call | Meaning |
|---|---|
| `scroll(fn)` | a scroll area; the bar shows when needed |
| `scroll(policy, fn)` | the same with `ScrollBarPolicy::Auto`, `Always` or `Never` |
| `scroll(max_height, fn)` | as tall as its content, up to `max_height`, then it scrolls |
| `scroll(field, fn)` | the same, with the options and the position in a `Field<ui::ScrollArea>` the app reads and sets |
| `enabled_if(flag, fn)` | everything `fn` places is greyed out while `flag` is false; adds no container |
| `visible_if(flag, fn)` | everything `fn` places is out of the layout while `flag` is false; adds no container |
| `each(keys, build)` | a part for each name of a `List<std::string>`, one above another, placed by `build(vb, name)`; as the list changes, a part whose name stays keeps its widgets, their state and the focus |
| `shortcuts(keys, fn)` | what `fn` places has [shortcuts of its own](../views.md#shortcuts-of-one-part): they act while the focus is in it; a column |
| `dismissable(on_outside, fn)` | a column told when the user leaves it: a press outside, Tab out of it, or Escape |
| `rests(on_rest, fn)` | a column told when the pointer has rested on it for 400 ms |
| `with_focus_on_open(fn)` | the first widget `fn` places has the focus when the popup holding it opens |
| `keep_as(key, fn)` | what `fn` places keeps its widget state when rebuilt elsewhere under the same key |

## Widgets with a call of their own

These widgets are not one field. Each is documented with its widget.

| Call | Widget | See |
|---|---|---|
| `list(list, on_click)` | a virtual list over a `List<T>`; `.selection(f)`, `.reorderable()`, `.follow_tail()` | [Data](../../widgets/data.md) |
| `table(data)` | a table over columns or a `List` of structs; `.headers(...)`, `.sort(col)`, `.columns(f)`, `.selection(f)`, `.filter()`, `.on_activate(fn)`, `.on_cell_click(fn)`, `.reveal(f)`, `.stretch(col)`, `.depends_on(...)` | [Data](../../widgets/data.md) |
| `tree(controller, detail, filter)` | a tree, with a detail pane unless `detail` is false, and a filter box if `filter` is true | [Data](../../widgets/data.md) |
| `tabs(selected, fn)` with `tab(name, fn)` | tabs; only the shown page is built | [Layout](../../widgets/layout.md) |
| `tabs(selected, list, title, page)` | a tab per item of a `List`; `.closable()`, `.reorderable()` | [Layout](../../widgets/layout.md) |
| `pages(selected, fn)` | tabs without the header: the app picks the page | [Layout](../../widgets/layout.md) |
| `node_board(graph)`, with `node_palette(graph, kinds)` and `port(p)` | cards wired by hand | [Node board](../../widgets/data/node-board.md) |
| `diagram(d)` | a diagram that lays itself out | [Diagram](../../widgets/data/diagram.md) |
| `dock(layout, panels)` | panels in splits and tab groups, dragged by the user | [Docking](../../widgets/docking.md) |
| `canvas(model)` | your own drawing; `.min_size(...)`, `.depends_on(...)` | [Plot and canvas](../../widgets/plot-and-canvas.md) |
| `text_view(doc)`, `text_editor(doc)` | a long document, shown or edited | [Documents](../../widgets/documents.md) |
| `code_editor(doc, lang)`, `code_view(doc, lang)` | code, edited or shown, in colors | [Documents](../../widgets/documents.md) |
| `previewed_editor(doc, lang, shown, preview)` | a code editor with a preview beside it | [Code](../../widgets/text/code.md) |
| `log_view(doc)` | a log that follows its end | [Log view](../../widgets/text/log-view.md) |
| `dialog(field, fn)` | a modal dialog | [Menus and dialogs](../../widgets/menus-and-dialogs.md) |
| `popup(field, fn)` | a popup holding widgets | [Menus and dialogs](../../widgets/menus-and-dialogs.md) |
| `context_menu(field)` | a menu on right click in the current container | [Menus and dialogs](../../widgets/menus-and-dialogs.md) |

## depends_on

A table or canvas that reads values the view does not place says so:

```cpp
// scope: a struct with a canvas() method; timebase, trigger: fields it reads
vb.canvas(scope).depends_on(timebase, trigger);
```

The canvas redraws when one of them changes, and the forgotten-field check counts them as placed.

## Pitfalls

- **Use a handle in the statement that made it.** The next placement may move the node it points to.
  The handles' calls only work on the temporary, so a stored handle does not compile.
- **Lambdas capture by reference** (`[&]`): they run inside the call.
  Functions that run later (a section's content, a tab's page, a popup's content) take a
  `ViewBuilder&` argument; use that one, not the outer `vb`.
