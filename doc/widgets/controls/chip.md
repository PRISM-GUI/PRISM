# Chip

A chip is a small rounded label with a close button: one of a row of attached
files, filters or recipients. A thumbnail can go before its text, for an attached
picture.

```cpp
struct Message {
    core::Field<ui::TextArea<>> text{{.rows = 3}};
    core::Field<ui::Chip> report{{.text = "report.pdf"}};
    core::Field<ui::Chip> shot{{.text = "screenshot.png", .thumbnail = screenshot}};
    core::Connection gone = report.on_change().connect([](const ui::Chip& c) {
        if (c.close_count > 0) remove_attachment("report.pdf");
    });

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.hstack(report, shot);
            vb.widget(text);
        });
    }
};
```

In Python, `prism.chip(text, thumbnail=None, closable=True)`; `thumbnail` is a
picture's path or an image file's bytes (a pasted screenshot):

```python
class Message(prism.Model):
    text = prism.text_area("", rows=3)
    report = prism.chip("report.pdf")

    def view(self, vb):
        vb.vstack(self.report, self.text)

m = Message()
m.report.on_close(lambda n: remove_attachment("report.pdf"))
m.report.observe(lambda clicks: open_file("report.pdf"))
```

## `ui::Chip`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `text` | `std::string` | `""` | its name; a long one is cut, the chip at most 220 pixels wide |
| `thumbnail` | `std::shared_ptr<const render::Image>` | none | drawn 20 pixels square before the text |
| `closable` | `bool` | `true` | has its x |
| `click_count` | `std::uint64_t` | `0` | the clicks on it, out of its x; each one notifies |
| `close_count` | `std::uint64_t` | `0` | the presses of its x; each one notifies, and the app takes the chip away |

## Using it

- A click on its x counts in `close_count`, a click anywhere else in
  `click_count`. Under the pointer, the x is shaded.
- With the focus, Delete or Backspace closes it; Enter or Space clicks it.
- It is as wide as its thumbnail, text and x: a row of them in an `hstack`.

## See also

- [Button](button.md), for an action. [Text area](text-area.md), whose hooks
  take files dropped or pasted on it, the attachments a row of chips shows.
