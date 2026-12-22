#pragma once

#include <prism/core/types.hpp>
#include <prism/nodes/wire_geometry.hpp>

#include <span>
#include <vector>

namespace prism::nodes {

// A link's path from `from` to `to` that goes round `obstacles` (the cards between its ends):
// with none in the way, exactly polyline(wire_curve(from, to, axis, shortest)). Else, column by column
// along the axis, the first card the curve meets and the cards overlapping it across give a
// lane, the free height (width, for vertical) nearest to where the plain curve crosses them,
// clear of each by `margin`; the path curves to the lane, runs straight past the column, and
// goes on. A backward link (`to` before `from` along the axis) keeps the plain curve.
// `taken`: lanes of links routed before; a lane stays margin / 2 from each, so links through one
// gap run side by side rather than on top of each other.
struct Route {
    std::vector<core::Point> path;
    std::vector<core::Rect> lanes;   // the straight runs past each column, zero-thick, for `taken`
};
Route routed_wire(core::Point from, core::Point to, WireAxis axis, std::span<const core::Rect> obstacles,
                  float margin, std::span<const core::Rect> taken = {}, float shortest = min_reach);

} // namespace prism::nodes
