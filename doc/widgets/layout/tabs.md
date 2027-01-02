# Tabs and pages

Tabs show one page at a time, with a bar of titles to pick it.
Only the shown page is built: the others cost nothing.

```cpp
struct TabsShowcase {
    core::Field<ui::TextField<>> username{{.value = "ada"}};
    core::Field<bool> dark_mode{true};
    core::Field<ui::Slider<>> volume{{.value = 0.6}};
    core::Field<ui::TabBar<>> tabs;

    void view(app::ViewBuilder& vb) {
        vb.tabs(tabs, [&] {
            vb.tab("Account", [&](app::ViewBuilder& tvb) {
                tvb.vstack(username, dark_mode);
            });
            vb.tab("Audio", [&](app::ViewBuilder& tvb) {
                tvb.widget(volume);
            });
        });
    }
};
```

<img src="../../screenshots/tabs.svg" alt="Tabs titled Account and Audio, the Account page showing a text field and a checkbox" width="320"/>

## `ui::TabBar<>`

| Member | Type | Default | Meaning |
|---|---|---|---|
| `selected` | `std::size_t` | `0` | the shown page |
| `titles`, `icons`, `tones` | `std::vector<std::string>`, the same, `std::vector<Tone>` | empty | by tab: a title instead of the one built, a glyph before it, the icon's colour (the title's without an icon). Changed without building the tabs again; a dock sets them from its layout |
| `news` | `std::vector<std::size_t>` | empty | tabs with a dot after their title: something there not seen yet |
| `busy` | `std::vector<std::size_t>` | empty | tabs with a small ring that turns, in that dot's place: something is at work there |
| `says` | `std::vector<std::string>` | empty | by tab: what the pointer resting on it reads, instead of its tooltip |
| `marks` | `std::vector<std::pair<std::string, ui::Tone>>` | empty | by title, a dot of that tone before it: what is going on there |

Set it to switch pages from code: `tabs = {.selected = 1};`.
Keep it in the settings to reopen on the same page.

## A tab's status

`marks` puts a dot before a tab's title, apart from the title itself, in the colour of a
[tone](../data/tree.md): what is going on on that page, at a glance from the others. A chat per tab,
say: `info` while its agent works, `warning` while it waits for an answer, `added` once it is done,
`error` when it failed, `muted` idle. `Tone::normal` is no dot. The marks are by title, not by place,
so in tabs over a list a mark stays on its item as tabs are moved or closed.

```cpp
tabs.set({.selected = tabs.get().selected, .marks = {{"Refactor", ui::Tone::info}, {"Tests", ui::Tone::added}}});
```

In Python, `handle.marks` is a dict of tone names by title, and `handle.mark(title, tone)` sets one
(`None` takes it off), for `vb.tabs` and `vb.document_tabs` alike:

```python
chats.mark("Refactor", "info")      # working
chats.mark("Tests", "warning")      # waiting for the user
chats.mark("Refactor", None)        # no dot
```

## The calls

| Call | Does |
|---|---|
| `vb.tabs(bar, fn)` | a tab bar and the shown page; `fn` declares the pages with `vb.tab` |
| `vb.tab(title, build)` | one page: `build(page_vb)` places its widgets |
| `vb.pages(bar, fn)` | the same with no bar: the app picks the page through `bar` |

`pages` suits a detail view that follows a selection, or the steps of a wizard.

More tabs than the bar has room for move under the mouse wheel or with the two arrows at its end. The
selected tab is brought in sight when it changes.

## Tabs over a list

When the tabs stand for the items of a list, such as an editor's open files, give `tabs`
the list. There is one tab per item, and the tabs follow the list as it changes.

```cpp
struct OpenFiles {
    core::List<std::string> files;
    core::Field<ui::TabBar<>> shown;
    core::Field<ui::Label<>> page{{"The shown file's editor goes here."}};

    OpenFiles() {
        for (auto f : {"main.cpp", "app.hpp", "README.md"}) files.push_back(f);
    }

    void view(app::ViewBuilder& vb) {
        vb.tabs(shown, files, [](const std::string& f) { return f; },
                [&](app::ViewBuilder& p, const std::string&) { p.widget(page); })
            .closable()
            .reorderable();
    }
};
```

<img src="../../screenshots/list_tabs.svg" alt="Three file tabs, each with a close button" width="420"/>

`vb.tabs(bar, list, title, page)` takes `title(item)` for each tab's text and
`page(vb, item)` to build the shown item's page. It returns a handle:

| Method | Does |
|---|---|
| `.closable()` | a close button on each tab; a click on it, or a middle click on the tab, erases the item |
| `.closable(can_close)` | the same, only on the tabs where `can_close(index)` is true |
| `.reorderable()` | a tab dragged along the bar moves its item there (`List::move`), and is shown |

Pushing an item adds a tab, erasing one removes it. The selection stays on the same item.

The shown page is kept while the list changes around its item: a tab opened, closed, moved or
retitled elsewhere leaves its widgets and their state (a scroll, a selection, an open find bar)
as they are. A page is kept by its item when the items are strings: an item stands for its tab,
and `title(item)` may say something else, so a chat whose title changes keeps its key, its
page and its place. `list.set(i, list[i])` shows a new title. `page` is not called for a kept
page, nor for one not shown: a change to the list builds no page while the shown one stays, and
the handles its first build placed (`editor` of a `text_view`, say) are the ones shown.

## Tabs from a struct

With reflection, a `ui::TabBar<S>` makes one tab per member of the struct `S`,
titled with the member's name:

```cpp
struct Account { core::Field<ui::TextField<>> name{{.value = "ada"}}; };
struct Audio { core::Field<ui::Slider<>> volume{}; };

struct Pages {
    Account account;
    Audio audio;
};
core::Field<ui::TabBar<Pages>> settings;   // in view(): vb.tabs(settings);
```

## Using it

- A click on a title shows its page.
- Left and Right move to the previous or next tab while the bar has the focus.
- Changing pages notifies the bar's field.

## See also

- [Docking](../docking.md): tab groups the user splits, floats and closes.
