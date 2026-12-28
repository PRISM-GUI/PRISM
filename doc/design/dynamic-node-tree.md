# Dynamic Node Tree: Universal Construction Layer

## Status: Implemented (Phase 3.6)

## Overview

`Node` is a type-erased intermediate between user UI descriptions and `WidgetNode`. It enables PRISM to work on both C++26 (with P2996 reflection) and C++23 (without reflection) compilers through a single codebase.

Both construction paths converge to the same `Node` tree, which is then converted to `WidgetNode` in a single pass:

```
C++26 path:    struct with Field<T> members  →  reflection walk    →  Node tree  →  WidgetNode tree
C++23 path:    struct with view() method     →  ViewBuilder calls  →  Node tree  →  WidgetNode tree
                                                                                  ↑ same output
```

## Key Design Decisions

**Node is internal.** Users interact with `ViewBuilder` (via `view()`) or reflection. The `Node` layer is not exposed as public API. Future phases may promote it for dynamic UI construction.

**Reflection is not behind two switches.** `#if __cpp_impl_reflection` runs through
`app/widget_tree.hpp`, `app/view_builder.hpp` (`widget_tree_reflect.hpp`), `ui/widget_node.hpp` and
the enum helpers (`ui/delegate.hpp`, `ui/enum_names.hpp`): the blocks it guards are the reflection
walk, the reflected names and the enum tables. Outside them both compilers take one path.

**Pre-C++26 requirement:** All model structs must provide a `view()` method. The `has_view` concept detects this via duck typing.

## Node Structure

```cpp
// include/prism/ui/node.hpp
struct Node {
    WidgetId id = 0;
    bool is_leaf = false;
    LayoutKind layout_kind = LayoutKind::Default;
    std::vector<Node> children;

    // Type-erased — captures Widget<T> calls
    std::function<void(WidgetNode&)> build_widget;

    // Type-erased — captures Field<T>::on_change()
    std::function<Connection(std::function<void()>)> on_change;

    // Canvas dependencies — multiple fields can trigger redraw
    std::vector<std::function<Connection(std::function<void()>)>> dependencies;
};
```

## Factory Functions

Defined in `include/prism/ui/widget_node.hpp` (after the `WidgetNode` definition, since lambdas need
the complete type). Each takes the tree's `WidgetId& next_id`, so the ids follow one counter:

- **`node_leaf<T>(Field<T>&, WidgetId&)`** — creates a leaf Node that type-erases a `Field<T>` and its `Widget<T>`. The `build_widget` lambda captures what the delegate offers: `record()`, `handle_input()`, and the optional `focus_policy`, `access`, `intrinsic_width`, `expand`, shortcut and menu hooks.

- **`node_canvas<T>(T&, WidgetId&)`** — creates a canvas Node for models with a `canvas(dl, rect, node)` method. The `build_widget` lambda wires the model's `canvas()` to the WidgetNode's draw callback, and `handle_canvas_input` to its input when the model has one.

## Pipeline

The `WidgetTree` constructor runs four passes: `build_node_tree(model)` turns the model into a Node
tree, `build_widget_node` converts it to WidgetNodes, `connect_on_change_dirty` and
`connect_deps_dirty` connect each node's changes to `set_dirty(id)`, and `build_index` fills the
`WidgetId → WidgetNode*` map. The marks are then cleared, so the first publish draws everything.

### 1. `build_node_tree(Model&)`

A model with a `view()` method uses it: `model.view(vb)` fills the tree, and with reflection the
walk records the field names as the labels. A model without one is walked by reflection
(`__cpp_impl_reflection`): `node_leaf` for a `Field<T>`, `State<T>` skipped, nested structs
recursed into, `[[=core::skip]]` members left out. Without reflection, `static_assert(has_view<Model>)`
makes a model with no `view()` a compile error.

### 2. `build_widget_node(Node&)`

Recursive conversion. Each Node becomes a WidgetNode. Leaf nodes get their `build_widget` lambda called. Container nodes recurse into children. Layout kind is propagated.

### 3. `connect_on_change_dirty(Node&, WidgetNode&)` and `connect_deps_dirty(Node&, WidgetNode&)`

Walk both trees in parallel. For each leaf Node with an `on_change`, the connection calls
`WidgetTree::set_dirty(id)`; for a canvas node, each of its `dependencies` does.

### 4. `build_index(WidgetNode&)`

Populates the `WidgetId → WidgetNode*` lookup map for hit testing and input routing.

## ViewBuilder

`ViewBuilder` targets a `Node&` and maintains a `std::vector<Node*>` stack:

- `vstack(args...)` → variadic, auto-dispatches each arg via `field_type`/`block_type` concepts
- `hstack(args...)` → same, but wraps in a Row container
- `hstack(fn)` / `vstack(fn)` → lambda overloads for mixed content (spacer, canvas inside)
- `widget(field)` → low-level: calls `node_leaf<T>(field)`, appends to current container
- `block(model)` → low-level: calls `build_node_tree(model)`, appends children
- `canvas(model)` → calls `node_canvas(model)`, returns `CanvasHandle`
- `spacer()` → appends spacer Node

`CanvasHandle` holds a `Node&` and provides `depends_on(field)` which pushes to `node.dependencies`.

## Traits (No Reflection Required)

`include/prism/core/traits.hpp` provides `is_field_v<T>`, `is_state_v<T>`, `field_type`, and `block_type` via pure SFINAE/concepts — no reflection dependency. The concepts drive `vstack`/`hstack` variadic dispatch. The traits are used by `build_node_tree` on the reflection path to classify struct members.

## Enum Support

`delegate.hpp` provides `enum_count<T>()`, `enum_label<T>(i)`, `enum_index<T>(v)`, `enum_from_index<T>(i)`:

- With reflection: uses P2996 `enumerators_of` and `identifier_of`
- Without reflection: delegates to `magic_enum` (fetched as Meson wrap)

## Files

| File | Role |
|------|------|
| `include/prism/ui/node.hpp` | `Node` struct definition |
| `include/prism/core/traits.hpp` | `is_field_v`, `is_state_v` (SFINAE, no reflection) |
| `include/prism/ui/widget_node.hpp` | `node_leaf`, `node_canvas` |
| `include/prism/app/view_builder.hpp` | `ViewBuilder` (the `view()` DSL) |
| `include/prism/app/widget_tree.hpp` | `build_node_tree`, `build_widget_node`, `connect_on_change_dirty`, `connect_deps_dirty` |
| `include/prism/ui/delegate.hpp` | `LayoutKind` enum, conditional enum helpers |
| `include/prism/core/reflect.hpp` | Reflection utilities, guarded behind `#if __cpp_impl_reflection` |
| `meson.build` | Conditional `-freflection` flag |
| `src/meson.build` | Conditional magic_enum dependency |

## Future

- **Runtime tree mutation** (`add_leaf`/`remove_subtree`) for dynamic UIs
- **Node as public API** for JSON editors, plugin systems, Python bindings
- **Sugar:** builder pattern, path lookup, declarative rules, schema-driven construction
