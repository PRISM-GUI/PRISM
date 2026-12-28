# Scene Snapshot

## Overview

The `SceneSnapshot` is the central data structure in PRISM's pipeline. It is a complete, immutable, plain-data description of what should be on screen at a given moment. The render thread only ever reads snapshots — it never modifies them.

## Structure

```cpp
struct SceneSnapshot {
    uint64_t                                       version;
    WindowColors                                   window;
    Size                                           viewport;
    std::vector<std::pair<WidgetId, Rect>>         geometry;          // resolved layout
    std::vector<Rect>                              visible;           // parallel: the part a click reaches
    std::vector<float>                             scale;             // parallel: the zoom it is drawn at
    std::vector<std::shared_ptr<const DrawList>>   draw_lists;        // parallel to geometry
    std::vector<uint32_t>                          z_order;           // back-to-front indices
    DrawList                                       title_bar;         // the window's own title bar
    float                                          menus_right;
    DrawList                                       overlay;           // drawn last, unclipped
    std::vector<std::pair<WidgetId, Rect>>         overlay_geometry;  // hit regions for overlays
    std::vector<std::pair<WidgetId, Rect>>         overlay_placed;
    std::vector<std::pair<WidgetId, Rect>>         scrollbar_geometry;
    bool                                           draws_unseen;

    // Instrumentation filled by WidgetTree::build_snapshot() (debug inspector, perf_lab)
    double build_time_ms; std::size_t dirty_widget_count, draw_command_count,
                                      approx_bytes, layout_pass_count, layout_nodes_reused;
    std::chrono::steady_clock::time_point built_at;
};
```

`geometry`, `draw_lists`, and `z_order` are parallel — `z_order[i]` indexes both. Draw lists are
`shared_ptr<const DrawList>`: a widget that did not change shares its draw list with the previous
snapshot instead of copying it. `const` guarantees no one mutates an entry another snapshot still
holds. The one exception, `resolve_clips()`, only touches entries built fresh this frame (see the
comment in `include/prism/render/scene_snapshot.hpp`).

## Versioning

Each snapshot carries a monotonically increasing `version` number. This serves as:

- Frame correlation ID in traces (link app-side publish to render-side consume).
- Debugging aid — log which version is being rendered vs published.

It is not a layout cache key: reuse is decided per widget by its dirty marks
(`link_layout_cache` in `app/widget_tree_layout.hpp`), and `layout_nodes_reused` counts what was
kept.

## Publication Model

Each publish builds a new snapshot and hands it to the backend through the window's snapshot slot:
`atomic_cell` where the library has `std::atomic<std::shared_ptr>`, a mutex-guarded cell where it
does not, and four reused slots in a framebuffer target's runtime. The render thread loads the
latest. Unchanged widgets are reused by pointer (structural sharing), so the cost of a publish is
layout + the dirty widgets' `record()` + one vector of pointers — not a deep copy.
Layout nodes are kept from the previous publish wherever nothing below a widget changed; the
snapshot counts them in `layout_nodes_reused`. A pass runs twice when a virtual list or table
viewport changed (`layout_pass_count`).

The app thread also keeps the published snapshot to hit-test input against it
(`include/prism/app/window_registry.hpp`). That is a read-only use; the snapshot is never mutated
after publication.

## Open Questions

- Reusing one snapshot across publishes on the desktop. `SceneSnapshot::clear()` keeps every
  vector's capacity and `build_snapshot(SceneSnapshot&)` fills a snapshot in place, which is what a
  framebuffer target's four slots do; `model_app` still allocates a snapshot per publish.
