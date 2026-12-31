# Code and syntax colors

A code editor colors its text by language: keywords, types, strings, numbers, comments.

```cpp
struct Query {
    text::Document sql{"SELECT name, total FROM orders WHERE total > 100;"};

    void view(app::ViewBuilder& vb) { vb.code_editor(sql, "sql"); }
};
```

The [Text and code page](../text.md) shows a C++ editor.

## Built-in languages

`text::language(name)` returns a built-in language by its name or a common alias:
| Language | Names |
|---|---|
| C and C++ | `"cpp"`, `"c++"`, `"cxx"`, `"hpp"`, `"c"`, `"h"` |
| Python | `"python"`, `"py"` |
| SQL | `"sql"`, `"sqlite"` |
| JSON | `"json"` |
| TOML and INI | `"toml"`, `"ini"` |
| Shell | `"shell"`, `"sh"`, `"bash"`, `"zsh"` |
| Diff (each line coloured by how it starts) | `"diff"`, `"patch"` |

A name it does not know gives a language with no rules: plain text.

## The document's language

A document can carry its own language, which every view of it follows: an editor that shows
several documents (a file per tab) sets it when a file opens instead of fixing a language at
build time.

```cpp
sql.set_language("python");   // every code editor showing it recolors, on the next frame
const std::string& name = sql.language();   // "" leaves each view's own language alone
```

`View::highlighter()` tells which rules a view is highlighting by, and
`text::highlighted_spans(doc, block)` gives one block's colored spans as data, for tooling.
From Python: `doc.set_language(name)`, `doc.language`, `doc.highlighted(block)`.

The languages are rules written as data: a list of keywords, a list of types, what a comment
and a string look like. A word followed by `(` is a function call.
Colors follow the theme, so a dark theme never gets a color it cannot show.

After an edit, only the lines whose coloring changed are colored again: typing usually costs
one line. Coloring goes on ahead between frames, so a jump to the end of a long file finds it
done.

## Diagnostics, completion and hover

A language server's answers go on the document, not on one editor: every view of it shows them,
and an editor opened later picks them up.

```cpp
doc.set_marks({{.range = {{2, 4}, {2, 9}}, .kind = text::MarkKind::error, .message = "unknown name"}});
```

A mark is drawn as an underline in its kind's colour (the theme's `error`, `warning` or `info`)
with a dot in the line-number gutter. Marks follow lines added or removed before them; an edit
that touches a mark clears it, since its range no longer means anything.

```cpp
doc.set_completer([&cache](const text::Document&, text::Position at) { return cache.completions(at); });
doc.set_hover([&cache](const text::Document&, text::Position at) { return cache.hover(at); });
doc.set_gutter_hover([&cache](const text::Document&, std::size_t block) { return cache.line_warnings(block); });
doc.jump_to({{block, byte}, {block, end}});   // go-to-definition: every editor selects the name and shows its line
```

Both sources are asked when the editor needs them: the completer when completion opens (typing a
word or Ctrl+Space), the hover source once the pointer has rested on text for half a second. The gutter has a hover
source of its own, asked with the line's block when the pointer rests on the line numbers (a line's
diagnostics); it is shown the same way. A hover card stays while the pointer moves
within the word it was asked about; one longer than it shows scrolls with the wheel. They
must answer at once, so a client that asks a server asynchronously returns what its cache holds
and calls `doc.refresh_completion()` or `doc.refresh_hover()` when the answer arrives; an open
completion list then updates, and the hover is asked again. `doc.caret()` and
`doc.set_caret(...)` move every editor showing the document, and `doc.on_caret()` reports each
move.

The list opens as a word is typed. `doc.set_completes_after({".", "->"})` opens it after these too, for the members of an object: with nothing
typed it is in the order the source gives. It shows eight rows; the wheel and Page Down go through the others.

`doc.set_completion_about(source, text::markdown)` shows beside the list what `source` says of the completion picked, such as its
documentation. `source` answers at once, with nothing when it does not know yet; `doc.refresh_completion_about()` then asks it again.

A completion replaces the word before the caret. One that has `around` replaces that many bytes before and after the caret instead:
`"a-k"` with its quotes, for `"a-key"`.

`doc.on_completing()` (`doc.observe_completing(cb)` in Python) says which completion was taken, just before it is written. What
the observer adds then, the import or the `#include` that the name needs, is one undo step with it.

