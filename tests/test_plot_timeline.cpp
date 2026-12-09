#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot.hpp>
#include <prism/widgets/plot_timeline.hpp>
#include <algorithm>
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
        const Origin& o = *d.origin(d.spans.source_index(i));
        CHECK(t[o.track].intervals[o.interval].label == d.spans.span(i).label);
    }
    CHECK(*d.origin(d.spans.source_index(0)) == Origin{0, 3});
    CHECK(d.origin(d.spans.size() + 10) == nullptr);
}

TEST_CASE("add_timeline adds the spans and the lane labels") {
    PlotModel plot;
    const std::vector<Track> t{{"A", {{0, 1, "x"}}}, {"B", {{0, 1, "y"}}}};
    const auto slot = plot.add_timeline(build(t));
    CHECK(slot == 0);
    CHECK(plot.spans_count() == 1);
    CHECK(plot.lane_labels.get() == std::vector<std::string>{"A", "B"});
}

TEST_CASE("equal start: the longer interval is the outer one, whatever the input order") {
    auto d = one({{0, 5, "short"}, {0, 10, "long"}});
    CHECK(lane_of(d, "long") == 0);
    CHECK(lane_of(d, "short") == 1);
    d = one({{0, 10, "long"}, {0, 5, "short"}});
    CHECK(lane_of(d, "long") == 0);
    CHECK(lane_of(d, "short") == 1);
}

TEST_CASE("zero-length intervals are kept, infinite ones skipped") {
    const double inf = std::numeric_limits<double>::infinity();
    auto d = one({{1, 1, "point"}, {0, inf, "inf"}, {-inf, 0, "ninf"}});
    REQUIRE(d.spans.size() == 1);
    CHECK(d.spans.span(0).label == "point");
    CHECK(d.origins == std::vector<Origin>{{0, 0}});
}

TEST_CASE("an all-bad track keeps one named lane") {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<Track> t{{"bad", {{nan, 1, "n"}, {2, 1, "r"}}}, {"good", {{0, 1, "g"}}}};
    auto d = build(t);
    CHECK(d.lane_labels == std::vector<std::string>{"bad", "good"});
    CHECK(lane_of(d, "g") == 1);
    CHECK(d.origins == std::vector<Origin>{{1, 0}});
}

TEST_CASE("three tracks, the middle one with several lanes") {
    const std::vector<Track> t{
        {"A", {{0, 1, "a"}}},
        {"B", {{0, 10, "b0"}, {1, 9, "b1"}, {2, 3, "b2"}}},
        {"C", {{0, 1, "c"}}},
    };
    auto d = build(t);
    CHECK(d.lane_labels == std::vector<std::string>{"A", "B", "", "", "C"});
    CHECK(lane_of(d, "a") == 0);
    CHECK(lane_of(d, "b0") == 1);
    CHECK(lane_of(d, "b2") == 3);
    CHECK(lane_of(d, "c") == 4);
}

TEST_CASE("a child arriving while a partial-overlap sibling is open nests under its own parent") {
    auto d = one({{0, 10, "p"}, {5, 15, "q"}, {6, 8, "c"}});
    CHECK(lane_of(d, "p") == 0);
    CHECK(lane_of(d, "q") == 1);
    CHECK(lane_of(d, "c") == 2);
}

TEST_CASE("a child goes under the innermost container, not into a gap under an outer one") {
    auto d = one({{0, 10, "p"}, {1, 3, "q"}, {2, 12, "s"}, {4, 5, "c"}});
    CHECK(lane_of(d, "s") == 2);
    CHECK(lane_of(d, "c") == 3);
}

TEST_CASE("a sibling after nested intervals, unsorted input") {
    auto d = one({{11, 12, "z"}, {1, 2, "y"}, {0, 10, "x"}});
    CHECK(lane_of(d, "x") == 0);
    CHECK(lane_of(d, "y") == 1);
    CHECK(lane_of(d, "z") == 0);
}

