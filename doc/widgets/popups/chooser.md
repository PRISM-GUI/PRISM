# Chooser

`widgets::Chooser` is a popup to choose one thing by typing a part of its name: a file to open, a command to run.

```cpp
#include <prism/widgets/chooser.hpp>

struct App {
    core::Field<ui::Button> commands{{.text = "Commands"}};
    widgets::Chooser chooser;

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(commands);
            vb.block(chooser);
        });
    }
};

commands.on_change().connect([&](const auto&) {
    chooser.open({{"Build", [&] { build(); }},
                  {"Run tests", [&] { run_tests(); }},
                  {"Open settings", [&] { settings(); }}},
                 "What to do");
});
```

Before anything is typed, the rows are in your order.
Then only those that have the typed letters in order are left, the best match first: `rt` finds "Run tests".

## Rows made from what is typed

For a search on disk or in a server, or an order of your own, give a function instead of the rows.
It is called on each change of the text, and its rows are shown as they are:

```cpp
chooser.open([&](std::string_view typed) {
    std::vector<widgets::Chooser::Row> rows;
    for (auto& path : files_like(typed)) rows.push_back({path, [this, path] { open_file(path); }});
    return rows;
});
```

A row may call `open` again, to ask a second question.

## The calls

| Call | Does |
|---|---|
| `open(rows, title)` | asks among these rows; `title`, over them, says what is asked |
| `open(find, title)` | asks among the rows `find(typed)` gives |
| `close()` | closes it, with nothing chosen |
| `is_open()` | whether it is asking |
| `widgets::matching(rows, typed)` | the ranking alone, to use in a `find` |

## Using it

- Typing narrows the list. `Enter` takes the row highlighted: the first, unless the arrows chose another.
- `Up`, `Down`, `Page Up` and `Page Down` move among the rows while the text keeps the keyboard.
- A click takes a row. `Escape`, or a press outside, takes none.

## See also

- [Popover](popup.md), for any widgets in a popup.
- [Menu](menu.md), for commands with a fixed place.