`doc.focus()` gives the keyboard to the editor: call it when the user opens a file, or they must click before typing.

`doc.jump_to(range)` is for a place the user asked for: a definition, a search hit, an error. It selects the
range, brings its line to the middle of the view (a line already near the middle stays where it is) and
lights it for about a second. `set_caret` only scrolls as far as needed, as typing does.

An F12 menu item needs nothing new: a `vb.menu` entry with `"shortcut": "F12"` runs while the
editor has focus. From Python: `doc.set_marks(...)`, `doc.set_completer(fn)`,
`doc.refresh_completion()`, `doc.set_hover(fn)`, `doc.set_gutter_hover(fn)`, `doc.refresh_hover()`, `doc.caret`,
`doc.set_caret(block, byte)`, `doc.jump_to(block, byte, end=(block, byte))`, `doc.observe_caret(cb)`, and `doc.observe_focus(cb)` when the keyboard comes to it.

## Breakpoints and a paused line

A debugger needs these from the editor: to hear a press on the line numbers, to show
breakpoint dots, to show where execution stopped, to show a library file without letting it be
edited, and to show values beside the lines. A press on the gutter calls the document's
click callback with the line's block and does nothing else (no caret, no selection). Breakpoint marks
are a filled dot (`breakpoint`), a hollow one (`breakpoint_disabled`), a dot with a white "="
inside (`breakpoint_conditional`) or a diamond (`logpoint`), and hide a diagnostic's dot on the same line; an edit above moves
them with their line. A `bookmark` is a ribbon left of the line's number, beside any other mark of the line. An app that keeps its own list reads them back with `doc.gutter_marks()`
or hears of the move through `doc.observe_gutter_marks(fn)` (not called for its own
`set_gutter_marks`). A press below the last line, and the second press of a double click, are not
reported. The paused line is shaded across, gets an arrow in the gutter, and scrolls into
view when set.

`vb.code_editor(doc, language, true)` is a read-only code editor, for a file the debugger stops in
outside the project: highlighting, gutter marks and the paused line as usual; typing, paste, cut
and delete do nothing; the caret, selection, copy, find, scrolling and gutter presses work.

`doc.set_line_notes({{block, text}, ...})` draws a muted note two characters after the end of
each line (after the last row of a wrapped line), clipped at the view's right edge. A note is not
part of the text: it is not selected or copied and moves nothing. Notes on the same line are joined, two spaces apart. Each call replaces all notes and
they do not follow edits, so clear them with `set_line_notes({})` when execution resumes.

A note can carry a tone, `{block, text, ui::Tone::error}`: `normal`, `error`, `warning` and `info`
are the colours of a toned list row, and the default, `muted`, is the theme's note colour. A debugger
shows an exception's text on the line it was raised on in the error colour.
Notes joined on one line are drawn in the most severe of their tones: error, warning, info, normal, muted.

```cpp
doc.set_gutter_click([&](const text::Document&, std::size_t block) { toggle(block); doc.set_gutter_marks(dots()); });
doc.set_paused_line(12);            // execution stopped on line 13
doc.set_paused_line(std::nullopt);  // running again
```

From Python:

```python
conditions = {}   # tag -> the breakpoint's condition; the tag is the app's own id

def toggle(block):
    now = {b: tag for b, _, tag in doc.gutter_marks()}   # read, not remembered: edits move the dots
    if block in now:
        conditions.pop(now[block], None)
    else:
        tag = next_tag()
        conditions[tag] = None
        now[block] = tag
    doc.set_gutter_marks([(b, "breakpoint", tag) for b, tag in sorted(now.items())])

def moved(marks):   # after an edit: the dots that survive, each with its own tag
    alive = {tag for _, _, tag in marks}
    for tag in set(conditions) - alive:
        del conditions[tag]

doc.observe_gutter_marks(moved)

doc.set_gutter_click(toggle)
doc.set_paused_line(12)
```

A mark is `(block, kind)` or `(block, kind, tag)`, the tag an int of the app's choosing (for a
condition or a log message kept per breakpoint). The tag travels with its dot through every edit
(lines inserted above, a line split or joined) and is gone only with the dot. Give each dot its own tag: two with one tag are kept, and the app cannot tell them apart. When an edit joins lines, the joined line keeps the upper line's mark, unless the edit began at the start of the upper line (a whole line deleted): then it keeps the lower line's, and the paused line follows the same rule. `gutter_marks()` and
the observer always give triples: the tag is `None` when the app gave none. In C++ it is
`GutterMark::tag`, a `std::optional<std::int64_t>`.