namespace {

struct Rig {
    Theme theme = classic_dark_theme();
    WidgetNode node;
    Rect bounds{Point{X{0}, Y{0}}, Size{Width{400}, Height{300}}};
    Rig()
    {
        node.theme = &theme;
        node.canvas_bounds = bounds;
        node.visual_state.hovered = true;
    }
    template <typename P> void click_on(P& plot, const Span& s)
    {
        const Rect r = span_rect(plot.mapping(bounds), s);
        const Point p{r.origin.x + DX{r.extent.w.raw() / 2.f}, r.origin.y + DY{r.extent.h.raw() / 2.f}};
        plot.handle_canvas_input(MouseButton{p, buttons::left, true}, node, bounds);
        plot.handle_canvas_input(MouseButton{p, buttons::left, false}, node, bounds);
    }
};

const std::vector<Track>& reordering_tracks()
{
    static const std::vector<Track> t{{"T", {{11, 12, "z"}, {0, 10, "x"}, {1, 2, "y"}}}};
    return t;
}

}   // namespace

TEST_CASE("source_index maps the sorted spans back to their origins") {
    auto d = build(reordering_tracks());
    REQUIRE(d.spans.size() == 3);
    CHECK(d.spans.span(0).label == "x");
    CHECK(d.spans.span(1).label == "z");
    CHECK(d.spans.span(2).label == "y");
    for (std::size_t i = 0; i < 3; ++i) {
        const Origin& o = *d.origin(d.spans.source_index(i));
        CHECK(reordering_tracks()[0].intervals[o.interval].label == d.spans.span(i).label);
    }
}

TEST_CASE("a click on a timeline span gives its (track, interval) through the plot") {
    Rig rig;
    PlotModel plot;
    plot.add_timeline(build(reordering_tracks()));
    for (const char* label : {"x", "y", "z"}) {
        const auto& ivs = reordering_tracks()[0].intervals;
        const auto it = std::ranges::find(ivs, std::string(label), &Interval::label);
        const Span s{it->start, it->end, label == std::string("y") ? 1 : 0, label};
        rig.click_on(plot, s);
        REQUIRE(plot.selected.get().has_value());
        CHECK(plot.selected.get()->span.label == label);
        const auto origin = plot.timeline_origin(*plot.selected.get());
        REQUIRE(origin.has_value());
        CHECK(*origin == Origin{0, static_cast<std::size_t>(it - ivs.begin())});
    }
}

TEST_CASE("timeline_origin is empty for other slots and after removal") {
    PlotModel plot;
    plot.add_spans(std::vector<Span>{{0, 1, 0, "plain"}});
    const auto slot = plot.add_timeline(build(reordering_tracks()));
    CHECK_FALSE(plot.timeline_origin(SpanHit{0, 0, 0, {}, 1}).has_value());
    CHECK(plot.timeline_origin(SpanHit{0, 0, slot, {}, 1}).has_value());
    plot.remove_spans(0);
    CHECK(plot.timeline_origin(SpanHit{0, 0, 0, {}, 1}).has_value());
    CHECK_FALSE(plot.timeline_origin(SpanHit{0, 0, 1, {}, 1}).has_value());
}

TEST_CASE("a second add_timeline replaces lane_labels; each slot keeps its origins") {
    PlotModel plot;
    const std::vector<Track> a{{"A", {{0, 1, "a"}}}};
    const std::vector<Track> b{{"B", {{0, 1, "b"}, {5, 6, "c"}}}};
    plot.add_timeline(build(a));
    const auto second = plot.add_timeline(build(b));
    CHECK(plot.lane_labels.get() == std::vector<std::string>{"B"});
    CHECK(*plot.timeline_origin(SpanHit{0, 1, second, {}, 1}) == Origin{0, 1});
    CHECK(*plot.timeline_origin(SpanHit{0, 0, 0, {}, 1}) == Origin{0, 0});
}

TEST_CASE("100k intervals in one track build quickly") {
    std::vector<Interval> ivs;
    for (int i = 0; i < 100000; ++i) ivs.push_back({i * 1.0, i * 1.0 + 0.5, ""});
    const std::vector<Track> t{{"big", std::move(ivs)}};
    CHECK(build(t).spans.size() == 100000);
}
