#pragma once

// Where a diagram's links run, for node_board_paint.cpp: drawn, labelled and hit. Private to src/app.

#include <prism/core/types.hpp>
#include <prism/nodes/diagram.hpp>
#include <prism/nodes/wire_geometry.hpp>
#include <prism/ui/context.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace prism::app::node_board_detail {

inline constexpr float label_text_size = 11.f;
inline constexpr float label_pad_x = 6.f, label_pad_y = 2.f;
inline constexpr float label_gap = 4.f;   // between the pill and the wire

struct LinkRun {
    nodes::LinkId id;
    core::Point from, to;
    int weight;
    nodes::LinkOptions opt;
    nodes::WireAxis axis;
    std::size_t rank, siblings;   // among the links of the same pair, in link order
    std::vector<core::Point> path;   // round the cards between its ends
    std::optional<core::Point> label_at{};   // where its label goes, beside; else along the path
    bool label_before = false;       // on the left of label_at, or above it
    bool fanned = false;             // apart from its siblings by more than a label, half way
    core::Rect pill{};               // of its label
};

bool rects_overlap(const core::Rect& a, const core::Rect& b);
// Whether `path` goes under `r`. The box of each piece of the path stands for the piece: exact for a straight lane,
// near enough for the short pieces of a curve.
bool runs_under(const std::vector<core::Point>& path, const core::Rect& r);

// A diagram's runs as last worked out, and what of: routing hundreds of links takes longer than a frame has, and
// most publishes change none of it. A pan moves them all alike.
struct RouteMemo {
    std::uint64_t revision = 0;
    float scale = 0.f;
    const ui::TextMeasurer* measurer = nullptr;
    std::vector<nodes::LinkRecord> links{};
    std::map<nodes::NodeId, core::Rect> rects{};
    std::vector<LinkRun> made{};     // where the cards were then
    std::vector<LinkRun> shown{};    // where they are now
};

// How far all of `now` is from `then`, when it is all alike.
std::optional<core::Offset> moved_together(const std::map<nodes::NodeId, core::Rect>& then, const std::map<nodes::NodeId, core::Rect>& now);
std::vector<LinkRun> moved(std::vector<LinkRun> runs, core::Offset by);

core::Size label_size(const std::string& label, float scale, const ui::TextMeasurer* measurer);

// The runs of `links`, whose cards and group frames lie at `rects` and `frames`. Those of link() from a card to itself,
// and those of a card that is not there, have none.
std::vector<LinkRun> route_links(const std::vector<nodes::LinkRecord>& links, const std::map<nodes::NodeId, core::Rect>& rects,
                                 const std::map<nodes::GroupId, core::Rect>& frames, const nodes::Diagram& diagram, float scale,
                                 const ui::TextMeasurer* measurer);

} // namespace prism::app::node_board_detail