Inline values while paused, a read-only editor for a library file, and the other mark kinds:

```python
doc.set_line_notes([(11, "x = 42"), (12, "ValueError: bad", "error")])   # on each stop
doc.set_line_notes([])                                                       # on resume
doc.set_gutter_marks([(3, "breakpoint-conditional"), (7, "logpoint")])

vb.code_editor(library_doc, "python", read_only=True)
```

## Changed lines

What changed since the last commit goes on the document too, as bars in the line-number gutter:
green beside added lines, blue beside modified ones, a red notch where lines were deleted.

```cpp
doc.set_line_changes({{.first = 4, .count = 2, .kind = text::LineChangeKind::added},
                      {.first = 9, .count = 0, .kind = text::LineChangeKind::deleted}});
```

A deletion has no lines left to mark, so its count is 0 and the notch sits above block `first`.
The colours are the theme's `line_added`, `line_modified` and `line_deleted`. From Python:
`doc.set_line_changes([(4, 2, "added"), (9, 0, "deleted")])`.

## Lines tests ran

Test coverage colours the line numbers: green for a line a test ran, red with a stripe at the
gutter's edge for one no test did. Lines not given, such as blanks and comments, stay plain.

```cpp
doc.set_line_coverage({{.block = 3, .covered = true}, {.block = 4, .covered = false}});
```

Edits move them with their lines, and an edited line loses its own. The colours are the theme's
`line_added` and `line_deleted`. From Python: `doc.set_line_coverage(covered=[3], missed=[4])`.

## Who wrote each line

`set_margin_texts` adds a column of short, muted texts left of the line numbers, as `git blame` in other
editors. Each is for a range of lines. Neighbours that say the same show it once, at the first of their lines in sight.

```cpp
doc.set_margin_texts({{.first = 0, .count = 12, .text = "Ann, 3 days ago", .tooltip = "fix: the empty file"},
                      {.first = 12, .count = 1, .text = "Bo, May 2025"}});
doc.set_margin_click([&](const text::Document&, std::size_t block) { show_commit_of(block); });
```

```python
doc.set_margin_texts([(0, 12, "Ann, 3 days ago", "fix: the empty file"), (12, 1, "Bo, May 2025")])
doc.set_margin_click(lambda block: show_commit_of(block))
doc.set_margin_texts([])   # no column
```

The column is as wide as the longest text, 30 characters at most (`limit`); a longer one ends with "…", and the
pointer resting on it shows it whole when it has no tooltip. Edits move them with their lines, and a new line has none.

## Hints within the lines

`set_inlay_hints` shows small, muted texts between the letters of a line: the type of a variable, the name of an
argument. A language server gives them (`textDocument/inlayHint`).

```cpp
doc.set_inlay_hints({{.at = {0, 5}, .text = ": int"}, {.at = {3, 9}, .text = "width: "}});
```

```python
doc.set_inlay_hints([(0, 5, ": int"), (3, 9, "width: ")])   # (line, byte, text)
```

They are no part of the text. The caret passes one in a single step and stands before it, and a selection, a copy and
the find do not see it. A line wraps with its hints. Write the spaces around a hint in its text.

Each call replaces all of them. Edits move them, and erasing the text around one takes it away, so they stay right
until the server's next answer. Setting them does not fire `on_change`.

## Colours of a language server

The language colours by the look of the text: it cannot tell a parameter from a global. A language server can
(`textDocument/semanticTokens`). `set_semantic_spans` lays its colours over the language's.

```cpp
doc.set_semantic_spans({{.block = 0, .begin = 4, .end = 8, .style = text::Style::function}});
```

```python
doc.set_semantic_spans([(0, 4, 8, "function"), (3, 0, 5, "type")])   # (line, begin, end, style), in bytes
```

The style names are those `highlighted` gives: `"keyword"`, `"type"`, `"function"`, `"number"`... An unknown one is a
`ValueError`. Where a span is, its colour wins; an italic comment stays italic. `highlighted`, folding, brackets and the
find do not know of them.

