# Views and editors

Five calls show a `text::Document`. They differ in whether the user can type, and in how
the text looks.

| Call | Edits | Looks |
|---|---|---|
| `vb.text_view(doc, options)` | no, but selectable | prose: wrapped, proportional font |
| `vb.text_editor(doc, options)` | yes | prose, unless the options say otherwise |
| `vb.code_view(doc, language)` | no, but selectable | code: mono, colors, long lines scroll sideways |
| `vb.code_editor(doc, language)` | yes | code: colors, line numbers, the caret's line shaded, a minimap, brackets matched, Tab indents, completion |
| `vb.log_view(doc)` | no, but selectable | a log: mono, no wrap, coloured lines, clickable links, follows the end; see [Log view](log-view.md) |

```cpp
struct Editor {
    text::Document source{"int main() {}\n"};
    text::Document notes{"Some notes."};
    text::Document readme{"Read only."};

    void view(app::ViewBuilder& vb) {
        vb.code_editor(source, "cpp");
        vb.text_editor(notes, {.rich = true});
        vb.text_view(readme);
    }
};
```

A view or editor fills the space it is given. Inside a scroll area, where there is no space
to fill, give it a height with `.rows(n)`.

## Selecting, copying and links

In all of them a drag selects, a double click takes a word, Ctrl+C copies and Ctrl+F finds. A `text_view` is a page to read:
it shows no caret, and its keys are the window's until something is selected.

| Where | A click on a link | Ctrl+click (Cmd on a Mac) |
|---|---|---|
| a text that cannot be typed in | follows it | follows it |
| a text that can | places the caret | follows it |
| a web address in plain text: a comment, a string, a log | places the caret | opens it in the browser |

`doc.set_link_click(fn)` gets the target of every link of the document clicked, not the addresses in plain text. Without it, only `http` and `https` addresses open, in the
browser: a file, or another program's address, does nothing. While Ctrl is held the address under the pointer is underlined.
Resting on a link shows where it leads.

## The handle

| Method | Does |
|---|---|
| `.rows(n)` | `n` lines tall, instead of filling its space |
| `.grows()` | as tall as its text, whatever is typed: for several in a scroll area, which follows the caret |
| `.highlights(field)` | shades the ranges in a `Field<std::vector<text::Range>>`, as they change: search hits, an error |
| `.complete(source)` | completion from a function or a list of words (editors only); see [Completion](completion.md) |
| `.find(options)` | the find bar starts with these toggles; see [Find and replace](find.md) |
| `.minimap(on)`, `.line_numbers(on)`, `.tinted()` | the view options of the same names, for a code editor |
| `.caret(field)` | the caret or the selection, kept in a `Field<text::Range>` the app reads and sets |
| `.peers(field)` | other people's carets in a [shared text](../../integrations/crdt.md) |
| `.follow_editor()` | a text view that scrolls along with the editor beside it; see [Code](code.md) |
| `.tooltip(text)` | a tooltip |
| `.focus_on_open()` | the focused widget when its popup opens |

## `text::ViewOptions`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `size` | `float` | `14` | the font size, in points |
| `family` | `render::FontRole` | `Ui` | `Ui` for prose with spaced paragraphs, `Mono` for code |
| `wrap` | `bool` | `true` | long lines wrap; `false`: they scroll sideways |
| `padding` | `float` | `8` | space around the text |
| `highlighter` | `const text::Highlighter*` | none | the colors of code; see [Code](code.md) |
| `placeholder` | `std::string` | `""` | shown greyed while the document is empty |
| `line_numbers` | `bool` | `false` | a gutter numbering the blocks. A code editor has one: `vb.code_editor(doc).line_numbers(false)` leaves it out, for a line to type a command in |
| `current_line` | `bool` | `false` | the caret's line shaded |
| `minimap` | `bool` | `false` | the whole document, shrunk, in a column on the right |
| `tinted` | `bool` | `false` | on the theme's background for code, apart from the page around it: `vb.code_editor(doc).tinted()` |
| `follow_tail` | `bool` | `false` | text added while the view is at the bottom keeps it there, wrapped text included (a chat transcript); scrolling up stops that until the user scrolls back down. In Python: `vb.text_view(h, follow_tail=True)`. See [Log view](log-view.md) |

## `text::EditorOptions`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `view` | `text::ViewOptions` | | how it looks |
| `read_only` | `bool` | `false` | selectable and copyable, not changed |
| `page` | `bool` | `false` | with `read_only`, a page to read: what `vb.text_view` uses |
| `tab_inserts` | `bool` | `false` | Tab types an indent instead of moving the focus, or indents the lines selected |
| `auto_indent` | `bool` | `false` | Enter keeps the line's margin, one step deeper after a bracket or a colon |
| `close_pairs` | `bool` | `false` | a bracket or a quote typed brings the one that closes it |
| `match_brackets` | `bool` | `false` | the bracket at the caret and its match are highlighted |
| `rich` | `bool` | `false` | rich-text keys and shortcuts; see [Markdown and rich text](../documents.md) |
| `complete` | `text::Completer` | none | what could go at the caret; none: no completion |

`code_editor(doc, language)` is `text_editor` with `Mono`, no wrap, the language's colors,
line numbers, the current line, the minimap, `tab_inserts`, `auto_indent`, `close_pairs`, `match_brackets`,
and completion from the language's keywords and the file's words.
For anything else, call `text_editor` with your own options.

## Using an editor

- Typing, selection, clipboard and input methods work as in a [text field](../controls/text-field.md).
- Ctrl+Z undoes and puts the caret back where the change was; Ctrl+Y or Ctrl+Shift+Z redoes.
  Typing between pauses undoes as one step.
- Page Up and Page Down move by a screen.
- In a code editor: Tab and Shift+Tab indent and unindent, Enter keeps the indent, and the
  caret beside a bracket shows its match.
- The minimap: drag its band to scroll, or click elsewhere in it to jump there.
- A click focuses the editor; so does Tab, except in a code editor, where Tab indents.

Every edit notifies the document's `on_change()`.

## See also

- [The document](document.md), [Code and syntax colors](code.md), [Find and replace](find.md).
