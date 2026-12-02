# Dock auto-hide side bars Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans. Steps use checkbox (`- [ ]`) syntax.

**Goal:** QtADS-style auto-hide: a dock panel moves to a side bar tab on a dock edge and slides
over the dock on click or resting hover, hiding on outside press, focus leaving or Escape.

**Architecture:** layout data + pure functions in `ui/dock.hpp`; two general tree hooks
(`on_outside`, `on_rest`) in WidgetTree and event routing; a `SideBar` delegate; the dock builder
frames the dock with side bars and puts the open panel on its layers; Python exposes the data;
Candide saves it.

**Tech Stack:** C++26, doctest, nanobind, Python/pytest (Candide).

**Spec:** `docs/superpowers/specs/2026-12-02-dock-auto-hide-design.md`

## Global Constraints

- Builds and tests on Coder workspace `prism`, one at a time, foreground.
- No commit pushed without the user's consent.
- Default open size: 280 px left/right, 200 px top/bottom. Resting-hover delay: 400 ms.
- Core headers SDL-free; no virtual widget bases (a `Widget<SideBar>` specialization).
- Check the no-reflection and clang+libc++ syntax of changed headers locally before the end.

## Review Focus

1. A saved layout naming an auto-hidden panel the app no longer has: dropped, no crash (Task 1).
2. Auto-hiding the last panel of the dock's only group: the dock body shows empty, the side tab works (Task 1, Task 4).
3. The open panel's own side tab pressed: closes it, does not close-then-reopen (Task 4).
4. A press outside the open panel lands on its target too (the editor gets its caret) (Task 2, Task 4).
5. Docking back when its mates have left: along its edge (Task 1).

---

### Task 1: layout data and pure functions

**Files:** Modify `include/prism/ui/dock.hpp`; Test `tests/test_dock.cpp`.