Each call replaces all of them, and an empty list clears them. Edits move them, and one whose text is changed goes away
until the next answer. Only the lines in sight are laid out again, so a long file may have tens of thousands.

## A preview beside the editor

`vb.previewed_editor(doc, language, shown, preview)` is a code editor with a preview of its text
beside it, in a split: what `preview` builds while `shown` is true, such as a Markdown rendering
or a graph. A **Preview** button in the editor's top right corner shows or hides it. The editor
stays the same widget either way: its caret, selection and scroll stay. A last argument gives the
button another word (`"PDF"`); an empty one leaves it out, for a preview that the program itself
opens and closes through `shown`.

```cpp
struct Note {
    text::Document source{"# Title\n\nSome text"};
    text::Document rendered = text::markdown("# Title\n\nSome text");
    Field<bool> preview{true};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.previewed_editor(source, "markdown", preview,
                            [&](WidgetTree::ViewBuilder& p) { p.text_view(rendered).follow_editor(); });
    }
};
```

The app renders the preview again as the source changes, for example after a pause in typing.
`.follow_editor()` scrolls a text view in the preview along with the editor: to the block made
from the editor's top line, by each block's `source_line`, which `text::markdown` sets. Scrolled
by the user, the preview stays there until the editor scrolls again. A document without source
lines follows line for line.

In Python: `vb.code_editor(h, "markdown", preview=lambda p: p.text_view(r, follow_editor=True),
preview_shown=True)`, where `preview_shown` is a `prism.field(bool)` or where it starts, and
`preview_button=` the button's word.

## KDE syntax definitions

A folder of KDE syntax definitions (the `*.xml` files of KSyntaxHighlighting, the set KDE's
editors use) adds a language per file. PRISM reads them as they are; the keyword, string,
comment and other styles map onto PRISM's own, so the theme colors them. Built with `-Dsyntax`,
which is on by default on a desktop. A rule the regular-expression engine cannot compile is
skipped; the rest of the file still highlights.

In C++, once at startup and before the app runs:

```cpp
#include <prism/text/syntax.hpp>

text::syntax::install_repository_lookup();
text::syntax::repository().add_folder("path/to/syntax");   // remove_folder(path) forgets it

// Later, by the name the file defines (here "Rust"):
vb.code_editor(doc, "Rust");
auto name = text::syntax::repository().name_for_file("main.rs");   // "Rust", or nullopt
```

In Python, the same three calls:

```python
prism.syntax_folder("path/to/syntax")     # any thread; returns once loaded
prism.syntax_for("main.rs")               # "Rust", or None
prism.syntax_names()                      # every definition loaded

class Editor(prism.Model):
    source = prism.document("fn main() {}")

    def view(self, vb):
        vb.code_editor(self.source, "Rust")
```

`prism.has_syntax` is `False` in a build without `prism-syntax`; there the three functions raise `ValueError`.

## Your own highlighter

A highlighter is one function: it takes a line and the state the line before ended in
(a comment or a string still open), and adds the line's spans.

```cpp
struct Shouting final : text::Highlighter {
    State highlight(std::string_view line, State before, std::vector<text::Span>& out) const override {
        for (std::size_t i = 0; i < line.size(); ++i)
            if (std::isupper(static_cast<unsigned char>(line[i])))
                out.push_back({.begin = i, .end = i + 1, .style = text::Style::keyword});
        return before;   // nothing stays open across lines
    }
};

Shouting shouting;   // must outlive the editor
// in view():
vb.text_editor(doc, {.view = {.family = render::FontRole::Mono, .highlighter = &shouting}});
```

A tree-sitter grammar or a language server's semantic tokens fit the same function.

You can also build a `text::Language` with your own lists:

| Member | Meaning |
|---|---|
| `name` | the language's name |
| `keywords`, `types` | words to color |
| `case_insensitive` | keywords match in any case (the lists are lowercase) |
| `line_comment` | `"//"`, `"#"`, `"--"` |
| `block_open`, `block_close` | `"/*"` and `"*/"` |
| `quotes` | the characters that open a one-line string |
| `long_string` | a string that may span lines, such as Python's `"""` |
| `preprocessor` | a line starting with `#` is a directive |
| `calls` | a word followed by `(` is a function |
| `keys` | JSON: a string followed by `:` is a key |
| `sections` | TOML and INI: `[a section]`, and a key before `=` |

