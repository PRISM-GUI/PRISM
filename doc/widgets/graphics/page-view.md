# Page view

The pages of a document, one under another: a PDF, a scanned book. The view knows only how large each page is. It asks for
the pictures of the pages in sight, and forgets those far away, so a document of a thousand pages takes no more memory than one
of ten.

```cpp
struct Reader {
    widgets::PageView pages;
    core::Connection asked;

    explicit Reader(Book& book) {
        asked = pages.wanted.connect([&](const std::vector<widgets::PageView::Wanted>& wanted) { book.draw(wanted); });
        pages.show(book.sizes());
    }

    void view(app::ViewBuilder& vb) { vb.canvas(pages); }
};
```

It is in `prism/widgets/page_view.hpp`. `wanted` is told while the view is drawn: note the pages, draw them on a thread of
yours, and give each one with `set_picture` on the logic thread. PRISM reads no PDF itself; a library such as PDFium draws the pages.

| Member | What it does |
|---|---|
| `show(sizes)` | The size of each page, in any unit. The place and the zoom are kept, and the old pictures stay until the new ones come: for a document written again. For another one, call `go_to(0)` too. |
| `wanted` | Tells the pages that lack a picture for how large they are drawn, those in sight first. Each call takes the place of the one before. |
| `set_picture(page, picture, scale)` | What a page looks like; `scale` is the one that was asked for. Draw twice as many pixels for a dense screen. |
| `set_text(page, letters)` | Where each letter of a page is, so that its text can be selected. Give it with the picture: it is forgotten with it. |
| `selected_text()`, `clear_selection()` | What the user selected. |
| `go_to(page, y)` | Shows a page, from `y` in its units. |
| `current` | The `Field` with the number of the page that is read. |
| `clicked` | Tells a click on a page, and where, in its units: for links. |
| `set_marks(page, rects)`, `clear_marks()` | Lights places of a page: what was looked for. |
| `fit()`, `set_scale(scale)`, `zoom` | The pages take the width there is, or are as large as you say. |

With `set_text`, a drag over the text selects it, two clicks take a word and three a line; Ctrl+C copies it, over several pages if need be.

The wheel and a drag beside the text go through the pages, Ctrl+wheel zooms where the pointer is, and the bar at the right goes far. With the
keyboard, once it is clicked: the arrows, Page Up and Page Down, Space, Home and End; `+`, `-`, `1` and `0` zoom.
