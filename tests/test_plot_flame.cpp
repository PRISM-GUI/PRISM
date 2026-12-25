#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot.hpp>
#include <prism/widgets/plot_flame.hpp>
#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace prism;
using namespace prism::plot;
using namespace prism::plot::flame;

namespace {

using Frames = std::vector<std::string_view>;

void add(Stacks& s, Frames f, double w) { s.add(f, w); }

const Span& span_named(const FlameData& d, std::string_view name)
{
    for (std::size_t i = 0; i < d.spans.size(); ++i)
        if (d.spans.span(i).label == name) return d.spans.span(i);
    FAIL("no span named " << name);
    return d.spans.span(0);
}

const FrameStat& stat_named(const FlameData& d, std::string_view name)
{
    for (std::size_t i = 0; i < d.spans.size(); ++i)
        if (d.spans.span(i).label == name) return d.frames[d.spans.source_index(i)];
    FAIL("no frame named " << name);
    return d.frames[0];
}

std::vector<std::string> names_in_lane(const FlameData& d, int lane)
{
    std::vector<std::string> out;
    const auto r = d.spans.lane_range(lane);
    for (std::size_t i = r.first; i < r.last; ++i) out.push_back(d.spans.span(i).label);
    return out;
}

struct PlotRig {
    Theme theme = classic_dark_theme();
    WidgetNode node;
    Rect bounds{Point{X{0}, Y{0}}, Size{Width{400}, Height{300}}};
    PlotRig()
    {
        node.theme = &theme;
        node.canvas_bounds = bounds;
        node.visual_state.hovered = true;
    }
    template <typename P> void send(P& plot, InputEvent ev) { plot.handle_canvas_input(ev, node, bounds); }
    template <typename P> DrawList draw(P& plot)
    {
        DrawList dl;
        plot.canvas(dl, bounds, node);
        return dl;
    }
    template <typename P> void click(P& plot, Point p)
    {
        send(plot, MouseButton{p, buttons::left, true});
        send(plot, MouseButton{p, buttons::left, false});
    }
};

Point centre_of(const PlotMapping& map, const Span& s)
{
    const Rect r = span_rect(map, s);
    return Point{r.origin.x + DX{r.extent.w.raw() / 2.f}, r.origin.y + DY{r.extent.h.raw() / 2.f}};
}

bool has_text(const DrawList& dl, std::string_view text)
{
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
    return false;
}

Stacks sample()
{
    Stacks s;
    add(s, {"main", "work", "sort"}, 3);
    add(s, {"main", "work"}, 1);
    add(s, {"main", "io"}, 4);
    add(s, {"main"}, 2);
    return s;
}

}   // namespace

TEST_CASE("equal call paths merge, their weights add") {
    Stacks s;
    add(s, {"a", "b"}, 3);
    add(s, {"a", "b"}, 2);
    add(s, {"a", "c"}, 1);
    const auto d = layout(s);
    REQUIRE(d.spans.size() == 3);
    CHECK(span_named(d, "a").start == 0.0);
    CHECK(span_named(d, "a").end == 6.0);
    CHECK(span_named(d, "b").end - span_named(d, "b").start == 5.0);
    CHECK(span_named(d, "c").start == 5.0);
    CHECK(d.total == 6.0);
}

TEST_CASE("total is the frame and what it calls, self is the frame alone") {
    const auto d = layout(sample());
    CHECK(stat_named(d, "main").total == 10.0);
    CHECK(stat_named(d, "main").self == 2.0);
    CHECK(stat_named(d, "work").total == 4.0);
    CHECK(stat_named(d, "work").self == 1.0);
    CHECK(stat_named(d, "sort").total == 3.0);
    CHECK(stat_named(d, "sort").self == 3.0);
    CHECK(stat_named(d, "io").total == 4.0);
}

