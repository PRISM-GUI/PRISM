# Markdown and rich text

A `text::Document` holds rich text as well as code: headings, lists, quotes, code blocks,
tables, and bold, italic, code and link spans.
PRISM reads it from Markdown and writes it back.

```cpp
struct RichText {
    text::Document notes{"Release notes\n"
                         "PRISM shows documents as rich text.\n"
                         "Headings, lists and bold text\n"
                         "come from the document's blocks and spans."};

    RichText() {
        notes.set_kind(0, text::BlockKind::heading, 1);
        notes.style({{1, 0}, {1, 5}}, text::Style::strong);
        notes.set_kind(2, text::BlockKind::bullet, 0, "•");
        notes.set_kind(3, text::BlockKind::bullet, 0, "•");
    }

    void view(app::ViewBuilder& vb) { vb.text_view(notes); }
};
```

<img src="../screenshots/rich_text.svg" alt="A heading, a paragraph with a bold word, and two bullet items" width="420"/>

Rich text is drawn in real Noto Sans Bold and Italic faces, not slanted or thickened copies.

## From and to Markdown

```cpp
#include <prism/text/markdown.hpp>
#include <prism/text/to_markdown.hpp>

text::Document readme = text::markdown(source);   // GitHub-flavoured Markdown
std::string back = text::to_markdown(readme);     // and back, tables included
```

`text::markdown` uses cmark-gfm, GitHub's own parser: tables, strikethrough, autolinks and
task lists work. Each heading, paragraph, quote, list item, code line, rule and table row
becomes a block; emphasis, strong, code, links and strikethrough become spans.

Markdown support is opt-in, like HTTP: it is built when Meson finds or fetches cmark-gfm
(`-Dmarkdown=auto`, the default). Link your program with the `prism_markdown_dep` dependency.
A hard line break starts a new line. A table's columns are as wide as their widest cell;
when the table is wider than the view, the long cells wrap in their column.

GitHub's alerts (`> [!NOTE]`) and footnotes are read, and the HTML a README uses: headings, lists, tables,
`<details>` (closed until a press on its summary, or `<details open>`), links, `<br>`, `<kbd>` and the like, and
`align="center"` or `"right"`, of a table's cell too, and `data-tone` (below). An unknown tag stays as text, so `std::vector<int>` written without backticks keeps its `<int>`.

### Blocks on a tone

A `<div data-tone="...">` puts the blocks inside it on a pale background of a theme's tone, one rounded box over the
whole run; its text keeps off the box's sides. The tones are those of a tab's mark and a tree's icon: `info`,
`warning`, `error`, `added`, `modified`, `deleted`, `muted`. With `align="right"` too, a chat's own messages
stand apart from the answers while the transcript stays one document, selected and searched across messages:

```python
transcript.set_text(
    '<div data-tone="info" align="right">\n\nWhy does the build fail?\n\n</div>\n\n'
    "The linker finds `fmt` from Homebrew.\n\n"
    '<div data-tone="muted">\n\n*Thinking:* the ABI differs.\n\n</div>\n',
    markdown=True)
```

Leave a blank line after the opening tag and before the closing one, so that the Markdown between is read as
Markdown. An inner `<div>` keeps the tone around it; a tone the page does not know is none. `align` moves
paragraphs and headings; lists, quotes and code stay on the left.

### Chat bubbles

`data-bubble="right"` (or `"left"`) makes the `<div>` a chat's bubble: a rounded box only as wide as its widest
line, up to a maximum, standing on that side, its text on the left inside it. The blocks of one `<div>` are one box,
a fence included. `data-time` writes a small, dim time in the box's bottom right corner, beside the last line when
there is room, else under it; a copy of the text leaves it out. Two bubbles one after the other stay two boxes, a
little apart; further apart when the side changes.

```python
transcript.set_text(
    '<div data-bubble="right" data-tone="info" data-time="14:02">\n\nWhy does the build fail on Windows?\n\n</div>\n\n'
    '<div data-bubble="left" data-time="14:03">\n\nThe linker cannot find `SDL3.lib`.\n\n</div>\n',
    markdown=True)
```

