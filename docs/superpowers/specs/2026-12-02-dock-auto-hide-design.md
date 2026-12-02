# Dock auto-hide side bars — design

**Date:** 2026-12-02. **Asked by the user:** "sidebar + auto hide features as QtADS does, this
would allow to move the file tree to the side bar with auto hide". Approved sketch in the
conversation; the user added: open on hover, and drag a side tab from one edge to another.

## Intent

A dock panel can leave its group for a **side bar** on one of the dock's four edges. There it
is a tab, written along the edge. Clicking the tab, or resting the pointer on it, slides the
panel over the dock; it hides again when the user clicks elsewhere, moves focus elsewhere, or
presses Escape. Its pin button docks it back where it was. Candide uses it to keep the file
tree out of the way until wanted.

## Goals

- `DockLayout` holds the auto-hidden panels (name, side, open size, the group mates it docks
  back beside) and the one shown now. Saved with the rest of the layout.
- A group's tab menu (the actions a tab already has: float, close) gains **Auto-hide**: the
  panel goes to the side bar of the dock edge its group is nearest to.
- Side bars: shown only on an edge holding at least one panel. Left/right tabs have rotated
  titles (text angle 90° / -90°, already drawn by the SDL and software backends).
- A side tab: click toggles the panel; the pointer resting on it ~400 ms opens it; it is a drag
  source (PanelDrag, as a group tab): dropped on another side bar it moves there (at the slot),
  dropped on a group it docks there; a group tab dropped on a side bar auto-hides that panel.
- The open panel lies over the dock along its edge (left/right: full height, `size` wide;
  top/bottom: full width, `size` tall), on the dock's layers, as floating cards are. It keeps its
  widgets (same `panel_key`), so caret, scroll, selection survive.
- It hides when a press lands outside it (the press still reaches its target), when focus
  moves outside it, or on Escape with focus inside it.
- Its title bar has the pin button: docks it back beside its mates (the panels that shared its
  group), else along its edge (`dock_panel_at_edge`).
- Python: `layout.auto_hidden` (list of dicts: name, side, size, mates) and `layout.auto_open`,
  read and write, so Candide saves and restores them.
- Candide saves them with its layout file.

## Non-goals

- The slide animation (it appears at once).
- Resizing the open panel by dragging its edge (`size` is settable from code; a later handle).
- A VS Code-like activity bar of icon buttons.

## Approaches

1. **Overlay on the dock's own layers** (chosen): the dock already draws floating cards over
   itself with `vb.layers`, clamped to its area. The open auto-hide panel is one more layer.
   Local to the dock builder; widgets kept by key as for cards.
2. Reuse the popup system: it would bring outside-click and Escape for free, but popups are
   cards placed by the window's popup layout (centred, margins), keyboard-modal rules, one open
   at a time across the app; bending it to an edge-anchored panel touches the whole popup stack.
3. A real split column that appears and disappears: shifts the editor on every open; not what
   QtADS does.

## Framework pieces this needs (general, not dock-only)

- **Light dismiss:** a node may carry `on_outside` — run when a press lands outside it (not
  swallowed) or focus moves outside it, and on an unhandled Escape with focus inside. WidgetTree
  keeps the ids of such nodes; routing calls `notify_outside(target)`.
- **Resting hover:** a node may carry `on_rest` — run once the pointer has rested on it for a
  delay; armed on mouse move like the tooltip, fired from `WidgetTree::tick`, cancelled when the
  hover leaves.
- **SideBar delegate:** `ui::SideBar { titles; side; open }` — one widget per edge; draws the
  tabs (rotated on left/right), hit-tests which tab a point is on.

## Decisions (mine, the user asleep)

- Default open size: 280 px for left/right, 200 px for top/bottom.
- Nearest edge: from the group's path in the root (first part of a side-by-side split: left,
  last: right; first of a stacked split: top, last: bottom; in between: deeper); none: left.
- Opening a panel shows only that one; another tab replaces it.
- A press on the open panel's own side tab toggles it closed (not a light-dismiss + reopen).
- Panels unknown to the app are dropped from `auto_hidden` by `fitted`, as from `floating`.