TEST_CASE("lane is the depth, siblings sit by name from the parent's left edge") {
    const auto d = layout(sample());
    CHECK(span_named(d, "main").lane == 0);
    CHECK(span_named(d, "work").lane == 1);
    CHECK(span_named(d, "sort").lane == 2);
    CHECK(names_in_lane(d, 1) == std::vector<std::string>{"io", "work"});
    CHECK(span_named(d, "io").start == 0.0);
    CHECK(span_named(d, "io").end == 4.0);
    CHECK(span_named(d, "work").start == 4.0);
    CHECK(span_named(d, "sort").start == 4.0);
}

TEST_CASE("insertion order does not change the layout") {
    Stacks a, b;
    add(a, {"x", "b"}, 1);
    add(a, {"x", "a"}, 2);
    add(b, {"x", "a"}, 2);
    add(b, {"x", "b"}, 1);
    const auto da = layout(a), db = layout(b);
    CHECK(names_in_lane(da, 1) == names_in_lane(db, 1));
    CHECK(span_named(da, "a").start == 0.0);
    CHECK(span_named(da, "b").start == 2.0);
}

TEST_CASE("add_flame_graph keeps the lane order the app chose") {
    PlotModel p;
    p.lane_order = LaneOrder::BottomUp;
    p.add_flame_graph(layout(sample()));
    CHECK(p.lane_order == LaneOrder::BottomUp);
}

TEST_CASE("empty stacks lay out as nothing") {
    const auto d = layout(Stacks{});
    CHECK(d.spans.size() == 0);
    CHECK(d.total == 0.0);
    PlotModel p;
    p.add_flame_graph(d);
    PlotRig rig;
    CHECK_NOTHROW(rig.draw(p));
}

TEST_CASE("add skips bad weights and empty frames") {
    Stacks s;
    const double nan_v = std::numeric_limits<double>::quiet_NaN();
    add(s, {"a"}, -1);
    add(s, {"a"}, 0);
    add(s, {"a"}, nan_v);
    add(s, {"a"}, std::numeric_limits<double>::infinity());
    add(s, {}, 5);
    add(s, {"", ""}, 5);
    CHECK(layout(s).spans.size() == 0);
    add(s, {"a", "", "b"}, 2);
    const auto d = layout(s);
    CHECK(d.spans.size() == 2);
    CHECK(span_named(d, "b").lane == 1);
}

TEST_CASE("parse_folded: the usual format") {
    const auto d = layout(parse_folded("main;work;sort 3\nmain;io 4\n"));
    CHECK(d.total == 7.0);
    CHECK(span_named(d, "sort").lane == 2);
}

TEST_CASE("parse_folded skips bad lines and keeps the rest") {
    const auto d = layout(parse_folded("\n"
                                       "a;b 1\r\n"
                                       "\r\n"
                                       "no weight\n"
                                       "just_frames\n"
                                       "a;c notanumber\n"
                                       "a;c 3x\n"
                                       "a;neg -2\n"
                                       "a;zero 0\n"
                                       "   \n"
                                       "a;b 2   \n"
                                       "a;;d 4\n"
                                       "42\n"
                                       "a;e 1e1"));
    CHECK(d.total == 17.0);
    CHECK(stat_named(d, "b").total == 3.0);
    CHECK(stat_named(d, "d").total == 4.0);
    CHECK(stat_named(d, "e").total == 10.0);
    CHECK(d.spans.size() == 4);
}

TEST_CASE("parse_folded: frame names may hold spaces; weights may be fractional") {
    const auto d = layout(parse_folded("std::vector<int> push;grow 2.5"));
    CHECK(stat_named(d, "grow").total == 2.5);
    CHECK(span_named(d, "std::vector<int> push").lane == 0);
}

TEST_CASE("parse_folded: empty text and a very deep stack do not blow up") {
    CHECK(layout(parse_folded("")).spans.size() == 0);
    std::string deep;
    for (int i = 0; i < 100000; ++i) deep += "f" + std::to_string(i) + ";";
    deep += "leaf 1\n";
    const auto d = layout(parse_folded(deep));
    CHECK(d.spans.size() == 100001);
    CHECK(d.total == 1.0);
}

