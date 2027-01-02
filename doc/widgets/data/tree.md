# Tree

A tree shows nested data: folders and files, a device and its parts.
Nodes open and close; only the open ones are built.

## From a struct

With reflection, a tree reads any struct, nested structs as nodes:

```cpp
struct Sensors {
    float battery_v = 3.7f;
    float bus_v = 12.1f;
};

struct Device {
    std::string name = "Controller";
    Sensors sensors;
    int firmware = 12;
};

struct TreeShowcase {
    Device device;
    ui::TreeController ctrl{ui::wrap_struct_tree(device)};

    TreeShowcase() {
        ctrl.expand(ctrl.rows[0].id);
        ctrl.expand(ctrl.rows[1].id);   // "sensors"
        ctrl.on_row_clicked(1, ctrl.rows[1]);
    }

    void view(app::ViewBuilder& vb) { vb.tree(ctrl); }
};
```

<img src="../../screenshots/tree.svg" alt="A tree of a device struct, its sensors open, with a detail pane" width="360"/>

A click selects a row. The arrow, a double click, Enter, or Right and Left open and close it, as in Qt's `QTreeView`.

## From your own source

Any type with six methods is a tree source. Each node has an id, a `ui::TreeNodeId`
(a 64-bit number) the source picks:

```cpp
struct Chores {
    struct Node {
        std::string name;
        std::vector<ui::TreeNodeId> children;
        std::optional<bool> done;   // rooms have no box
    };
    std::vector<Node> nodes{{"Kitchen", {2, 3}, {}}, {"Garden", {4}, {}},
                            {"Dishes", {}, true}, {"Floor", {}, false}, {"Water the plants", {}, false}};

    std::size_t root_count() const { return 2; }
    ui::TreeNodeId root_at(std::size_t i) const { return i; }
    std::size_t child_count(ui::TreeNodeId id) const { return nodes[id].children.size(); }
    ui::TreeNodeId child_at(ui::TreeNodeId id, std::size_t i) const { return nodes[id].children[i]; }
    std::string label(ui::TreeNodeId id) const { return nodes[id].name; }
    bool has_children(ui::TreeNodeId id) const { return !nodes[id].children.empty(); }
};

struct Todo {
    Chores chores;
    ui::TreeController tree{ui::wrap_tree_storage(chores)};
    void view(app::ViewBuilder& vb) { vb.tree(tree, /*detail=*/false); }
};
```

Add any of these methods for more:

