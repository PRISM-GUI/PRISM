# Draw List

## Overview

A `DrawList` is a flat array of typed draw commands recorded by a widget. It is the immediate-style capture mechanism — widgets describe *what* to draw, not *how* to draw it. The backend interprets draw commands into actual pixels.

## Command Set

```cpp
using DrawCmd = std::variant<FilledRect, RectOutline, TextCmd, ClipPush, ClipPop,
                             RoundedRect, GradientRect, Line, Polyline, Circle, FilledPolygon,
                             ImageCmd>;
```

Current commands (`include/prism/render/draw_list.hpp`):

| Command | Fields | Purpose |
|---|---|---|
| `FilledRect` | rect, color | Solid rectangle fill |
| `RectOutline` | rect, color, thickness | Rectangle stroke |
| `TextCmd` | text, origin, size, color, angle, anchor, font | Text at a position, optionally rotated / centred, in a `FontStyle` (family, bold, italic) |
| `ClipPush` | rect | Push a clip rectangle onto the clip stack |
| `ClipPop` | — | Pop the clip stack |
| `RoundedRect` | rect, color, radius, thickness | Rounded box; a radius of 0 draws square corners |
| `GradientRect` | rect, from, to, axis, radius | A fill that ramps across the rect or down it, with rounded corners |
| `Line` | from, to, color, thickness | Single segment |
| `Polyline` | points, color, thickness | Plot series, connected segments |
| `Circle` | center, radius, color, thickness | Markers, filled or stroked |
| `FilledPolygon` | points (triangle-strip order), color | Plot fills, arbitrary filled shapes |
| `ImageCmd` | image, rect, alpha, tint | An image scaled to fit its rect; `alpha` and `tint` multiply its own |

## Strong Coordinate Types

All coordinates use zero-cost strong types from `types.hpp` — a `Scalar<Tag>` template with per-direction tags:

| Type | Tag | Role |
|---|---|---|
| `X`, `Y` | `XTag`, `YTag` | Positions (cannot be added, scaled, or mixed) |
| `DX`, `DY` | `DXTag`, `DYTag` | Offsets (addable, scalable) |
| `Width`, `Height` | `WidthTag`, `HeightTag` | Dimensions (addable, scalable) |

Composite types: `Point{X, Y}`, `Offset{DX, DY}`, `Size{Width, Height}`, `Rect{Point origin, Size extent}`.

Affine algebra is enforced at compile time via trait specializations:
- `Point - Point = Offset`, `Point + Offset = Point`
- `Width + Width = Width`, `Width * float = Width`
- `X + X` = **compile error**, `X + Y` = **compile error**, `X * float` = **compile error**

Raw floats are extracted via `.raw()` only at system boundaries (SDL backend).

## Local Coordinate System

`clip_push(Point origin, Size extent)` establishes a local coordinate system. Drawing at `{0,0}` inside a clip means "top-left of the clipped region." DrawList maintains a private offset stack and applies the cumulative offset to all draw commands at record time. Nested clips compose additively (push/pop stack semantics). The backend receives absolute coordinates — no backend changes needed.

## Design Principles

- **Flat array**: contiguous in memory, cache-friendly, one vector handed to the render thread.
- **Discriminated union**: `std::variant` — no vtables, no allocation for the command itself. A
  text, a polyline's points and an image own their memory.
- **Extensible**: adding a new command = add a struct + add it to the variant. No interface changes.
- **Backend-agnostic**: commands describe geometry and color, not GPU state or API calls.
- **Type-safe coordinates**: strong types prevent axis/role confusion at compile time with zero runtime cost.

## Future Commands

- `Path` — general vector path for complex shapes.

## Serialisation

DrawList should be serialisable for:

- Deterministic replay (record a session, replay for debugging).
- Visual regression tests (compare serialised draw lists across runs).
- Network transparency (remote rendering).

Every command is plain data except `ImageCmd`, which holds a `std::shared_ptr<const Image>`: a
serialiser writes that image once and names it.

## Open Questions

- Batching strategy — should the draw list pre-sort by command type for the backend?
- Anti-aliasing hints — per-command or global render setting?