TEST_CASE("from_timeline: nested spans become call paths, self weights add up to the durations") {
    const std::vector<timeline::Track> tracks{
        {"thread 1", {{0, 10, "main"}, {1, 4, "parse"}, {5, 9, "render"}, {6, 7, "lex"}}}};
    const auto d = layout(from_timeline(timeline::build(tracks)));
    CHECK(d.total == 10.0);
    CHECK(stat_named(d, "thread 1").total == 10.0);
    CHECK(stat_named(d, "thread 1").self == 0.0);
    CHECK(stat_named(d, "main").total == 10.0);
    CHECK(stat_named(d, "main").self == 10.0 - 3.0 - 4.0);
    CHECK(stat_named(d, "parse").total == 3.0);
    CHECK(stat_named(d, "render").self == 3.0);
    CHECK(stat_named(d, "lex").total == 1.0);
    CHECK(span_named(d, "lex").lane == 3);
}

TEST_CASE("from_timeline: tracks side by side, the same names in one track merge") {
    const std::vector<timeline::Track> tracks{{"a", {{0, 2, "f"}, {3, 4, "f"}}}, {"b", {{0, 5, "g"}}}};
    const auto d = layout(from_timeline(timeline::build(tracks)));
    CHECK(d.total == 8.0);
    CHECK(stat_named(d, "a").total == 3.0);
    CHECK(stat_named(d, "f").total == 3.0);
    CHECK(stat_named(d, "b").total == 5.0);
}

TEST_CASE("from_timeline: an unnamed track stays apart from the track above it") {
    const std::vector<timeline::Track> tracks{{"a", {{0, 2, "f"}}}, {"", {{0, 3, "g"}}}};
    const auto d = layout(from_timeline(timeline::build(tracks)));
    CHECK(stat_named(d, "a").total == 2.0);
    CHECK(span_named(d, "g").lane == 0);
    CHECK(d.total == 5.0);
}

TEST_CASE("from_timeline: a span pushed past a partial overlap still finds its real parent") {
    const std::vector<timeline::Track> tracks{{"t", {{0, 10, "x"}, {0, 3, "y"}, {2, 6, "z"}}}};
    const auto d = layout(from_timeline(timeline::build(tracks)));
    CHECK(span_named(d, "z").lane == 2);   // t, x, z
    CHECK(d.total == 10.0);
    CHECK(stat_named(d, "x").total == 10.0);
    CHECK(stat_named(d, "x").self == doctest::Approx(3.0));
}

TEST_CASE("from_timeline: an unnamed track keeps its spans as roots") {
    const std::vector<timeline::Track> tracks{{"", {{0, 4, "f"}, {1, 2, "g"}}}};
    const auto d = layout(from_timeline(timeline::build(tracks)));
    CHECK(span_named(d, "f").lane == 0);
    CHECK(span_named(d, "g").lane == 1);
}

TEST_CASE("from_timeline: an empty timeline is an empty flame graph") {
    CHECK(layout(from_timeline(timeline::build({}))).spans.size() == 0);
}

TEST_CASE("hover reads name, total, percent of all, self; in weight units") {
    PlotRig rig;
    PlotModel plot;
    const auto data = layout(sample());
    plot.add_flame_graph(data);
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{centre_of(map, span_named(data, "work"))});
    CHECK(has_text(rig.draw(plot), "work — 4 (40.0%), self 1"));
    rig.send(plot, MouseMove{centre_of(map, span_named(data, "main"))});
    CHECK(has_text(rig.draw(plot), "main — 10 (100.0%), self 2"));
}

TEST_CASE("hover finds the right frame's numbers although spans are sorted by lane") {
    PlotRig rig;
    PlotModel plot;
    Stacks s;
    add(s, {"a", "b", "deep"}, 1);
    add(s, {"a", "c"}, 5);
    const auto data = layout(s);
    plot.add_flame_graph(data);
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{centre_of(map, span_named(data, "c"))});
    CHECK(has_text(rig.draw(plot), "c — 5 (83.3%), self 5"));
    rig.send(plot, MouseMove{centre_of(map, span_named(data, "deep"))});
    CHECK(has_text(rig.draw(plot), "deep — 1 (16.7%), self 1"));
}