## Reviewing changes: phantom lines

An agent's edit, or any diff, can be shown in the text itself. `set_line_changes` takes
`tint = true` to shade the changed lines across the text, and `set_phantom_lines` puts read-only
rows above a block: a `removed` phantom shows lines gone from the text, one row per string; a
`header` carries the words of a heading row (a file name, "Accept", "Reject"). Phantoms are not
part of the text: not selected, not copied, and edits move them like gutter marks. `tag` is the
app's id for the phantom. A press on a header word calls `set_phantom_click` with the tag and the
word's index and its text (Python gets the text, not the index); it moves no caret.

```cpp
doc.set_line_changes({{.first = 2, .count = 1, .kind = text::LineChangeKind::added}}, true);
doc.set_phantom_lines({{.block = 2, .kind = text::PhantomKind::removed, .rows = {"old line"}, .tag = 1},
                       {.block = 0, .kind = text::PhantomKind::header, .rows = {"Accept", "Reject"}, .tag = 2}});
doc.set_phantom_click([&](std::int64_t tag, std::size_t word, const std::string&) { if (tag == 2) word == 0 ? accept() : reject(); });
```

From Python:

```python
doc.set_line_changes([(2, 1, "added")], tint=True)
doc.set_phantom_lines([(2, "removed", ["old line"], 1), (0, "header", ["Accept", "Reject"], 2)])
doc.set_phantom_click(lambda tag, word: accept() if word == "Accept" else reject())
```

A diff has more use for the width than for a minimap: `vb.code_editor(doc).minimap(false)`, or
`vb.code_editor(doc, read_only=True, minimap=False)` from Python.

`set_changed_words` marks what changed within a line, over its tint; a removed row has its own in
`PhantomLine::words` (Python: `set_phantom_lines(lines, words={tag: [(row, begin, end)]})`). All in
bytes.

```python
doc.set_changed_words([(2, 4, 7)])   # line, begin, end
```

## What a call takes, and where a name is used

Two things a language server knows and the editor shows where the caret is. `set_call_hint` puts a card above a call while its
arguments are typed, with the one typed now in bold. `set_uses` lights the other places a name is used in; the next edit takes them away.

```cpp
doc.set_call_hint(text::CallHint{.at = {3, 9}, .text = "area(width, height)", .lit_begin = 5, .lit_end = 10});
doc.set_uses({{{3, 4}, {3, 8}}, {{7, 0}, {7, 4}}});
```

```python
doc.set_call_hint((3, 9), "area(width, height)", lit=(5, 10), note="The surface of a box.")
doc.set_uses([(3, 4, 8), (7, 0, 4)])
doc.end_call_hint()
```

Your program says when: on a bracket or a comma for the first, when the caret rests for the second. Escape takes the card away too.

## Lines of your own to show

`set_lit_lines` shades whole lines in a colour kept for that (`Theme::lit_line`): those the instruction chosen beside comes
from, those a search in another panel found. They follow the edits until you set others.

```cpp
doc.set_lit_lines({3, 4, 9});
```

```python
doc.set_lit_lines([3, 4, 9])   # [] for none
```

## Long lines

A code editor does not wrap: a line longer than the window goes on to the right, and Shift with the wheel scrolls to it.
`set_wrap` changes that while the program runs, in every view of the document. The first line in sight stays where it is:

```cpp
doc.set_wrap(true);
```

```python
doc.set_wrap(True)
```

A file can be one very long line: minified JavaScript, a data file in XML or JSON. Only what is in sight of it is drawn, wrapped or
not. A line of more than 20,000 bytes has no syntax colors, as in VS Code; the lines after it have theirs.

## Indentation and whole lines

`set_indent` says how a document is indented: what Tab types, and how far apart its tab stops are. It is
4 spaces until you say otherwise.

```cpp
doc.set_indent({.width = 2});                  // two spaces
doc.set_indent({.width = 8, .tabs = true});    // a tab, drawn 8 columns wide
```

Two things show it, in every view of the document. `set_indent_guides` draws a thin line at each step, through empty lines
too. `set_spaces_shown` draws a dot for each space and an arrow for each tab, and underlines the no-break spaces, which look
like the others and make a compiler complain:

```cpp
doc.set_indent_guides(true);
doc.set_spaces_shown(true);
```

