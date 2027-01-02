# Text area

A text area holds a few lines of text: a note, a message, a small script.
Long lines wrap, and a scrollbar appears when the text is taller than the area.

```cpp
struct Note {
    core::Field<ui::TextArea<>> body{{.placeholder = "Write here", .rows = 8}};
    core::Field<ui::TextArea<>> license{{.value = "MIT License...", .rows = 4,
                                         .read_only = true, .font = render::FontRole::Ui}};

    void view(app::ViewBuilder& vb) { vb.vstack(body, license); }
};
```

The [text field page](text-field.md) shows a text area in its screenshot.

## `ui::TextArea<T>`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `value` | `T` | `""` | the text; lines are apart by `'\n'` |
| `placeholder` | `std::string` | `""` | shown greyed while it is empty |
| `max_length` | `std::size_t` | `0` | the most characters it takes; `0`: no limit |
| `rows` | `std::size_t` | `6` | how many lines tall it is |
| `highlights` | `std::vector<ui::TextRange>` | none | byte ranges drawn behind the text, such as search hits |
| `read_only` | `bool` | `false` | the user can select and copy, not change |
| `font` | `render::FontRole` | `Mono` | `Mono` for code, `Ui` for prose |
| `max_rows` | `std::size_t` | `0` | above `rows`: it grows with its text up to this many lines, then scrolls |

A `ui::TextRange` is `{begin, end}`, in bytes of `value`.

## Using it

Everything a [text field](text-field.md) does, plus:

- Enter starts a new line. Up and Down move between lines.
- A paragraph that starts in Hebrew or Arabic is right-aligned, and its wrapped lines keep its
  direction.
- Every edit notifies.

## A message box

A chat or a comment is sent with Enter. These hooks (`prism/ui/text_input_hooks.hpp`) work on a
text field and on a text area; each lasts as long as the `Connection` it returns.

```cpp
core::Field<ui::TextArea<>> message{{.rows = 1, .font = render::FontRole::Ui, .max_rows = 8}};

auto sent = ui::on_text_submit(&message, [](std::string_view text) { send(text); });
auto pasted = ui::on_paste_image(&message, [](const input::PasteImage& image) {
    attach(image.mime, image.data);   // "image/png" and the file's bytes
});
auto dropped = ui::on_files_dropped(&message, [](const std::vector<std::string>& paths) {
    for (const auto& path : paths) attach_file(path);
});
auto copied = ui::on_paste_files(&message, [](const std::vector<std::string>& paths) {
    for (const auto& path : paths) attach_file(path);
});
```

- With `on_text_submit`, Enter calls it and Shift+Enter starts a new line.
- `on_paste_image` gets a picture copied from another app (a screenshot, say). The area holds only
  text, so without this hook pasting a picture does nothing. A clipboard with text pastes its text.
- `on_files_dropped` gets the paths of files dropped on the area from a file manager; the text is left
  as it is. The window's own drop callback still hears every drop. A password field has neither hook.
- `on_paste_files` gets the paths of files copied in a file manager and pasted with Cmd/Ctrl+V; the
  text is left as it is. Without this hook, their paths are pasted as text.
  The SDL backend reads `text/uri-list` (Linux, X11 and Wayland), the file URLs of the macOS
  pasteboard and `CF_HDROP` on Windows.
- `ui::drop_files_on(&message, paths)` drops files on the area's widget as if from a file manager:
  a test of the drop hook needs no window.
- `on_text_key` sees Up, Down, Page Up and Page Down first: it can drive a list of suggestions.
  `ui::HookedKeys::Arrows` as its last argument leaves it the two arrows only.
- `on_text_caret` tells the text and the caret after each edit or move of the user's: a completion learns
  which word is being typed. `place_text_caret(&message, text, at)`, called just before setting that text,
  puts the caret at `at` instead of its end.

## Text area or document?

A text area keeps its whole text in one string, and lays out every line.
That is right for a form. For a file, a log or a long note, use a `text::Document` with
[a text view or an editor](../text.md): it lays out only what is on screen, so a
100,000-line file types as fast as a ten-line one.

## See also

- [Text field](text-field.md), for one line.
- [Text and code](../text.md), for documents, code and Markdown.
