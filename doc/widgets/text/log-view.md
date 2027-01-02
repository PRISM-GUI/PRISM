# Log view

`vb.log_view(doc)` shows a log or a program's output: read-only, mono, one line per row, no wrapping.
Lines can carry colours and links.
The view follows the end of the log while you are looking at the end.
Scroll up and it stays where you left it.

```cpp
#include <prism/text/ansi.hpp>

struct Build {
    text::Document log;
    text::AnsiDecoder decoder;   // one per stream: a colour carries from line to line
    core::Field<ui::Label<>> opened{{"Nothing opened"}};

    Build() {
        log.set_link_click([this](const text::Document&, const std::string& target) {
            opened.set({"Open " + target});
        });
    }

    void output(std::string_view raw_line) {
        log.append({decoder.line(raw_line)}, 5000);   // keep the last 5000 lines
    }

    void view(app::ViewBuilder& vb) {
        vb.log_view(log);
        vb.widget(opened);
    }
};
```

## Feeding it

- `AnsiDecoder::line(raw)` turns one line of terminal output into its text and spans.
  It reads colours, of the text and behind it, looks (SGR) and links (OSC 8).
  Every other escape code is dropped.
- `Document::append(lines, max_lines)` adds lines at the end.
  With `max_lines` above zero, the oldest lines are dropped from the top to stay within it.
  An append is not an undo step.
- `Document::clear()` empties the log.

A line can also be made by hand: a `text::AnsiLine` is its text and `text::Span`s,
for instance `Style::ansi_red` over a word, or `Style::link` with a `target`.
The colours come from the theme (`Theme::terminal`, sixteen colours),
so a dark and a light theme each get colours that read well.

## Links

`Document::set_link_click(fn)` makes the links in the log clickable.
`fn` gets the document and the link's target.
A press and release on a link, without moving the pointer, calls it, and the caret does not move.
Dragging from a link selects text as usual.
The pointer is a hand over a link.
Without a link click, a click on a web link opens it in the browser, and one on any other link places the caret.

## Following the end

The view is `text_editor` with `read_only`, `Mono`, `wrap = false`, `line_numbers = false`
and `ViewOptions::follow_tail = true`.
`follow_tail` works on any `text_view` too.

- At the bottom, appended lines keep the view at the bottom.
- Scrolled up, the view stays on the same text, even when appends drop lines from the top.
  If the text it was showing is itself dropped, it stops at the top.

## Find

Like a read-only `code_editor`, a log view has the find bar: Ctrl+F, F3, and the case, whole word and
fuzzy toggles, without the replace row (see [Find and replace](find.md)).
`.find({.fuzzy = true})` starts with the fuzzy (typo-tolerant) toggle on; in Python, `vb.log_view(doc, fuzzy=True)`.

## In Python

```python
class Log(prism.Model):
    doc = prism.document()

    def __init__(self):
        super().__init__()
        self.decoder = prism.AnsiDecoder()
        self.doc.set_link_click(lambda target: print("open", target))
        self.doc.append([self.decoder.line("\x1b[31merror\x1b[0m in a.c:1")], max_lines=5000)

    def view(self, vb):
        vb.log_view(self.doc, rows=10)
```