```python
doc.set_indent_guides(True)
doc.set_spaces_shown(True)
```

With several lines selected, Tab and Shift+Tab indent them and take one step off. Enter goes one step deeper after an
opening bracket or, in code, a colon. A closing bracket typed first on its line goes under the line that opened it.

A bracket or a quote typed brings the one that closes it, unless a word follows, the quote ends a string or it is in
a comment. Typing the closing one steps over it, and Backspace right after takes both away. Typed over a selection, they go
around it. `doc.set_close_pairs(false)` turns this off.

In a document whose language is `"markdown"`, Enter goes on with the list or the quote, and leaves it when the item is empty. Tab
at an empty item puts it under the one above. A web address pasted on selected words makes them a link, and a `*`, `_`, `` ` `` or
`~` typed on them goes around. A picture has no place in a text: `doc.set_paste_image(handler)` gets one that is pasted, for you to
save it and write its name. The handler takes an `input::PasteImage` in C++, `(mime, data)` in Python.

`doc.go_to_bracket()` takes the caret from a bracket to the one that goes with it; between two, to the one open around it.
`go_to_bracket(true)` selects from one to the other, both too.

The other edits of whole lines have no key of their own, so that your menu can choose one. `edit_lines` does them
to the lines selected in the editor last used, or to the caret's line. Each is one undo step:

```cpp
doc.edit_lines(text::LineEdit::comment);       // on, or off when all of them are comments
doc.edit_lines(text::LineEdit::move_up);       // also move_down, duplicate, remove, indent, unindent
```

```python
doc.set_indent(2)
doc.edit_lines("comment")
```

The comment marks are those of the document's language; one without comments is left as it is.

## A text suggested for what comes next

`suggest` proposes a text at the caret, one line or several: the rest of a call, a whole block that a model or a rule of your own
found. It is greyed and no part of the document. Tab writes it, Ctrl+Right (Option+Right on a Mac) its next word. Typing its letters keeps
the rest of it; Escape, any other edit or a move of the caret drop it.

```cpp
doc.suggest(*doc.caret(), " < limit) {\n    return;\n}");
```

```python
block, byte = doc.caret
doc.suggest(block, byte, " < limit) {\n    return;\n}")
```

A model takes a while to answer. Ask when the typing rests, from a thread of yours, and give up on an answer when the caret or the text changed
meanwhile: `suggest` drops nothing by itself but what is out of place.

## Several carets

Alt+click adds a caret, or takes one away. Alt+Shift+drag puts one on each line of a box. What is typed, erased or
pasted then goes to each of them, and arrows move them all. One Ctrl+Z undoes it everywhere and brings the carets
back. Copying gives one line for each selection; pasted at as many carets, each takes its own line. Escape or a plain
click leaves one.

The other ways to add one have no key of their own, so that your menu can choose one:

```cpp
doc.add_carets(text::AddCaret::next_match);   // the word at the caret, then its next place, and so on
doc.add_carets(text::AddCaret::all_matches);  // every place at once
doc.add_carets(text::AddCaret::below);        // also above
for (const text::Range& r : doc.selections()) { /* {where it started, its caret}, the main one last */ }
```

```python
doc.add_carets("next_match")   # also "all_matches", "above", "below"
doc.selections                 # [((block, byte), (block, byte)), ...]
```

`doc.caret()` and `doc.selection()` are those of the newest caret, which the view follows.

## Snippets

A snippet is text with stops, written as language servers write them. `insert_snippet` puts one in place of the
selection and selects its first stop. Tab goes to the next stop, Shift+Tab back.

```cpp
doc.insert_snippet("for ${1:x} in ${2:xs}:\n\t$0");
```

```python
doc.insert_snippet("for ${1:x} in ${2:xs}:\n\t$0")
```

| Written | Means |
|---|---|
| `$1`, `${1}` | a stop |
| `${1:name}` | a stop with a text, selected when Tab comes to it; other stops may be in it |
| `$1` again | the same stop at another place: what is typed goes to both |
| `${1\|one,two\|}` | a choice: the first one is put in |
| `$0` | where the caret ends; without it, the end of the snippet |
| `\$`, `\}`, `\\` | the characters themselves |

The last stop or Escape ends it, and Tab indents again. So does a caret moved out of the stop, or an undo. The
snippet's tabs become the document's indent, and its lines take the margin of the caret's line. With several carets,
each gets the snippet. A variable (`$TM_FILENAME`) gives its default or nothing, and transforms are left out.

A [completion](completion.md) with `snippet` set inserts one.

## Keys of your own: modal editing

`set_key_handler` gives your application what is pressed, typed or pasted in the document's editors, before the menus,
Tab and the editor itself. It answers whether it took it; what it takes does nothing else. That is enough to add
Vim's keys:

```python
def keys(kind, value):              # ("key", "Ctrl+D"), ("text", "j"), ("paste", "...")
    if mode.value == "insert":
        return (kind, value) == ("key", "Esc") and to_normal_mode()
    if (kind, value) == ("text", "i"):
        return to_insert_mode()
    return kind == "text" and run_command(value)