TEST_CASE("the app's weight format shows in the tooltip") {
    PlotRig rig;
    PlotModel plot;
    const auto data = layout(sample());
    plot.add_flame_graph(data, SpanStyle{.duration_format = [](double w) { return std::to_string(int(w)) + " samples"; }});
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{centre_of(map, span_named(data, "io"))});
    CHECK(has_text(rig.draw(plot), "io — 4 samples (40.0%), self 4 samples"));
}

TEST_CASE("a click on a frame zooms x to it; the plot's reset key brings it back") {
    PlotRig rig;
    PlotModel plot;
    const auto data = layout(sample());
    plot.add_flame_graph(data);
    rig.click(plot, centre_of(plot.mapping(rig.bounds), span_named(data, "work")));
    CHECK(plot.x_range.get() == AxisRange{4.0, 8.0, false});
    CHECK(plot.view.get() == ViewTransform{});
    CHECK(plot.selected.get().has_value());
    const auto zoomed = plot.mapping(rig.bounds);
    CHECK(zoomed.x_range.min == doctest::Approx(4.0));
    CHECK(zoomed.x_range.max == doctest::Approx(8.0));
    rig.send(plot, KeyPress{keys::m, 0});
    CHECK(plot.x_range.get().auto_fit);
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(10.0));
}

TEST_CASE("a right click resets a zoom to a frame") {
    PlotRig rig;
    PlotModel plot;
    const auto data = layout(sample());
    plot.add_flame_graph(data);
    rig.click(plot, centre_of(plot.mapping(rig.bounds), span_named(data, "work")));
    REQUIRE(!plot.x_range.get().auto_fit);
    rig.send(plot, MouseButton{plot.mapping(rig.bounds).plot_area.center(), buttons::right, true});
    CHECK(plot.x_range.get().auto_fit);
}

TEST_CASE("click to zoom works on a group's panel, the group's reset undoes it, the app's hook still runs") {
    PlotRig rig;
    PlotGroup group;
    auto& panel = group.add_plot("flame");
    const auto data = layout(sample());
    panel.add_flame_graph(data);
    std::string clicked;
    panel.on_span_click = [&](const SpanHit& h) { clicked = h.span.label; };
    rig.send(panel, MouseScroll{panel.mapping(rig.bounds).plot_area.center(), DX{0}, DY{2}});
    rig.click(panel, centre_of(panel.mapping(rig.bounds), span_named(data, "io")));
    CHECK(group.x_range.get() == AxisRange{0.0, 4.0, false});
    CHECK(group.x_view.get() == ViewTransform{});
    CHECK(clicked == "io");
    rig.send(panel, KeyPress{keys::m, 0});
    CHECK(group.x_range.get().auto_fit);
}

TEST_CASE("removing the flame graph ends click to zoom: later spans do not zoom") {
    PlotRig rig;
    PlotModel plot;
    plot.add_flame_graph(layout(sample()));
    plot.clear_spans();
    plot.add_spans(std::vector<Span>{{0, 10, 0, "a"}, {2, 3, 1, "b"}});
    rig.click(plot, centre_of(plot.mapping(rig.bounds), Span{2, 3, 1, "b"}));
    CHECK(plot.x_range.get().auto_fit);
}

TEST_CASE("a flame graph beside a timeline: only the flame's slot zooms") {
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(std::vector<Span>{{0, 10, 5, "a"}});
    const auto data = layout(sample());
    plot.add_flame_graph(data);
    rig.click(plot, centre_of(plot.mapping(rig.bounds), Span{0, 10, 5, "a"}));
    CHECK(plot.x_range.get().auto_fit);
}

TEST_CASE("a plain span plot does not zoom on click") {
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(std::vector<Span>{{0, 10, 0, "a"}, {2, 3, 1, "b"}});
    const auto before = plot.x_range.get();
    rig.click(plot, centre_of(plot.mapping(rig.bounds), Span{2, 3, 1, "b"}));
    CHECK(plot.x_range.get() == before);
}