<img src="../screenshots/chat.svg" alt="A chat: questions in blue bubbles on the right, one holding a code block, a tool's output on a grey card, an answer in a grey bubble on the left, each bubble with its time in its corner" width="440"/>

| Attribute | Says | Default |
|---|---|---|
| `data-bubble` | `right` or `left`: the side it stands on | none: not a bubble |
| `data-max-width` | the widest it grows, a share of the column (`75%`) or in pixels (`420`) | `75%` |
| `data-time` (or `data-meta`) | the small text in its bottom right corner | none |
| `data-tone` | its colour, as above; without it, the theme's surface | |

Sizes follow the text's: corners rounded by 0.6em, the text 0.6em off the box's sides and 0.4em off its top
and bottom, the time at 0.8 of the text's size. A transcript set again with one more message lays out only the
blocks that changed, so a view following its tail (`follow_tail=True`) stays smooth over thousands of messages.

A toned `<div>` without `data-bubble` is a card across the column, rounded the same way: a tool's output, a shell
session. A fence in a toned `<div>` or a bubble stays in its box, inside its sides, and does not end it.

Code blocks are coloured by the language after their fence. Each fence is a box of its own, even with the next
one right below it. A shell's fence (`bash`, `sh`, `zsh`, `shell`) colours options (`-x`, `--name`),
variables (`$HOME`, `${X:-1}`), joints (`|`, `&&`, `||`) and redirections (`>`, `>>`, `2>&1`); with KDE's
definitions loaded (`syntax_folder`), their Bash definition does it. In a `<div data-tone="muted">`, a fence's
background takes the tone: a command's output set apart from the command.

### Images

An image is a span (`Style::image`) over its alt text, or over its file's name when it has none. The text shows
until your program gives the picture. PRISM reads no file and no web address by itself: anybody can write a page,
so your program decides what to load.

```cpp
#include <prism/render/image_decoder.hpp>

text::Document readme = text::markdown(source);
for (const std::string& address : readme.images())        // each once, as written
    if (auto image = render::load_image(folder / address))
        readme.set_picture(address, {*image});
```

A GIF or an animated PNG plays when its frames are given too, as `Picture::moving`:
`std::make_shared<render::MovingPicture>(*render::open_animation(bytes))` (`prism/render/image_decoder.hpp`).
It costs nothing while it is out of sight. Of an animated WebP the first picture is shown;
`Picture::first_of_many` puts a note on it that says so, and `render::is_animated(bytes)` tells which files need it.
Python's `set_image` does all of this by itself.

A picture is as large as its pixels, or as the page's `width` and `height` ask, and never wider than the view.
Give a `scale` of 2 with one made twice as large, so that it is sharp on a dense screen. Pictures stay for the
texts you `reset` the document to later, such as a preview written again at each key. One that arrives late does not
move the lines you are reading.

A picture among words stands on the bottom of its line. Give a formula's its `depth`, how far it goes below the line the letters
stand on, and the line makes room for it: a fraction is then level with the words around it.

A page may have an image for light and one for dark themes: a `<picture>` with `prefers-color-scheme` sources, or two
images whose addresses end with `#gh-light-mode-only` and `#gh-dark-mode-only`. `images()` gives both addresses, and
each view shows the one of its theme.

## Editing rich text

`vb.text_editor(doc, {.rich = true})` edits rich text:

| Keys | Do |
|---|---|
| Ctrl+B, Ctrl+I, Ctrl+E | bold, italic or code on the selection, or the word at the caret; again to take it off |
| `# ` at a paragraph's start | a heading (`## ` for a level-2 heading, and so on) |
| `- ` | a bullet item |
| `1. ` | a numbered item |
| `> ` | a quote |
| Enter in a list item | the next item; Enter on an empty item leaves the list |
| Backspace at a block's start | the block becomes a paragraph again |

The [gallery's Document tab](https://prism-gui.github.io/PRISM/widget_gallery.html) shows
Markdown on the left and the rendering on the right, each editable and each following the
other: the source is a code editor, the rendering a rich editor, and `to_markdown` writes one
into the other.

## See also

- [The document](text/document.md): blocks, kinds and styles.
- [Views and editors](text/views-and-editors.md).
