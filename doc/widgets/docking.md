# Docking

A dock arranges named panels in splits and tab groups, as an IDE does.
The user drags panels between groups, splits them, floats them in windows of their own,
and closes them. The arrangement is a value your app owns, so it saves with the settings.

```cpp
#include <prism/ui/dock.hpp>

struct DockShowcase {
    core::List<std::string> files;
    core::Field<ui::TextArea<>> notes{{.value = "Drag a tab to move its panel.", .rows = 4}};
    core::Field<ui::Label<>> log{{"Ready."}};
    core::Field<ui::DockLayout> layout{{ui::dock_split(/*vertical=*/false, {
        ui::dock_group({"files"}),
        ui::dock_split(/*vertical=*/true, {ui::dock_group({"notes"}), ui::dock_group({"log"})}),
    })}};

    DockShowcase() {
        for (auto f : {"main.cpp", "app.hpp", "README.md"}) files.push_back(f);
    }

    void view(app::ViewBuilder& vb) {
        vb.dock(layout, {
            {"files", "Files", [&](app::ViewBuilder& p) { p.list(files); }},
            {"notes", "Notes", [&](app::ViewBuilder& p) { p.widget(notes); }},
            {"log", "Log", [&](app::ViewBuilder& p) { p.widget(log); }, /*closable=*/true},
        });
    }
};
```

<img src="../screenshots/dock.svg" alt="A dock: a Files panel on the left, Notes and Log stacked on the right" width="560"/>

## Panels

`vb.dock(layout, panels)` takes the layout field and the list of panels.
Each panel is an `app::ViewBuilder::DockPanel`:

| Member | Type | Meaning |
|---|---|---|
| `name` | `std::string` | the panel's id, used by the layout |
| `title` | `std::string` | its tab's text |
| `build` | `std::function<void(app::ViewBuilder&)>` | places its widgets |
| `closable` | `bool` | a close button on its tab; `false` by default |
| `on_close` | `std::function<void()>` | run when it closes, instead of keeping it in `closed` |
| `tooltip` | `std::string` | its tab's tooltip; empty: none |
| `icon` | `std::string` | a glyph before its title on a side bar; empty: none |

A moved panel keeps its widgets: its scroll position, caret, selection and focus stay,
as with Qt's dock widgets.

## Documents

An editor's open files are panels too, each one moved, split and floated like any other.
`vb.dock(layout, panels, documents)` adds a panel per name of a `List<std::string>`:

```cpp
vb.dock(layout, {{"files", "Files", files_panel}},
        {.names = &open_files,                    // List<std::string>
         .title = [](const std::string& path) { return file_name(path); },
         .tooltip = [](const std::string& path) { return path; },   // on hover of its tab
         .build = [&](app::ViewBuilder& p, const std::string& path) { p.code_editor(doc(path)); },
         .start = {"start", "Start", start_panel},   // shown in their place while none is open
         .current = &current});                   // Field<std::string>
```

