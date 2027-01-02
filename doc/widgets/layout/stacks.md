# Rows, columns and splits

`vb.vstack` puts widgets in a column, `vb.hstack` in a row.
A `view()` with no container is a column already.

```cpp
struct Settings {
    core::Field<std::string> username{"ada"};
    core::Field<bool> dark_mode{true};

    void view(app::ViewBuilder& vb) {
        vb.vstack(username, dark_mode);
    }
};

struct Dashboard {
    Settings settings;
    core::Field<ui::Slider<>> brightness{{.value = 0.6, .min = 0.0, .max = 1.0}};
    core::Field<ui::Button> apply{{"Apply"}};

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.block(settings);
            vb.hstack(brightness, apply);
        });
    }
};
```

<img src="../../screenshots/layout.svg" alt="A nested settings block above a slider and an Apply button in a row" width="400"/>

## The calls

| Call | Does |
|---|---|
| `vb.vstack(a, b, c)` | the fields in a column |
| `vb.hstack(a, b, c)` | the fields in a row |
| `vb.vstack([&] { ... })` | a column of whatever the function places |
| `vb.hstack([&] { ... })` | a row of whatever the function places |
| `vb.flow([&] { ... })` | side by side, onto a new line when the next does not fit; as tall as its lines |
| `vb.flow(Height{max}, [&] { ... })` | the same, up to `max` tall, then it scrolls |
| `vb.spacer()` | an empty space that takes what is left, pushing the rest to the end |
| `vb.gap(points)` | a fixed empty space, `points` long, along the row or column, in place of the theme's spacing there |
| `vb.handle()` | a bar the user drags to resize the parts on either side |
| `vb.remember_split(sizes)` | the split's sizes kept in a field, to save and restore them |
| `vb.block(child)` | a nested struct with its own `view()` |

The list forms take fields, `Derived`s, `Shared`s and blocks, mixed.

## How widgets take space

Each widget has a natural size. Buttons, labels and checkboxes take their text's width.
Text fields, text areas, combo boxes, sliders and progress bars stretch to fill a row.
A text area is as tall as its `rows`.
A `spacer()` stretches too, so a row of buttons followed by a spacer keeps the buttons left:

```cpp
vb.hstack([&] {
    vb.widget(save);
    vb.gap(8);
    vb.widget(cancel);
    vb.spacer();   // the buttons stay left; without it they share the row
});
```

## Rows that wrap

`vb.flow` places its widgets side by side like a row, but starts a new line when the next one does
not fit, and grows as tall as its lines: attachments, tags, recipients.

```cpp
struct Message {
    std::vector<core::Field<ui::Chip>> attachments;
    core::Field<std::string> text;

    void view(app::ViewBuilder& vb) {
        vb.flow(core::Height{80}, [&] {   // up to 80 tall, then it scrolls
            for (auto& a : attachments) vb.widget(a);
        });
        vb.widget(text);
    }
};
```

In a column, a flow's height follows the width it is given: narrow the window and it takes more
lines. In a row, it is one line and takes the room left. In Python:
`vb.flow(lambda: [vb.widget(c) for c in chips], max_height=80)`.

The parts of a `vb.each` placed in a flow flow too, as if each were placed in the flow itself: a row of chips
that follows a list, `vb.flow(lambda: vb.each(keys, lambda part, k: part.widget(chip(k))))`.

## Forms

A form is a column of rows, each a label and a field beside it.
Every label cell is as wide as the widest label, so the fields all start at the same x;
a field taller than its label pushes only its row down:

```cpp
struct PrDialog {
    core::Field<std::string> title{};
    core::Field<ui::TextArea<>> body{{.rows = 4}};

    void view(app::ViewBuilder& vb) {
        vb.form([&] {
            vb.form_row("Title", title);
            vb.form_row("Body", body);
        });
    }
};
```

```python
def view(self, vb):
    vb.form(lambda: (
        vb.form_row("Title", self.title),
        vb.form_row("Body", self.body),
    ))
```

`form_row` returns the field's handle, so a dialog can focus its first field
(`vb.form_row("Title", title).focus_on_open()`) or give a row a tooltip.

## Splits