TEST_CASE("a click on a merged block zooms to the block's extent and selects that extent") {
    PlotRig rig;
    PlotModel plot;
    Stacks s;
    add(s, {"root", "big"}, 10000.0);
    for (int i = 0; i < 40; ++i) add(s, {"root", "tiny" + std::to_string(i)}, 1.0);
    plot.add_flame_graph(layout(s));
    const auto map = plot.mapping(rig.bounds);
    const double at = 10020.5;
    rig.click(plot, map.to_pixel(at, lane_space(1.5, map.lane_order)));
    REQUIRE(plot.selected.get().has_value());
    CHECK(plot.selected.get()->merged == 40);
    const AxisRange zoomed = plot.x_range.get();
    CHECK(zoomed.max - zoomed.min == doctest::Approx(40.0).epsilon(0.1));
    CHECK(zoomed.min <= at);
    CHECK(zoomed.max >= at);
    CHECK(plot.selected.get()->span.start == doctest::Approx(zoomed.min));
    CHECK(plot.selected.get()->span.end == doctest::Approx(zoomed.max));
}

TEST_CASE("a click on a single frame wider than half the view zooms to that frame") {
    PlotRig rig;
    PlotModel plot;
    Stacks s;
    add(s, {"root", "big"}, 10.0);
    add(s, {"root", "small"}, 2.0);
    plot.add_flame_graph(layout(s));
    const auto map = plot.mapping(rig.bounds);
    rig.click(plot, map.to_pixel(5.0, lane_space(1.5, map.lane_order)));
    REQUIRE(plot.selected.get().has_value());
    REQUIRE(plot.selected.get()->merged == 1);
    const AxisRange zoomed = plot.x_range.get();
    CHECK(zoomed.min == doctest::Approx(plot.selected.get()->span.start));
    CHECK(zoomed.max == doctest::Approx(plot.selected.get()->span.end));
    CHECK(zoomed.max - zoomed.min == doctest::Approx(10.0));
}

TEST_CASE("a click on a merged block that fills the view zooms in around the click") {
    PlotRig rig;
    PlotModel plot;
    Stacks s;
    for (int i = 0; i < 2000; ++i) add(s, {"root", "f" + std::to_string(i)}, 1.0);
    plot.add_flame_graph(layout(s));
    const auto map = plot.mapping(rig.bounds);
    const double at = 1000.5;
    rig.click(plot, map.to_pixel(at, lane_space(1.5, map.lane_order)));
    REQUIRE(plot.selected.get().has_value());
    CHECK(plot.selected.get()->merged > 1);
    const AxisRange zoomed = plot.x_range.get();
    CHECK(zoomed.max - zoomed.min < 0.5 * (map.x_range.max - map.x_range.min));
    CHECK(zoomed.min <= at);
    CHECK(zoomed.max >= at);
}

TEST_CASE("a frame lookup with a bad index is empty") {
    const auto data = layout(sample());
    CHECK(data.frame(data.frames.size()) == nullptr);
    CHECK(data.frame(0) != nullptr);
}

TEST_CASE("a click on a zero-width frame keeps the view") {
    PlotRig rig;
    PlotModel plot;
    FlameData data;
    data.spans = SpanData{std::vector<Span>{{5.0, 5.0, 0, "instant"}}};
    data.frames = {FrameStat{1.0, 1.0}};
    data.total = 1.0;
    plot.add_flame_graph(data);
    const auto map = plot.mapping(rig.bounds);
    rig.click(plot, map.to_pixel(5.0, lane_space(0.5, map.lane_order)));
    REQUIRE(plot.selected.get().has_value());
    CHECK(plot.x_range.get().auto_fit);
}

TEST_CASE("path_to: the names from the root to a frame, none for an index past the last")
{
    const FlameData data = layout(parse_folded("main;load;read 4\nmain;solve 6\nidle 1\n"));
    std::set<std::vector<std::string>> paths;
    for (std::size_t i = 0; i < data.frames.size(); ++i) paths.insert(path_to(data.frames, i));
    CHECK(paths == std::set<std::vector<std::string>>{
                       {"main"}, {"main", "load"}, {"main", "load", "read"}, {"main", "solve"}, {"idle"}});
    CHECK(path_to(data.frames, data.frames.size()).empty());
}
