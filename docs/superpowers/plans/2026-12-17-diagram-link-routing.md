# Diagram link routing Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans. Steps use `- [ ]`.

**Goal:** a diagram link never runs through a card that is not one of its ends.

**Architecture:** a pure routing function over rects (`nodes/wire_route.hpp`), called by the
node board once per link per paint; the board draws, labels and hit-tests that one polyline.

**Tech Stack:** C++26, doctest, meson. Builds and tests on Coder workspace `prism`, one at a time.

**Spec:** `docs/superpowers/specs/2026-12-17-diagram-link-routing-design.md`

## Global Constraints

- No obstacle in the way: the route is exactly `polyline(wire_curve(from, to, axis))`.
- Strong geometry types (`core::Point`, `X`, `Y`); non-template code in `src/nodes/wire_route.cpp`.
- Backward links keep today's loop.

## Review Focus

- A gap between two stacked cards narrower than 2·margin is not a lane: the route goes round.
- Top-to-bottom diagrams route the same way, transposed.
- The click that selects a link follows the routed path, not the old straight curve.
- A label on a routed link does not sit on a card it detours round.
- Cards overlapping each other in a column form one obstacle span.

---

### Task 1: `routed_wire`

**Files:** Create `include/prism/nodes/wire_route.hpp`, `src/nodes/wire_route.cpp`,
`tests/test_wire_route.cpp`; modify `meson.build` (source list), `tests/meson.build` (headless map).

**Produces:** `std::vector<core::Point> routed_wire(core::Point from, core::Point to, WireAxis axis,
std::span<const core::Rect> obstacles, float margin);`

- [ ] Tests first: no obstacle → equals `polyline(wire_curve(...))`; one card on the straight
  path → no route point and no route segment inside the card grown by margin, ends are `from`
  and `to`; two stacked cards with a wide gap → the route passes between them; a gap narrower
  than 2·margin → it goes round both; vertical axis mirrors the first case; backward link → the
  plain curve.
- [ ] Run on Coder: RED (missing header).
- [ ] Implement; GREEN.
- [ ] Commit.

### Task 2: the board draws routed links

**Files:** `src/app/node_board_paint.cpp`, `tests/test_diagram.cpp`.

- [ ] Tests first: cards A, B, C in a row, link A→C: no drawn polyline point of the link inside
  B; its label not over B; a click on the routed wire's detour selects it (on_link_click).
- [ ] RED, then `LinkRun` carries its route; draw, dashes, head, label and `link_at` use it.
- [ ] Full suite GREEN; commit.

### Task 3: docs

- [ ] The Diagram widget page says links go round the cards in their way; commit.
