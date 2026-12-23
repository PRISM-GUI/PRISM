#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace prism::nodes {

// How a map of what uses what reads: which links make its skeleton, and which only repeat it.
struct Dependency {
    std::size_t from, to;   // `from` uses `to`
    int weight = 1;         // how much of it
};

// needed: the only way from one end to the other; implied: a longer way through needed links joins its
// ends too; backward: part of a circle, and the lightest place to cut it.
enum class LinkRole : std::uint8_t { needed, implied, backward };

// The place of each of `count` items in a line where the links that run backward weigh as little as
// found (0 when there is no circle). Items that could go either way keep their order.
// The exact minimum is the feedback arc set problem, which is NP-hard: this is the greedy of Eades, Lin and
// Smyth (https://doi.org/10.1016/0020-0190(93)90079-O), then each item moved to its best place until none gains.
std::vector<std::size_t> dependency_ranks(std::size_t count, std::span<const Dependency> links);

// The role of each link, in their order, for those ranks. A link of an item to itself is needed.
std::vector<LinkRole> dependency_roles(std::span<const std::size_t> ranks, std::span<const Dependency> links);

} // namespace prism::nodes