**Produces:**
- `enum class DockSide : std::uint8_t { Left, Right, Top, Bottom };`
- `struct AutoHidden { std::string name; DockSide side = DockSide::Left; float size = 0.f; std::vector<std::string> mates{}; bool operator==(const AutoHidden&) const = default; };` (size 0: the default for its side)
- `DockLayout::auto_hidden` (`std::vector<AutoHidden>`), `DockLayout::auto_open` (`std::string`).
- `DockSide nearest_side(const DockNode& root, const std::string& name)`
- `float auto_hide_size(const AutoHidden&)` → size, or 280 / 200.
- `DockLayout auto_hide_panel(DockLayout, const std::string& name, std::optional<DockSide> side = {}, std::size_t index = npos)` — out of its group (pruned), floating or closed lists; mates recorded; appended (or at `index` among that side's panels); re-auto-hiding moves it.
- `DockLayout dock_auto_hidden(DockLayout, const std::string& name)` — back beside a present mate (that group, shown), else `dock_panel_at_edge` on its side's zone; auto_open cleared if it.
- `DockLayout toggle_auto_open(DockLayout, const std::string& name)`; `DockLayout close_auto_open(DockLayout)`.
- `std::vector<std::string> auto_hidden_on(const DockLayout&, DockSide)`.
- `fitted`: auto-hidden names count as seen; unknown ones dropped; `auto_open` cleared unless auto-hidden. `move_panel` / `insert_panel` / `dock_panel_at_edge` of an auto-hidden panel take it out of `auto_hidden` first.

- [ ] Tests (red first): "auto_hide_panel takes a panel to the side bar of its nearest edge, remembering its mates"; "dock_auto_hidden puts it back beside its mates, else along its edge"; "fitted keeps auto-hidden panels out of the groups and drops unknown ones"; "a side tab dropped on another edge moves it there, at the slot"; "a group tab dropped on a group takes an auto-hidden panel out of its side bar"; "auto-hiding the dock's last panel leaves an empty root".
- [ ] Implement; full suite; commit `feat(dock): auto-hidden panels in the layout`.

### Task 2: light dismiss and resting hover

**Files:** `include/prism/ui/node.hpp` (Node fields), `include/prism/app/widget_node.hpp` (copied fields), `include/prism/app/widget_tree.hpp`, `src/app/widget_tree.cpp`, `include/prism/app/event_routing.hpp`, `include/prism/app/view_builder.hpp`; Test `tests/test_outside_and_rest.cpp` (registered in `tests/meson.build` headless_tests).

**Produces:**
- `Node::on_outside` / `WidgetNode::on_outside` (`std::function<void()>`), `Node::on_rest` / `WidgetNode::on_rest` (`std::function<void()>`).
- `ViewBuilder::dismissable(std::function<void()> on_outside, auto&& fn)` → a column container with it; `ViewBuilder::on_rest(std::function<void()>)` sets it on the last placed leaf... (rather: `LeafHandle.on_rest(fn)` if leaf handles exist; else a `rests(fn, auto&& build)` container whose hover counts for any child).
- `WidgetTree::notify_outside(WidgetId target)` (0: nothing): runs `on_outside` of every node not holding `target`; called on a press (before dispatch, the press still routed) and from `set_focused`/`clear_focus`.
- Escape: a KeyPress Escape with focus inside a node with `on_outside` runs it.
- Resting: the hovered node (or an ancestor with `on_rest`) arms `rest_due = now + 400 ms`; `next_wake` includes it; `tick` runs it once if still hovered.

- [ ] Tests (red first): "a press outside a dismissable runs its on_outside, and the press still reaches its target"; "a press inside does not"; "focus moving out runs it"; "Escape inside runs it"; "the pointer resting 400 ms on a node runs on_rest once; leaving before does not".
- [ ] Implement; full suite; commit `feat(app): light dismiss and resting hover`.

### Task 3: SideBar delegate

**Files:** `include/prism/ui/side_bar.hpp` (+ `src/ui/side_bar.cpp` if non-template), `include/prism/ui/delegate.hpp` include; Test `tests/test_pixels.cpp` and `tests/test_dock.cpp`.

**Produces:** `struct SideBar { std::vector<std::string> titles; DockSide side; std::optional<std::size_t> open; bool operator==... }`; `Widget<SideBar>` drawing tabs along the bar (left: text angle 90, right: -90, top/bottom: 0), the open one highlighted; `std::optional<std::size_t> side_tab_at(const SideBar&, Size, Point, const Theme&)`; thickness `side_bar_thickness(theme)` ≈ text line height + 8.

- [ ] Tests: tab hit-testing along a left bar; pixel test "a left side bar draws its tab title rotated, inside the bar" (ink taller than wide), at 1x and 2x.
- [ ] Commit `feat(ui): SideBar, a dock edge's tabs`.

### Task 4: the dock builds side bars and the open panel

**Files:** `include/prism/app/dock_builder.hpp`, tab actions in `view_builder.hpp`/tab bar delegate for the "Auto-hide" action; Test `tests/test_dock.cpp`.

- Frame: with any auto-hidden panel, the dock is `vstack{top bar?, hstack{left bar?, body, right bar?}, bottom bar?}`; else as today.
- Body: `layers` of the root parts, floating cards (browser), and the open panel's card at its edge rect (huge coordinates clamped), wrapped in `dismissable(close_auto_open)`, with a title bar: title, pin button (`dock_auto_hidden`), close if closable.
- Side bar widget: press on tab i → `toggle_auto_open`; `on_rest` → open the rested tab; drag source PanelDrag; target: drop → `auto_hide_panel(name, side, slot)`.
- Group tabs: an "Auto-hide" action (`TabActions::auto_hide`), button beside float; drop from a side tab onto a group = `move_panel`.
- `content_stale` also compares auto_hidden and auto_open.
- [ ] Tests: "a panel auto-hidden shows a side tab, not its group"; "pressing the side tab opens the panel over the dock, pressing it again closes it"; "a press in the editor closes the open panel and reaches the editor"; "the pin button docks it back beside its mates"; "dragging a side tab onto the right bar moves it there"; "an open panel keeps its widgets' state across hide and show".
- [ ] Commit `feat(dock): side bars and auto-hide`.

### Task 5: Python, docs, showcase

**Files:** `python/src/prism_ext.cpp` (+ dict conversion), `python/tests/test_prism_python.py`, `doc/widgets/docking.md`, `doc/integrations/python-reference.md`, `examples/widget_gallery` (dock page if any).

- `layout.auto_hidden` ↔ `[{"name", "side": "left"|"right"|"top"|"bottom", "size", "mates"}]`, ValueError on an unknown side; `layout.auto_open` str.
- [ ] Test "auto_hidden round-trips and keeps the panel out of the dock"; docs section "Auto-hide"; commit.

### Task 6: Candide saves auto-hidden panels

**Files:** `src/candide/app.py` (`_save_layout`, `_initial_layout`), `tests/test_app.py`.
- [ ] Test: a layout saved with Files auto-hidden on the left comes back so; commit.
