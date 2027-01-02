# Text field

A text field holds one line of text the user types: a name, a search, a path.
`ui::Password<>` is the same field with its text shown as dots.

```cpp
struct TextInputs {
    core::Field<ui::TextField<>> name{{.value = "ada", .placeholder = "Name"}};
    core::Field<ui::Password<>> secret{{.value = "hunter2", .placeholder = "Password"}};
    core::Field<ui::ComboBox> fruit{{.value = "Ap", .placeholder = "Fruit",
                                     .options = {"Apple", "Apricot", "Banana"}}};
    core::Field<ui::TextArea<>> notes{{.value = "Several lines\nof editable text.", .rows = 3}};

    void view(app::ViewBuilder& vb) { vb.vstack(name, secret, fruit, notes); }
};
```

<img src="../../screenshots/text_inputs.svg" alt="A text field holding ada, a password field showing dots, a combo box and a three-line text area" width="360"/>

## `ui::TextField<T>` and `ui::Password<T>`

`T` is the string type, `std::string` by default. Any type that behaves like a string works.

| Member | Type | Default | Meaning |
|---|---|---|---|
| `value` | `T` | `""` | the text |
| `placeholder` | `std::string` | `""` | shown greyed while the field is empty |
| `max_length` | `std::size_t` | `0` | the most characters it takes; `0`: no limit |

`value(name)` reads the text. `set_value(name, "grace")` changes it and keeps the placeholder.

## From a plain string

A plain `Field<std::string>` is a text field with no placeholder:

```cpp
struct Note {
    core::Field<std::string> title{"Untitled"};
    void view(app::ViewBuilder& vb) { vb.widget(title); }
};
```

Put `ui::TextField<>` in the field when it needs a placeholder or a length limit, and
`ui::Label<>` when nobody should type into it.

## Using it

- Typing, Backspace and Delete edit. The caret steps over whole characters: an accent typed
  as a second code point goes with its letter.
- Shift with the arrows, Home or End selects; so do a drag and Shift+click. Ctrl+A selects all.
  A double click selects a word, a triple click everything.
- Ctrl with Left, Right, Backspace or Delete works by word.
- Ctrl+C, Ctrl+X and Ctrl+V copy, cut and paste. Ctrl+Z undoes, Ctrl+Y or Ctrl+Shift+Z redoes.
  On macOS, Cmd takes Ctrl's place, Option works by word, and Cmd+Left and Cmd+Right reach the line's ends.
- Input methods for Chinese, Japanese and Korean work, with the text being composed shown
  in place.
- Hebrew and Arabic read right to left; a field holding such text sits on the right.
- A password field never puts its text on the clipboard, and is one word to these keys and clicks.
- `ui::focus_text(&name)` puts the keyboard in the field, its text selected, from a menu item or a
  shortcut. Called while the field's panel is still closed, it works as soon as the panel shows.
- The first key typed in a field lands after its text. When the program sets the value, the caret
  moves to its end, so typing continues what the program wrote (a palette's `>` prompt).
- Every edit notifies.

A focused text field keeps its own keys: Ctrl+C there copies, even when a menu item has
Ctrl+C as its shortcut.

## Remember what was entered

`ui::keep_history(field, history)` (`#include <prism/ui/text_history.hpp>`) makes a one-line field
the prompt a shell has: Up walks back through what was entered, Down forward, and the line being
typed comes back once the newest is passed. Enter adds the line.

```cpp
struct Prompt {
    core::Field<ui::TextField<>> line{{.placeholder = "Command"}};
    std::shared_ptr<ui::TextHistory> history = std::make_shared<ui::TextHistory>();
    core::Connection kept = ui::keep_history(line, history);

    void view(app::ViewBuilder& vb) { vb.widget(line); }
};
```

What Enter adds is the text the field was submitted with, so an app whose own `on_text_submit`
empties the field (a prompt does) still gets the line remembered. The `Connection` ends the
arrows and Enter alike.

`ui::TextHistory` alone, for another use:

| Call | Does |
|---|---|
| `add(text)` | makes it the newest entry, unless it is empty or the one just before it; 1000 are kept |
| `older(typing)` | the entry before the one shown, or the newest one at first; `typing` is what the field holds, kept as the draft `newer` comes back to |
| `newer(typing)` | the entry after the one shown, or the draft once past the newest |
| `entries()`, `size()` | what is kept, oldest first |

Python: `handle.keep_history(entries=[])` on a text field returns a `Connection`, as `on_key`
does; `entries` are lines from before, oldest first.

## See also

- [Text area](text-area.md), for several lines.
- [Combo box](combo-box.md), for a text with suggestions.
- [Text and code](../text.md), for long documents.
