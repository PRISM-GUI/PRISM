#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot.hpp>
#include <prism/widgets/plot_timeline.hpp>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace prism::plot;
using namespace prism::plot::timeline;

namespace {

std::vector<int> lanes_of(const TimelineData& d)
{
    std::vector<int> out;
    for (std::size_t i = 0; i < d.spans.size(); ++i) out.push_back(d.spans.span(i).lane);
    return out;
}

int lane_of(const TimelineData& d, const std::string& label)
{
    for (std::size_t i = 0; i < d.spans.size(); ++i)
        if (d.spans.span(i).label == label) return d.spans.span(i).lane;
    return -1;
}

TimelineData one(std::vector<Interval> ivs)
{
    const std::vector<Track> t{{"t", std::move(ivs)}};
    return build(t);
}

}   // namespace

TEST_CASE("nested intervals go one lane deeper") {
    auto d = one({{0, 10, "a"}, {1, 5, "b"}, {2, 3, "c"}});
    CHECK(lane_of(d, "a") == 0);
    CHECK(lane_of(d, "b") == 1);
    CHECK(lane_of(d, "c") == 2);
    CHECK(d.lane_labels.size() == 3);
}

TEST_CASE("siblings share a lane, touching ones too") {
    auto d = one({{0, 1, "a"}, {2, 3, "b"}, {3, 4, "c"}});
    CHECK(lanes_of(d) == std::vector<int>{0, 0, 0});
    CHECK(d.lane_labels.size() == 1);
}

TEST_CASE("partial overlap takes the next free lane") {
    auto d = one({{0, 5, "a"}, {3, 8, "b"}, {6, 9, "c"}});
    CHECK(lane_of(d, "a") == 0);
    CHECK(lane_of(d, "b") == 1);
    CHECK(lane_of(d, "c") == 0);
}

TEST_CASE("children of a later parent do not reuse a busy lane") {
    auto d = one({{0, 10, "p"}, {1, 9, "q"}, {2, 3, "r"}, {4, 5, "s"}});
    CHECK(lane_of(d, "q") == 1);
    CHECK(lane_of(d, "r") == 2);
    CHECK(lane_of(d, "s") == 2);
}

TEST_CASE("unsorted input gives the same lanes") {
    auto d = one({{2, 3, "c"}, {0, 10, "a"}, {1, 5, "b"}});
    CHECK(lane_of(d, "a") == 0);
    CHECK(lane_of(d, "b") == 1);
    CHECK(lane_of(d, "c") == 2);
}

TEST_CASE("identical intervals nest") {
    auto d = one({{0, 1, "a"}, {0, 1, "b"}});
    CHECK(lane_of(d, "a") == 0);
    CHECK(lane_of(d, "b") == 1);
}

TEST_CASE("an empty track still has a named lane") {
    const std::vector<Track> t{{"idle", {}}, {"busy", {{0, 1, "x"}}}};
    auto d = build(t);
    CHECK(d.lane_labels == std::vector<std::string>{"idle", "busy"});
    CHECK(lane_of(d, "x") == 1);
}

TEST_CASE("tracks stack in order, names on the first lane only") {
    const std::vector<Track> t{
        {"A", {{0, 10, "a0"}, {1, 2, "a1"}}},
        {"B", {{0, 1, "b0"}}},
    };
    auto d = build(t);
    CHECK(d.lane_labels == std::vector<std::string>{"A", "", "B"});
    CHECK(lane_of(d, "a0") == 0);
    CHECK(lane_of(d, "a1") == 1);
    CHECK(lane_of(d, "b0") == 2);
}

TEST_CASE("bad intervals are skipped and origins trace spans back") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<Track> t{
        {"A", {{5, 6, "late"}, {nan, 1, "nan"}, {3, 2, "rev"}, {0, 1, "early"}}},
        {"B", {{0, 1, "b"}}},
    };
    auto d = build(t);
    REQUIRE(d.spans.size() == 3);
    for (std::size_t i = 0; i < d.spans.size(); ++i) {
        const Origin& o = d.origin(d.spans.source_index(i));
        CHECK(t[o.track].intervals[o.interval].label == d.spans.span(i).label);
    }
    CHECK(d.origin(d.spans.source_index(0)) == Origin{0, 3});
}

TEST_CASE("add_timeline adds the spans and the lane labels") {
    PlotModel plot;
    const std::vector<Track> t{{"A", {{0, 1, "x"}}}, {"B", {{0, 1, "y"}}}};
    const auto slot = plot.add_timeline(build(t));
    CHECK(slot == 0);
    CHECK(plot.spans_count() == 1);
    CHECK(plot.lane_labels.get() == std::vector<std::string>{"A", "B"});
}
