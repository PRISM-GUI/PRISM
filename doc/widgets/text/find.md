# Find and replace

Every `text_editor`, `code_editor` and `log_view` has a find bar built in.
Below it, `text::find_all` and `text::replace_all` do the same work from code.

## The find bar

Ctrl+F (Cmd+F on macOS) opens a bar at the top right of the editor.
With one line selected, the bar starts with that text; otherwise with the last query.
The first match at or after the caret is selected, every match is highlighted,
and the bar counts them: "3 of 12", "No results", "10000+" when there are more than it lists (exactly 10000 reads "1 of 10000").

| Key | Does |
|---|---|
| Ctrl+F | open the bar, or select its query when open |
| Ctrl+H | open the bar with the replace row (a read-only editor: same as Ctrl+F) |
| Enter, F3 | next match (wraps); from the caret when you clicked elsewhere since the last step |
| Shift+Enter, Shift+F3 | previous match |
| Tab, Shift+Tab | switch between the find and replace boxes |
| Alt+C | match case (the Aa button) |
| Alt+W | whole word (the ab button) |
| Alt+Z | fuzzy (the Fuzzy button) |
| Ctrl+Shift+1 | replace the current match (the digit key, also on an AZERTY keyboard, where Shift types the digit) |
| Ctrl+Alt+Enter | replace every match, as one undo step |
| Escape | close the bar, keeping the current match selected |

The bar keeps its query, replacement and toggles when closed, and brings them back on reopening.
Clicks on its buttons work too, and resting the pointer on one shows its name and key ("Match case (Alt+C)").
Replace and Replace all are greyed while fuzzy is on. The pointer over the bar reaches no text under it.
Ctrl+C and Ctrl+X copy and cut in its boxes. In a narrow view the bar shrinks: the toggles go first, then the count.
A read-only editor (`read_only`, `log_view`) has no replace row.
When a view is built again (tabs over a list, a section opened again) the new editor of the document gets the bar back as it was.
When a match would sit under the bar, the view scrolls to put it just below. In a log that drops its oldest lines (`max_lines`), the current match stays on its text.

A **fuzzy** search forgives typos: "funcion" finds `function`. A query of 4 to 7 letters may be wrong by one
letter (a wrong, missing or extra one), 8 or more by two, and 1 to 3 letters match exactly.
Case and whole word do not apply, and Replace is off (see [Typo-tolerant search](#typo-tolerant-search)).
This is not the letters-in-order matching of lists and filters (see [Fuzzy matching](#fuzzy-matching)).

`vb.code_editor(doc).find({.case_sensitive = false, .fuzzy = true})` starts the bar with those toggles.
`Document::open_find(query, replace)` and `Document::step_find(direction)` drive the bar from code,
on the editor last typed or clicked in (else the first one showing the document), and that editor draws the bar and takes the keyboard.
Stepping with a closed bar opens it and lands on the first match at or after the caret.
A view built again while the document stays shown (a dock move) keeps its bar open. When the app closes the
file, `Document::close_find()` closes the bars and a view shown later starts without one; the query and toggles
are remembered for the next Ctrl+F.

## From code

`text::find_all` finds every match of a string in a document.
`text::replace_all` replaces them all, as one undo step.
Show the matches by handing them to the editor's `.highlights()`.

```cpp
#include <prism/text/find.hpp>   // text::find_all

struct Search {
    text::Document doc{"one two one three one"};
    core::Field<ui::TextField<>> find{{.placeholder = "Find"}};
    core::Field<std::vector<text::Range>> hits;
    core::Wiring wire;

    Search() {
        wire.on(find, [this](const auto&) { hits = text::find_all(doc, value(find)); });
    }

    void view(app::ViewBuilder& vb) {
        vb.widget(find);
        vb.code_editor(doc).highlights(hits);
    }
};
```

Include `<prism/text/find.hpp>`.

## The functions

| Function | Does |
|---|---|
| `find_all(doc, needle, options)` | every match, as `text::Range`s, in order |
| `replace_all(doc, needle, with, options)` | replaces every match as one undo step; returns how many |

`text::FindOptions`:

| Member | Type | Default | Meaning |
|---|---|---|---|
| `case_sensitive` | `bool` | `true` | `false`: "One" finds "one" |
| `whole_word` | `bool` | `false` | not inside a longer word (letters, digits and `_`; a non-ASCII letter is part of a word) |
| `fuzzy` | `bool` | `false` | typo-tolerant ([Typo-tolerant search](#typo-tolerant-search)); the two flags above are ignored and `replace_all` replaces nothing |

`find_all(doc, needle, options, limit)` stops at `limit` matches (`text::find_limit`, 10000, is what the bar passes).

## Typo-tolerant search

The find bar's fuzzy mode and `FindOptions::fuzzy` use approximate string matching, as agrep and fuse.js do:
the Bitap algorithm in Wu and Manber's form (bit-parallel, Levenshtein distance), so a match may differ from the
needle by a few substituted, missing or extra letters.
`text::fuzzy_errors(n)` is how many, by the needle's length in characters: 0 up to 3, 1 up to 7, 2 from 8.

- Edits count characters, not bytes: "cafe" is one edit from "café". Case is ignored (ASCII); a match stays inside one line.
- Where matches overlap, the one with the fewest errors is kept, and on a tie the longest.
- A swap of two letters is two errors, so "fucntion" (8 letters) finds `function` but a 7-letter swap does not.
- A needle over 63 bytes is searched exactly, ignoring case.

## Fuzzy matching

Lists, completion and the table and tree filters match differently: the typed letters in order.
`text::fuzzy_match(typed, label)` returns the best alignment of `typed` in `label`, or nothing:
`FuzzyMatch{score, positions}`, the positions being byte offsets into the label.
`text::fuzzy_score` gives only the score.
It is the matcher behind completion, the table and tree filters' Fuzzy toggle
and Python's `prism.fuzzy_rank`. The find bar's Fuzzy toggle is different: see
[Typo-tolerant search](#typo-tolerant-search).

- Every typed letter must appear in the label, in order, ignoring ASCII case.
- The match is the best alignment, as in fzf, not the first one found.
- A letter at the start of the label scores most, then one at a word's start (after `_`, `/`, `.`,
  `-`, a space, or a capital after a small letter), then one inside a word.
  A letter right after the previous one, and the same case, count more.
- Better scores rank first; ties go to the shorter label.

```python
prism.fuzzy_rank(["glow", "get_widget", "button"], "gw")
# [("get_widget", [0, 4]), ("glow", [0, 3])]
```

`prism.fuzzy_rank(candidates, query, limit=None, key=None)` returns `(candidate, positions)` pairs,
best first; the positions index the Python string. `key(candidate)` gives the text, as for `sorted`.
An empty query returns every candidate in order with no positions.
It converts the strings once and ranks without the GIL: about 2-4 ms for 30,000 paths in an -O2 build (the matching alone; converting the strings comes on top).

## Highlights

`.highlights(field)` shades the ranges in the field, and redraws as the field changes.
Any ranges work, not only search hits: an error's position from a parser, a SQL error's token.

## See also

- [The gallery's Code tab](https://prism-gui.github.io/PRISM/widget_gallery.html) has a find
  and replace bar over its editor.