doc.set_key_handler(keys)           # None: the usual keys again
doc.set_caret_shape("block")        # "bar" again when inserting, or "underline"
```

A press that types a letter comes only as its text, so an accent or an input method works. The find bar and an open
completion list keep their own keys; Escape closes the list and still comes to you. In C++ the handler gets the
`input::InputEvent`, and `ui::pressed_text(key_press)` names a key as above.

What such keys need besides:

```python
doc.set_selections([((0, 0), (0, 4))])   # as doc.selections gives them
first, count = doc.visible_lines         # those wholly in sight
doc.scroll_to_line(120, "top")           # or "middle", "bottom": the caret stays
doc.complete()                           # the completions, as after a typed letter
```

## Folding code: sections

`set_sections_by_indent` puts a triangle beside each line whose next one is further in: a press on it
closes what is under, and the line then ends with "…". It follows the text as it changes. A line that ends
with a `{` also holds the lines that are not further in, up to its `}`: a namespace's content, a class's
`public:`.

```cpp
doc.set_sections_by_indent(true);
doc.close_section(12);   // the innermost one line 12 begins or is in; open_section opens
doc.close_sections();    // all of them
```

```python
doc.set_sections_by_indent()
doc.close_section(12)
```

`set_sections` gives your own, from a language server say: the line that stays and how many under it
hide.

```python
doc.set_sections([(11, 20, False)])   # head, count, closed
```

`doc.on_folds_change()` (in Python `doc.observe_sections(callback)`, given the sections) tells when one was
opened or closed, by the user or the app: to open the file next time as it was left.

A closed section opens as a fold does: a jump, a search hit or an edit that goes in. An edit of its
first line leaves it closed. Without line numbers, as in `text_view`, the triangle comes after the
line and a press anywhere on the line does it: a Markdown page's `<details>` is a section.

A new text (`set_text`, `Document::reset`) keeps the state of each section that was there: a
`<details id="t1">` by its id, wherever it moves, and one without an id by its summary, in order. A
transcript that puts a new fold before older ones with the same summary gives each an `id`.
`doc.section_ids` and `doc.observe_section_ids(callback)` give the state by id, `{id: closed}`
(`Section::key` in C++).

### The function one reads

In a long function its first line soon scrolls away. `set_kept_heads(4)` keeps it at the top, with that of its class and of the
loop one is in, and of the namespaces around them: of the open sections the first shown line is in, up to four, the outermost first, and never over more than a
third of the view. Where a brace stands alone on its line, the line kept
is the one that names what it opens; of a declaration over several lines, the first. A press on one goes to it; its line number, breakpoint and triangle work there too.

```cpp
doc.set_kept_heads(4);
```

```python
doc.kept_heads = 4
```

## Hiding lines: folds

`set_folds` hides ranges of lines; one row with a label stands for each. A diff hides what did not
change with it. The line numbers of what is shown stay those of the file.

```cpp
doc.set_folds({{.first = 10, .count = 120, .label = "120 unchanged lines"}});
```

```python
doc.set_folds([(10, 120, "120 unchanged lines")])
```

A press on the row opens it. So does whatever goes in: a caret set there, a jump, a search hit, an
edit. The arrow keys go over it. Backspace and Delete against it open it and remove nothing. Copying a
selection that goes over a fold copies the hidden lines too. `folds()` says which are left, and
`on_folds_change` when one opened. The minimap shows the whole file.

## See also

- [Views and editors](views-and-editors.md), [Completion](completion.md).
