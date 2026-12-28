# Accessibility

**Status:** the metadata is in place; the bridge to the platform screen readers is deferred
(decided 2026-11-01: not worth the cost until someone needs it).

## What exists

- A widget describes itself: `Widget<T>::access_role` says what it is, and a
  `Widget<T>::describe(field, AccessInfo&)` fills an `AccessInfo` (`include/prism/ui/access.hpp`):
  role, name, value, numeric value and range, checked/selected/expanded. `describe` is optional:
  `Widget<Password<T>>` declares a role and no `describe`, so its value is never named. An empty
  name falls back to `WidgetNode::name`, which a reflected member's name fills.
- `ui::Role` values are AccessKit's `Role` discriminants (accesskit 0.25), so a bridge converts with a
  `static_cast`. Compute new ones from the crate source (count the variants of `pub enum Role` in
  `accesskit-0.25.0/src/lib.rs` from static.crates.io), never by hand, and check that the method
  reproduces the values already in the enum.
- `app::build_access_tree(tree)` (`include/prism/app/access_tree.hpp`) turns the widget tree into a
  tree of `AccessNode`s: what a bridge sends as its initial tree. Tables, lists, trees and tab pages are nodes
  that hold what is in them; stacks, splits and scroll areas are not nodes.
- What a widget shows without a widget of its own are its *parts* (`WidgetNode::access_parts`), nodes with the
  id 0: a table's titles, rows and cells, the links and pictures of a page, the lines that open and close a
  section, and the "…" of hidden lines. Only those on screen are there; `row_index` and `row_count` place a row
  among all, `level` a tree item's depth, and `step` what an increment moves a number by.
- Tests: `tests/test_access.cpp` for the tree; `describe` is checked in the tests of the widgets
  that define one.

## What a bridge needs

1. **AccessKit through its C API** (`accesskit-c`): either Rust in the build, or prebuilt libraries
   for every platform and every Python wheel.
2. **One platform adapter per OS**: AT-SPI over D-Bus on Linux, UI Automation on Windows,
   NSAccessibility on macOS, each attached to the SDL window (AccessKit's C examples include SDL).
3. **Bounds**: `AccessNode::bounds` is each node's rectangle in the window, as last laid out; the bridge
   adds the window's place.
4. **Actions** from the screen reader (click, focus, increment/decrement, set value, scroll), routed
   back into the widget tree as input.
5. **Incremental updates**: send the nodes whose `AccessInfo` changed after each publish, plus focus.
6. **Text details** for text widgets (character positions, selection), from `ui/text_metrics.hpp` and
   the edit states.

The metadata needs no platform: `build_access_tree` is pure, and `tests/test_access.cpp` checks it
headless. What needs a real screen reader is the bridge itself, AT-SPI, UI Automation or
NSAccessibility on the other end, on each platform. That, and the Rust dependency, is why it is
deferred.

## Keeping it ready

- New widgets declare `access_role`, and `describe` where their value is worth reading.
- Don't let `AccessInfo` grow platform-specific fields; it mirrors AccessKit's node properties.
