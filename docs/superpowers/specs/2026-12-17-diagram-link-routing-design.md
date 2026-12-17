# Diagram links go around cards (design)

## Why

A diagram link is one curve from its source card to its target card. When a card sits between
them (a link that skips a column), the curve runs straight through that card. Seen in Candide on
agent-written Mermaid diagrams: `DiagramsPlugin`'s four links to the "Plain data" group all
crossed `CoreLsp`, so the picture said `CoreLsp` does what it does not, and the card hid one of
the labels. A diagram that lies is the feature's anti-goal.

## Approaches

- A. Layout-time routing (layered drawing with dummy nodes per skipped column). Cleanest, but the
  waypoints are only right after a tidy: a card dragged by hand breaks them, and tidy lays groups
  out one block at a time, which makes dummies across blocks hard.
- **B. Paint-time routing (chosen by the user).** When a link is drawn, the cards between its ends
  are obstacles; the curve bends through the nearest free gap of each column it crosses. Works
  after a hand move and across groups; tidy is untouched. Cost: a full column forces a detour
  round its top or bottom.

## Design

- A pure function in `prism::nodes` (`wire_route.hpp`): `routed_wire(from, to, axis, obstacles,
  margin) -> polyline`. No obstacle in the way: exactly `polyline(wire_curve(from, to, axis))`, so
  every drawing without the problem is unchanged. Otherwise, left to right, the first card the
  curve meets and the cards overlapping it across (one column) give a lane: the free height
  nearest to where the straight curve would cross that column, clear of every one of them by
  `margin`. The route is a `wire_curve` to the column's near side at the lane height, straight
  across, then on to the next column or the target. Vertical axis: the same, transposed.
- The board computes each link's route once per paint, with every card but its two ends as
  obstacles, and uses that one polyline to draw the stroke and its dashes, the head, the label
  (placed along the route) and the hit test.
- Backward links (target before source along the axis) keep today's loop.

## Left to the builder / deliberately cut

- Links through the same gap share its lane (they meet and part); a `simplify:` note names lane
  offsets per link as the upgrade.
- A connecting curve that meets another card after a detour is not re-routed past a bounded
  number of columns.
