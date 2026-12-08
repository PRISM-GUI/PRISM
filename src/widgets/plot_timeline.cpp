#include <prism/widgets/plot_timeline.hpp>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace prism::plot::timeline {
namespace {

bool usable(const Interval& iv)
{
    return std::isfinite(iv.start) && std::isfinite(iv.end) && iv.start <= iv.end;
}

std::vector<std::size_t> usable_by_start(const Track& track)
{
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < track.intervals.size(); ++i)
        if (usable(track.intervals[i])) order.push_back(i);
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
        const Interval& x = track.intervals[a];
        const Interval& y = track.intervals[b];
        return x.start != y.start ? x.start < y.start : x.end > y.end;
    });
    return order;
}

struct Open {
    double end;
    int lane;
};

// Greedy by start, longest first: the lane is the first free one below the innermost interval
// that contains it. A partial overlap is not containment, so it takes the next free lane.
// simplify: per interval, the open list and the lane scan are linear: O(n x open lanes) per
// track, O(n^2) for a staircase of overlaps or a very deep nest. Upgrade: an interval tree. Lanes
// past max_lane (plot_spans.hpp) are dropped by SpanData, as for any span.
std::vector<int> assign_lanes(const Track& track, std::span<const std::size_t> order, int& lane_count)
{
    std::vector<int> lanes(order.size());
    std::vector<double> lane_end;
    std::vector<Open> open;
    for (std::size_t k = 0; k < order.size(); ++k) {
        const Interval& iv = track.intervals[order[k]];
        std::erase_if(open, [&](const Open& o) { return o.end <= iv.start; });
        const auto parent = std::ranges::find_if(open.rbegin(), open.rend(),
                                                 [&](const Open& o) { return o.end >= iv.end; });
        int lane = parent == open.rend() ? 0 : parent->lane + 1;
        while (lane < static_cast<int>(lane_end.size()) && lane_end[lane] > iv.start) ++lane;
        if (lane == static_cast<int>(lane_end.size())) lane_end.push_back(iv.end);
        lane_end[lane] = iv.end;
        open.push_back({iv.end, lane});
        lanes[k] = lane;
    }
    lane_count = static_cast<int>(lane_end.size());
    return lanes;
}

}   // namespace

TimelineData build(std::span<const Track> tracks)
{
    std::vector<Span> spans;
    TimelineData out;
    int base = 0;
    for (std::size_t t = 0; t < tracks.size(); ++t) {
        const auto order = usable_by_start(tracks[t]);
        int count = 0;
        const auto lanes = assign_lanes(tracks[t], order, count);
        count = std::max(count, 1);
        for (std::size_t k = 0; k < order.size(); ++k) {
            const Interval& iv = tracks[t].intervals[order[k]];
            spans.push_back(Span{iv.start, iv.end, base + lanes[k], iv.label});
            out.origins.push_back({t, order[k]});
        }
        out.lane_labels.push_back(tracks[t].name);
        out.lane_labels.resize(out.lane_labels.size() + count - 1);
        base += count;
    }
    out.spans = SpanData{std::move(spans)};
    return out;
}

}   // namespace prism::plot::timeline
