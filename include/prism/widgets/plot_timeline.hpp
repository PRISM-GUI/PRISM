#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

// Tracks of intervals (threads, devices, tasks) as span lanes: nested intervals go one lane
// deeper, the tracks stack one above the other in the given order.
namespace prism::plot::timeline {

struct Interval {
    double start = 0.0;
    double end = 0.0;
    std::string label;
};

struct Track {
    std::string name;
    std::vector<Interval> intervals;
};

// Where a span came from: track index and the interval's index in that track's list.
struct Origin {
    std::size_t track = 0;
    std::size_t interval = 0;
    bool operator==(const Origin&) const = default;
};

struct TimelineData {
    SpanData spans;
    // One entry per lane: a track's name on its first lane, "" on its other lanes.
    std::vector<std::string> lane_labels;
    // Indexed by SpanHit::source_index (or SpanData::source_index(i)); bad intervals are absent.
    std::vector<Origin> origins;

    const Origin* origin(std::size_t source_index) const
    {
        return source_index < origins.size() ? &origins[source_index] : nullptr;
    }
};

// Bad intervals (non-finite time, end before start) are skipped. An empty track still gets a
// lane, so its name shows.
TimelineData build(std::span<const Track> tracks);

}   // namespace prism::plot::timeline
