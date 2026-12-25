#pragma once

#include <prism/core/types.hpp>
#include <prism/nodes/graph.hpp>

#include <cstdint>
#include <map>
#include <vector>

namespace prism::nodes {

// The gaps tidy leaves between two columns and between two cards of a column, in graph units.
// wrap_aspect: if above 0, the cards with no links leave the first column for a grid under the
// drawing, with the fewest columns that make it no taller than wrap_aspect times its width, filled
// a row at a time; 0 keeps them at the end of the first column.
struct TidySpacing {
    float column_gap = 80.f;
    float row_gap = 40.f;
    float wrap_aspect = 0.f;
};

// Which way the columns run: left to right, or (the transposed layout) top to bottom.
enum class TidyDirection { left_to_right, top_to_bottom };

using GroupId = std::uint32_t;   // 0 is no group

// A group's frame: padding on every side, and a band for the title above the cards, in graph units.
inline constexpr float group_padding = 16.f;
inline constexpr float group_title_band = 22.f;

inline constexpr float max_label_room = 320.f;   // of a longer one the end goes under a card
inline constexpr int max_span = 64;   // each column a link skips costs room and time: a larger span is this one

struct TidyLink {
    NodeId from, to;
    int weight = 1;   // how thick the board draws the link; the layout ignores it, but among dependencies
    int span = 1;     // the least number of columns from `from` to `to`, from 1 to max_span
    core::Size label{};   // what is written on it: two columns side by side leave it that room, up to max_label_room
};

// What tidy lays out: plain wiring, with no ports and no positions.
struct TidyInput {
    std::vector<NodeId> nodes;            // the drawing order of unwired nodes follows this
    std::vector<TidyLink> links;          // any direction; cycles and self-links are allowed
    std::map<NodeId, core::Size> sizes;   // a node left out of it is a point
    std::map<NodeId, int> pinned_column = {};  // column relative to the others: callers land to its left
    TidyDirection direction = TidyDirection::left_to_right;   // top_to_bottom: "columns" become rows, callers land above
    // Groups: each group is laid out alone as a block (its cards, and its child groups' blocks, as
    // sized nodes) and the blocks are laid out as cards. `parent_of` lists every group (parent 0:
    // top level); a card whose group is not in it is ungrouped, and a group with no cards takes no room.
    // simplify: no crossing minimisation across a block's edge, and a grouped card's pin only
    // counts inside its own block, not at its parent's level; cost O(G*(N+L)) layout and O(G*N)
    // paint per frame for G groups. Upgrade path: a compound-graph layout (e.g. Sugiyama over the
    // whole nesting), and bucketing cards by group once.
    std::map<NodeId, GroupId> group_of = {};
    std::map<GroupId, GroupId> parent_of = {};
    std::map<GroupId, TidyDirection> direction_of = {};   // a group left out runs as what holds it does
    // The links say what uses what (dependency_order.hpp): a circle is cut where the links weigh the least,
    // not where the search met it, and a link the others imply moves no card.
    bool dependencies = false;
};

// Where each node of `input` goes, as `tidy_layout(graph, ...)` below, except that self-links are
// ignored, a cycle is broken by reversing the back edges of a depth-first search started from
// `nodes` in order, a pinned node keeps its column, and the result's bounding box starts at (0, 0).
// top_to_bottom is the same layout of the transposed cards, transposed back.
std::map<NodeId, core::Point> tidy_layout(const TidyInput& input, TidySpacing spacing = {});

// Where each node of `graph` goes, as a layered drawing
// (https://en.wikipedia.org/wiki/Layered_graph_drawing): a node's column is its longest path from
// a source, the cards of a column are ordered to cross fewer wires, x starts a column after the
// widest card of the one before it, y puts each card of a column by the middle of those it is wired
// to (in order, row_gap apart at least), and the whole result is moved so its bounding box starts where the cards' did. A node with no wires goes to the first column,
// after the wired ones. `sizes`: each node's card size; a node left out of it is a point.
std::map<NodeId, core::Point> tidy_layout(const Graph& graph,
                                          const std::map<NodeId, core::Size>& sizes,
                                          TidySpacing spacing = {});

} // namespace prism::nodes