A `handle()` between two parts of a row or a column turns it into a split.
The user drags the bar; the parts on either side grow and shrink.
`remember_split` keeps the sizes in a field, so the app can save them with its settings:

```cpp
struct SplitShowcase {
    core::Field<ui::TextArea<>> outline{{.value = "Drag the bar\nbetween the panes.", .rows = 5}};
    core::Field<ui::TextArea<>> body{{.value = "The user's sizes are saved in a field.", .rows = 5}};
    core::Field<ui::SplitSizes> sizes{};

    void view(app::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.remember_split(sizes);
            vb.widget(outline);
            vb.handle();
            vb.widget(body);
        });
    }
};
```

<img src="../../screenshots/split.svg" alt="Two text areas side by side with a drag bar between them" width="480"/>

`ui::SplitSizes` holds one `std::vector<float> value`: the parts' sizes along the split.
Leave it empty the first time. Once the user drags, it holds their sizes, and a split
built from it starts where they left it.
Call `remember_split` inside the row or column it belongs to. Without a field:
`remember_split({1, 3}, changed)` gives the parts' shares at first, and `changed` hears the user's sizes.

From Python, `split` places the parts and the bars between them:

```python
vb.split([lambda: vb.tree(self.files), lambda: vb.code_editor(self.text)],
         sizes=[1, 3], on_resize=self.keep_sizes)
```

`sizes` are shares (any numbers above 0), `on_resize` gets the sizes once the user moved a bar,
and `vertical=True` puts the parts one above the other. A part given as `(flag, function)` is there,
with its bar, while `flag` is true.

## Showing a section only when

`vb.visible_if(flag, fn)` leaves what `fn` places out of the layout while `flag` is false,
like Qt's `setVisible(false)`: it takes no space, so the widgets around it close the gap,
and it is not painted, takes no click and is skipped by Tab.
A hidden widget that has the focus loses it.
The flag is a bool `Field`, a `Derived<bool>` or a checkbox. The widgets stay as they are, so
what was typed in them is still there when the flag turns true.
`vb.widget(x).visible(flag)` does the same for one widget.

```cpp
struct Debugger {
    core::Field<bool> has_filters{false};
    core::Field<ui::Button> run{{"Run"}};
    core::Field<ui::Checkbox> uncaught{{.checked = true, .label = "Uncaught exceptions"}};

    void view(app::ViewBuilder& vb) {
        vb.widget(run);
        vb.visible_if(has_filters, [&] { vb.widget(uncaught); });
    }
};
```

In a split, a hidden pane takes a handle with it: the shown panes keep exactly one handle between
each two, and none dangles at an edge. The other panes share the space, also when the user had
dragged or restored their sizes; the hidden pane keeps its size for when it returns.
While a pane of a split is hidden, its handles cannot be dragged.

The same holds in a scroll view, a tab page or a dock panel: `visible_if` there hides one widget
or section of the content. It does not hide a dock panel or a tab itself; use the dock's and the
tabs' own calls for that. On `vb.layers`, a hidden layer leaves the later ones where they were.
A hidden widget is also left out of the accessibility tree and its shortcut does nothing; a popup
opened for it does not show.

## A layout that depends on the room

`vb.measured(on_width, fn)` is a column whose width the app is told, in points: with the first
frame, then each time it has changed, once a frame at most. The app sets a field, and the next frame
shows the layout that goes with it.

```cpp
struct Mail {
    core::Field<std::string> list{"..."}, message{"..."};
    core::Field<bool> wide{true};

    void view(app::ViewBuilder& vb) {
        vb.measured([this](float width) { wide.set(width >= 600); }, [&] {
            vb.widget(list);
            vb.visible_if(wide, [&] { vb.widget(message); });
        });
    }
};
```

```python
vb.measured(lambda width: self.wide.set(width >= 600), self.parts)
```

The width is that of the column: all the room in a stack, but in a row only what its content takes, unless that
stretches. When a layout changes the width that chose it,
and so goes back and forth, the column is told a few times and then left as it is.

## See also

- [Groups, sections and bars](frames.md): containers with a look of their own.
- [Docking](../docking.md): splits the user rearranges, with tabs and floating panels.