| Method | Gives |
|---|---|
| `std::optional<std::string> icon(id)` | a glyph from the icon font before the label |
| `std::string note(id)` | dimmed text after the label (a file's folder); the filter reads it too |
| `Tone tone(id)` | the icon's colour: `error`, `warning`, `info`, `added`, `modified`, `deleted`, `muted` or `normal` |
| `Tone label_tone(id)` | the label's colour, of the same tones; `normal`: the text's |
| `bool bold(id)` | the label in bold: the row that stands out (the manager among its agents) |
| `std::shared_ptr<const render::Image> image(id)` | an image before the label; it wins over the glyph |
| `std::vector<std::pair<std::string, std::string>> attributes(id)` | name and value lines in the detail pane |
| `std::optional<bool> checked(id)` and `void set_checked(id, bool)` | a checkbox on the node |
| `bool partly_checked(id)` | a dash in the box of a node that is not ticked, when some of what is under it is |
| `bool rename(id, std::string_view name)` | renaming in place; return false to refuse the name |
| `std::vector<std::string> actions(id)` and `void run_action(id, std::size_t)` | small action buttons after the row's words |
| `drag(id)`, returning any value | what the row carries when dragged out of the tree: a file's path for a prompt's `drop_target`, say; an empty `std::any` drags nothing |
| `std::optional<TreeNodeId> parent(id)` | the node above, none for a root: `reveal` and `expand` then find a node in a tree of any size (without it they give up after 4096 nodes) |

## Row actions

`actions(id)` gives a row one-character buttons, left to right; a click on the i-th one calls
`run_action(id, i)`. The buttons come right after the row's words (at its right edge when there is no room) and show while the row is hovered
(or selected, for touch screens); a click on one runs it and does not select the node. When a
long label leaves no room, they cover its end.

```cpp
std::vector<std::string> actions(ui::TreeNodeId id) const { return {"+", "x"}; }
void run_action(ui::TreeNodeId id, std::size_t i) { nodes[id].done = i == 0; }
```

Python: the same two methods; `actions` may return `None` for a row without buttons.

## `ui::TreeController`

The controller holds what the user did to the tree. Keep it next to its source.

| Member | Type | Meaning |
|---|---|---|
| `selected` | `Field<std::optional<TreeNodeId>>` | the current node; set it to select one node |
| `selection` | `Field<std::vector<TreeNodeId>>` | every selected node, in the rows' order |
| `on_move` | `std::function<void(node, target, ui::TreeDrop)>` | set: the user drags nodes; you move them in your data |
| `fit_rows` | `std::optional<std::size_t>` | with `vb.tree(ctrl, false)`: as tall as its rows, up to this many, then it scrolls; no room without rows. None: the room there is. In Python, `vb.tree(h, detail=False, rows="fit", max_rows=5)` |
| `activated` | `core::SenderHub<TreeNodeId>` | reports the node to open, on a double click or Enter, when `double_click_activates` is true |
| `double_click_activates` | `bool` | what a double click and Enter do. `true`: they activate the node (a file tree opens the file). `false`, the default: a double click renames when the source can, else opens or closes the row, and Enter opens or closes it. In Python it is always true |
| `filter` | `Field<TextField<>>` | the filter box's text; setting its `value` filters |
| `refresh()` | | reads the source again, after you changed it; open nodes whose id still exists stay open |
| `expand(id)` | | opens the node and the nodes above it; a lazy source's `child_count` and `child_at` are called as for a click. A leaf only gets its ancestors opened. An unknown id does nothing. It does not scroll, and neither does setting `selected` |
| `expand_all(ids)` | | `expand` for many nodes at once: the rows are read again one time, not once a node |
| `reveal(id)` | | shows the node, as a file tree's "show in files" does: opens the nodes above it (not the node itself), clears the filter when it hides the node, selects it alone and scrolls its row into view. An unknown id does nothing |
| `collapse(id)` | | closes the node; an unknown id does nothing |
| `is_expanded(id)` | `bool` | whether the node is open (open nodes stay open across `refresh()`; an id that left the source stays marked until it comes back) |

`ui::TreeDrop` is `Before`, `After` or `Inside`.

## The call

`vb.tree(controller, detail = true, filter = false)` places the tree.
With `detail`, a pane beside it shows the selected node's label and attributes.
Pass `false` to show the selection your own way, for example with
[`vb.pages`](../layout/tabs.md) following `controller.selected`.

With `filter`, a box above the rows filters them. The rows shown are the nodes whose label
holds every word typed there, ignoring case, and the nodes holding them, opened. A matching
node that holds no match shows closed, and opens to all its children. Clearing the box
brings the rows back as they were. In Python, `vb.tree(self.files, filter=True)`; the
handle's `filter` holds the text.

A Fuzzy toggle button right of the box (Alt+Z in the box) makes the words match fuzzily: letters in
order, so "gw" finds `get_widget` (see [Fuzzy matching](../text/find.md#fuzzy-matching)).
`controller.filter_fuzzy` holds it; in Python `vb.tree(h, filter=True, fuzzy=True)` starts it on
and the handle's `filter_fuzzy` reads and sets it.

## Open the node the app cares about

A debugger opens the stopped thread by itself:

```cpp
controller.expand(stopped_thread_id);   // its frames are asked for now, as for a click
controller.selected.set(top_frame_id);
```

There is no "expanded" callback. The source's `child_count` is not one either: the tree calls it
for every open node on every refresh (a click, a selection change, a filter keystroke), not only
when a node opens, and it cannot tell a first open from a repaint. A source that loads children on
demand should keep what it fetched: `child_count` returns the cached count at once and starts the
fetch the first time it is asked for a node, then calls `refresh()` when the answer arrives.

Finding a node's ancestors walks the source from the roots, visiting each node once, and gives up
after 4096 nodes (then `expand` does nothing). Pass ids that are in the tree.

## Using it

- A click selects a node. Ctrl+click adds to the selection, Shift+click selects a range. The
  arrow in front of a row opens or closes it; so does a double click, unless it renames.
- With `double_click_activates`, a double click and Enter also report the node to `activated`.
- Up and Down move; Shift with them extends the selection. Right opens a node, Left closes it.
- Space opens or closes the current node, or ticks its checkbox when it has one. Enter
  opens or closes it too, or activates it.
- F2 renames, when the source can. Enter keeps the name, Escape drops it. A refused name
  keeps the editor open, outlined in red.
- A click on an action button runs it (the source's `run_action`) and does not select the node.
- With `on_move` set, drag a node: on the middle of a folder it goes inside, near an edge
  before or after. A node never goes into its own subtree.
- With a source's `drag`, a row dragged onto another widget drops the value it gives there
  (`drop_target` of its type). With `on_move` too, the same drag still moves it inside the tree
  (`ui::CarryingDrag`: the tree gets the row, any other target what it carries).

## See also

- [Table](table.md), [List](list.md).
- [Drag and drop](../drag-and-drop.md).
