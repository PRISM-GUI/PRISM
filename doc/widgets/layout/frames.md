# Groups, sections and bars

Four containers have a look of their own.
A group outlines widgets that belong together. A section folds away.
A toolbar and a status bar run across the window.

```cpp
struct Containers {
    core::Field<ui::Checkbox> wrap{{.checked = true, .label = "Wrap long lines"}};
    core::Field<ui::SpinBox<int>> tab_width{{.value = 4, .min = 1, .max = 8}};
    core::Field<ui::Expander> advanced{{.title = "Advanced", .open = true}};
    core::Field<ui::Checkbox> verbose{{.label = "Verbose log"}};

    void view(app::ViewBuilder& vb) {
        vb.group("Editor", [&] {
            vb.widget(wrap);
            vb.widget(tab_width);
        });
        vb.section(advanced, [&](app::ViewBuilder& inner) { inner.widget(verbose); });
    }
};
```

<img src="../../screenshots/containers.svg" alt="An outlined Editor group with two settings, and an open Advanced section below" width="320"/>

## Group

`vb.group(title, fn)` draws an outline with `title` on it, around what `fn` places,
in a column.

## Section

`vb.section(expander, build)` shows a header with an arrow and a title.
A click on it, or Space or Enter while it has the focus, opens or folds the section.
What `build` places exists only while the section is open: folded widgets take no focus
and no clicks.

`ui::Expander` is the header's field:

| Member | Type | Default | Meaning |
|---|---|---|---|
| `title` | `std::string` | `""` | the header's text |
| `open` | `bool` | `false` | whether the content shows |

Set `open` from code to open or fold it. Keep the field in the settings to remember it.

## Part

A part is one of several on a page among which the user chooses: the cells of a notebook,
the steps of a recipe. Its outline shows where it begins and ends.

```cpp
struct Step {
    core::Field<bool> chosen{true};
    core::Field<std::string> number{"[1]"};
    core::Field<ui::TextArea<>> words{{.value = "Mix, then wait an hour."}};
    core::Field<ui::Button> up{{.text = "Up", .flat = true}}, down{{.text = "Down", .flat = true}};

    void view(app::ViewBuilder& vb) {
        vb.with_corner(
            [&] {
                vb.part([&] { vb.widget(words); })
                    .chosen(chosen)
                    .note(number)
                    .on_press([this](int) { chosen.set(true); });
            },
            [&] { vb.visible_if(chosen, [&] { vb.card([&] { vb.hstack(up, down); }); }); });
    }
};
```

| Call | Does |
|---|---|
| `vb.part(fn)` | outlines what `fn` places, a column |
| `.chosen(flag)` | a bar on its left edge while the `Field<bool>` or `Derived<bool>` is true |
| `.note(text)` | a few characters of a `Field<std::string>` in a margin on its left |
| `.on_press(fn)` | `fn(clicks)` after each press in it, whatever it landed on; `2` for a double click |
| `.reveal(asked)` | each change of a `Field<int>`, a count, scrolls the page to the part, to its top when it is taller than the page |
| `vb.with_corner(fn, over)` | what `fn` places, and what `over` places in its top right corner |

The widget under the pointer has the press first: a double click in a text still chooses a word.

In Python: `vb.part(fn, chosen=field, note=field, on_press=call, reveal=field)` and `vb.with_corner(fn, over)`.

## Floating bar

Tools over what they act on: the steps of a debugger over the code, the zoom over a map. The bar lies in the middle at
the top. The user drags it elsewhere by its grip, and a double click on the grip brings it back.

```cpp
struct Player {
    core::Field<ui::FloatingBar> bar{{.shown = false}};
    core::Field<ui::TextArea<>> script{{.value = "Act one."}};
    core::Field<ui::Button> play{{.text = "Play", .flat = true}}, stop{{.text = "Stop", .flat = true}};

    void view(app::ViewBuilder& vb) {
        vb.with_bar(bar, [&] { vb.widget(script); }, [&] { vb.widget(play); vb.widget(stop); });
    }
};
```

| Member | Type | Default | Meaning |
|---|---|---|---|
| `shown` | `bool` | `true` | whether it is there |
| `across` | `float` | `0.5` | 0 against the left, 1 against the right |
| `down` | `float` | `0` | 0 at the top, 1 at the bottom |

The place is a share of the room around the bar, so it stays inside whatever size the window takes. Keep the field in the
settings to remember it.

In Python: `bar = prism.floating_bar(shown=False)`, then `vb.with_bar(self.bar, fn, over)`. `bar.value` shows or hides it,
`bar.place` is `(across, down)`.

## Toolbar and status bar

```cpp
struct MenuShowcase {
    core::Field<ui::Menu> file{{.title = "&File", .items = {
        {.text = "&Open…", .shortcut = {input::keys::o, input::mods::ctrl}},
        {.text = "&Save", .shortcut = {input::keys::s, input::mods::ctrl}},
        {.separator = true},
        {.text = "&Word wrap", .checked = true},
    }}};
    core::Field<ui::Menu> edit{{.title = "&Edit", .items = {{"Undo"}, {"Redo"}}}};
    core::Field<ui::Button> open{{.text = "Open", .primary = false}};
    core::Field<ui::Button> bold{{.text = "Bold", .checked = false}};
    core::Field<ui::TextArea<>> body{{.value = "Alt+F opens the File menu.", .rows = 3}};
    core::Field<ui::Label<>> status{{"Ready"}};

    void view(app::ViewBuilder& vb) {
        vb.hstack([&] { vb.widget(file); vb.widget(edit); vb.spacer(); });
        vb.toolbar([&] { vb.widget(open); vb.widget(bold); vb.spacer(); });
        vb.widget(body);
        vb.status_bar([&] { vb.widget(status); vb.spacer(); });
    }
};
```

<img src="../../screenshots/menus.svg" alt="A menu bar, a toolbar with Open and Bold, a text area and a status bar reading Ready" width="420"/>

| Call | Draws |
|---|---|
| `vb.toolbar(fn)` | a row of tools on the window's chrome color; toggle buttons in it stay pressed |
| `vb.status_bar(fn)` | a row of short status texts, usually last in the window |

Both are rows: end them with a `spacer()` to keep their content left.
A [block](../../concepts/blocks.md) placed in a bar lays out along the bar's row.

## See also

- [Rows, columns and splits](stacks.md).
- [Menu](../popups/menu.md): the menu bar above the toolbar.
