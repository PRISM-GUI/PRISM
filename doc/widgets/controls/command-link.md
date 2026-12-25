# Command link

A command link is a line to click: an icon, what it does, a note, and its key on
the right. A few of them one above another make a page of things to do, such as
the first page of an application.

```cpp
struct StartPage {
    core::Field<ui::CommandLink> open{{.text = "Open a File", .note = "text, pictures", .keys = "Ctrl+O"}};
    core::Field<ui::CommandLink> find{{.text = "Find in Files", .keys = "Ctrl+Shift+F"}};

    void view(app::ViewBuilder& vb) { vb.vstack(open, find); }
};
```

## `ui::CommandLink`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `text` | `std::string` | `""` | what it does |
| `note` | `std::string` | `""` | more about it, in muted text; cut first when there is no room |
| `keys` | `std::string` | `""` | its shortcut, shown only: the menu or the button that has it listens to it |
| `icon` | `std::shared_ptr<const render::Image>` | none | drawn before the text, 16 pixels square |
| `glyph` | `std::string` | `""` | without `icon`: a character of an icon font, drawn in its place |
| `click_count` | `std::uint64_t` | `0` | counts the clicks; each one notifies |

## Using it

- A click anywhere on the line counts, as does Enter or Space while it has the
  focus.
- It takes the width there is, up to 560 pixels.

## See also

- [Link](link.md), to open a web address. [Button](button.md), for one action
  beside a form.
