#pragma once

#include <prism/core/types.hpp>
#include <prism/nodes/wire_geometry.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace prism::nodes {

// A diagram's links that go back (their target is not after their source along the axis) and those
// of a card to itself. Each runs along a lane beside the cards between its ends, rather than behind
// them: out of the side of its source, past the cards, into the same side of its target. A side with
// a card in the way is left, or entered, through the gap after, or before, the card. Shorter links
// take the inner lanes, so loops within loops do not cross.

struct BackLink {
    std::size_t from, to;   // among the cards
    float label;            // how much room its label takes beside the lane; 0 without one
};

struct BackRoute {
    std::vector<core::Point> path;
    core::Point middle;     // of its lane, where the label goes
    bool before;            // the lane, and the label beside it, are above the cards (left of them when vertical)
};

bool goes_back(const core::Rect& from, const core::Rect& to, WireAxis axis);

// One route per link, in their order. `gap`: from a card to a lane, and between two lanes.
std::vector<BackRoute> back_routes(std::span<const BackLink> links, std::span<const core::Rect> cards, WireAxis axis, float gap);

} // namespace prism::nodes