- A name added to the list gets a closable panel, in the group of the current document
  (else the last opened one still docked, else the start panel's), shown there and made
  current.
- Names in the list when the window opens keep their places in the saved layout. `current` is shown
  if it names one of them, else it becomes the one in front.
- Closing a document's tab removes its name from the list; the document shown in its
  place becomes current. With the last one closed, the start panel comes back there.
- Resting the pointer on a document's tab shows its `tooltip`, if the function is set
  and returns text; moving to another tab waits again for that tab's own.
- The dock sets `current` as the user picks a document's tab; setting it shows that
  document. In Python: `vb.dock(layout, panels, documents=..., document=fn(vb, name),
  title=fn(name), tooltip=fn(name), start=(name, title, fn), current=field)`.

| Function | Returns the layout with |
|---|---|
| `open_documents(l, names, home)` | each of `names` not placed yet put in `home`'s group, shown |
| `show_docked(l, name)` | docked panel `name` shown in its group |

## The layout

`ui::DockLayout` is plain data:

| Member | Type | Meaning |
|---|---|---|
| `root` | `ui::DockNode` | the tree of splits and groups |
| `floating` | `std::vector<std::string>` | panels in windows of their own (cards in the browser) |
| `closed` | `std::vector<std::string>` | panels the user closed |
| `places` | `std::vector<ui::PanelPlace>` | where floating cards sit, in the browser |
| `auto_hidden` | `std::vector<ui::AutoHidden>` | panels on the side bars (see [Auto-hide](#auto-hide)) |
| `auto_open` | `std::string` | the auto-hidden panel shown now, or empty |
| `news` | `std::vector<std::string>` | panels with something the user has not seen: a dot on their tab or side bar icon, until the panel is shown |
| `busy` | `std::vector<std::string>` | panels where something is at work, as a build or its tests: a small ring turns on their tab or side bar icon, in the dot's place, until the app takes it off |
| `marked` | `std::vector<std::string>` | panels with a dot on their tab until the app takes it off: a file not saved |
| `news_says` | `std::map<std::string, std::string>` | by panel: what the pointer resting on its tab reads while it has the dot, instead of the panel's tooltip |
| `tooltips` | `std::map<std::string, std::string>` | by panel: what the pointer resting on its tab or side bar icon reads, instead of the tooltip the dock was built with. Set it to change the text while the app runs (the branch a Git panel shows, say) |
| `titles`, `icons`, `tones` | `std::map<std::string, std::string>`, the same, `std::map<std::string, ui::Tone>` | by panel: its tab's title instead of the panel's, a glyph before it, and the icon's colour (the title's without an icon). An agent's state, say: only the tab is drawn again, the panel is not built again. A group's tabs only: a floating card, a window and a side bar keep the panel's title. In Python, `layout.set_tab(name, title="", icon="", tone="normal")`, read back in `layout.tabs` |

A `ui::DockNode` is a group of panels shown as tabs, or a split of parts:

| Member | Type | Meaning |
|---|---|---|
| `panels` | `std::vector<std::string>` | a group: its panels, in tab order |
| `active` | `std::size_t` | a group: the panel shown |
| `vertical` | `bool` | a split: parts above one another; otherwise side by side |
| `sizes` | `std::vector<float>` | a split: the parts' sizes; empty: equal |
| `parts` | `std::vector<ui::DockNode>` | a split's parts |

Build one with `ui::dock_group({names...})` and `ui::dock_split(vertical, {parts...}, sizes = {})`.

The user's moves, split sizes and tab choices are written back into the field.
Save the field with the settings and the dock reopens as the user left it.
A layout saved by another version of the app still works: panels it does not name join its
first group, and names with no panel are dropped.

## Changing the layout from code

Each function takes a layout and returns the changed one:

```cpp
layout = ui::show_panel(layout.get(), "log");   // a "View > Log" menu item
```

| Function | Returns the layout with |
|---|---|
| `show_panel(l, name)` | closed panel `name` shown again, in the first group |
| `close_panel(l, name)` | panel `name` closed, kept in `closed` |
| `float_panel(l, name)` | panel `name` floating in a window of its own |
| `dock_panel(l, name)` | floating panel `name` back in the first group |
| `move_panel(l, name, anchor, zone)` | `name` moved into `anchor`'s group (`ui::DockZone::Middle`) or beside it (`Left`, `Right`, `Top`, `Bottom`) |
| `insert_panel(l, name, anchor, index)` | `name` put into `anchor`'s group before tab `index` |
| `dock_panel_at_edge(l, name, side)` | `name` along a whole side of the dock |
| `auto_hide_panel(l, name, side = {}, index = npos)` | `name` on a side bar: its group's nearest edge, or `side` |
| `dock_auto_hidden(l, name)` | auto-hidden `name` docked again, beside the panels it shared a group with |
| `toggle_auto_open(l, name)` | auto-hidden `name` shown, or hidden if shown |
| `close_auto_open(l)` | no auto-hidden panel shown |

Groups left empty go away, and a split left with one part becomes that part.

## Using it

- Drag a panel's tab onto another group. A guide shows five buttons: the middle one adds the
  panel to that group's tabs, the others put it beside the group. The area it would take is
  shaded.
- Drag it onto the dock's edge buttons to put it along a whole side.
- Drag a tab along its bar to reorder the tabs.
- Let a tab go outside the window, double-click it, or press the button at the right end of
  its bar: the panel floats in a window of its own. The same button on the window's bar
  docks it again, and so does closing the window.
- A closable panel's tab has a close button; a middle click closes it too.

## Tab menu

A right press on a tab opens a menu for that tab, even when it is not the one shown.
The menu starts with the built-in items: **Close**, if the tab has a close button, and
**Close others**, if another closable tab of its group does. After a separator come the
app's own items. The app gives them with `tab_menu`, a function of the tab's name, and
hears the pick in `on_tab_menu`, which gets the tab's name and the chosen item's text:

```cpp
vb.dock(layout, panels, documents,
        {.items = [](std::string_view name) {
             return std::vector<ui::MenuItem>{{.text = "Copy path"}, {.separator = true}, {.text = "Pin"}};
         },
         .picked = [&](std::string_view name, std::string_view item) { run(name, item); }});
```

In Python, `tab_menu` returns a list of strings (`"-"` is a separator) and `on_tab_menu`
takes the name and the item:

```python
vb.dock(self.layout, panels, documents=..., document=...,
        tab_menu=lambda name: ["Copy path", "-", "Pin"],
        on_tab_menu=lambda name, item: self.run(name, item))
```

Both arguments are optional: without them the menu has the built-in items only, and a
tab with nothing to offer opens no menu.

## Auto-hide

A panel can leave the dock for a **side bar**, as in Qt Advanced Docking System or an IDE's
tool windows. Each edge of the dock that holds such panels gets a bar with their tabs; on the
left and right edges the titles are turned.

- Press the button with the filled left side, at the right end of a group's bar: the panel
  shown goes to the side bar of the edge its group is nearest to.
- Press a side tab, or rest the pointer on it a moment: the panel lies over the dock along that
  edge. Press it again to hide it.
- It hides by itself when you press somewhere else (the press still does what it does there),
  move the focus out of it with Tab, or press Escape in it.
- The button on its bar docks it back beside the panels it shared a group with; if they have
  left, along that whole side of the dock.
- Drag a side tab to another side bar, or onto a group, as any tab. Dropping a group's tab on a
  side bar auto-hides that panel there.
- While a tab is dragged, the dock shows, one step in from each of its edge buttons, a button
  with a thin strip on that edge: a drop there auto-hides the panel on that edge, even one with
  no side bar yet.
- Drag the inner edge of a shown panel to resize it, and the others of its side with it: the layout keeps their `size`.

A panel's `icon` (a glyph, `DockPanel::icon`; in Python the fourth item of its tuple) shows
upright before its title on a side bar.

The panel keeps its widgets while hidden: its scroll position, selection and text stay.
In the layout, each auto-hidden panel is a `ui::AutoHidden`:

| Member | Type | Meaning |
|---|---|---|
| `name` | `std::string` | the panel |
| `side` | `ui::DockSide` | `Left`, `Right`, `Top` or `Bottom` |
| `size` | `float` | how far it reaches over the dock when shown; 0: 280 px from the left or right, 200 px from the top or bottom |
| `mates` | `std::vector<std::string>` | the panels it docks back beside |
| `beside` | `std::string` | alone in its group: a panel of the group next to it, which it docks back on its side of |

A side bar shows only on an edge holding at least one panel. From code, `auto_hide_panel` with a
side puts a panel on any edge.

## In the browser

A web page has only one window. There, a floating panel is a card over the dock instead.
Drag its title to move it. Let it go on a guide's button to dock it there, or press its
button to dock it back. On the desktop, floating panels are always real windows.

## See also

- [Tabs and pages](layout/tabs.md): tabs the app arranges.
- [Rows, columns and splits](layout/stacks.md).
- The [system monitor](https://prism-gui.github.io/PRISM/model_system_monitor.html) and the
  [gallery's Docking tab](https://prism-gui.github.io/PRISM/widget_gallery.html) are built on a dock.
