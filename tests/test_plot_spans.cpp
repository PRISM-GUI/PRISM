#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot_spans.hpp>
#include <prism/widgets/plot.hpp>
#include <prism/widgets/plot_flame.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <any>
#include <memory>
#include <prism/core/utf8.hpp>
#include <algorithm>
#include <climits>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::plot;

namespace {

constexpr double nan_v = std::numeric_limits<double>::quiet_NaN();
constexpr double inf_v = std::numeric_limits<double>::infinity();

// A plot area 1000 px wide and 100 px high at the origin, showing x in [0, 1000] and y in
// [0, lanes]: one data unit of x is one pixel.
PlotMapping mapping(double x0 = 0.0, double x1 = 1000.0, double y0 = 0.0, double y1 = 2.0)
{
    return PlotMapping{AxisRange{x0, x1, false}, AxisRange{y0, y1, false},
                       Rect{Point{X{0.f}, Y{0.f}}, Size{Width{1000.f}, Height{100.f}}}};
}

struct CustomSource {
    std::vector<double> starts;
    size_t size() const { return starts.size(); }
    Span span(size_t i) const { return Span{starts[i], starts[i] + 1.0, 0, "c"}; }
};

std::vector<const FilledRect*> rects_of(const DrawList& dl)
{
    std::vector<const FilledRect*> out;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<FilledRect>(&c)) out.push_back(r);
    return out;
}

std::vector<const TextCmd*> texts_of(const DrawList& dl)
{
    std::vector<const TextCmd*> out;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<TextCmd>(&c)) out.push_back(t);
    return out;
}

// Both return pointers into the list: a temporary list would die before the caller reads them.
std::vector<const FilledRect*> rects_of(DrawList&&) = delete;
std::vector<const TextCmd*> texts_of(DrawList&&) = delete;

bool valid_utf8(std::string_view s) { return core::utf8::sanitize(s) == s; }

} // namespace

TEST_CASE("SpanSource: SpanData and a custom source qualify, XYData does not")
{
    static_assert(SpanSource<SpanData>);
    static_assert(SpanSource<CustomSource>);
    static_assert(!SpanSource<std::vector<Span>>);
}

TEST_CASE("SpanData: empty")
{
    SpanData d;
    CHECK(d.size() == 0);
    CHECK(d.lane_count() == 0);
    CHECK(d.lane_range(0).empty());
    CHECK(visible_spans(d, 0, 0.0, 10.0).empty());
    CHECK_FALSE(hit_span(d, 1.0, 0.5, 0.0).has_value());
}

TEST_CASE("SpanData: sorted by lane then start, bad spans dropped, zero-length kept")
{
    SpanData d{std::vector<Span>{
        {5.0, 6.0, 1, "b"},
        {nan_v, 2.0, 0, "nan start"},
        {1.0, nan_v, 0, "nan end"},
        {-inf_v, 2.0, 0, "inf start"},
        {1.0, inf_v, 0, "inf end"},
        {4.0, 3.0, 0, "reversed"},
        {1.0, 2.0, -1, "negative lane"},
        {3.0, 4.0, 0, "a2"},
        {1.0, 2.0, 0, "a1"},
        {7.0, 7.0, 1, "zero"},
        {-5.0, -2.0, 1, "negative times are fine"},
    }};
    REQUIRE(d.size() == 5);
    CHECK(d.span(0).label == "a1");
    CHECK(d.span(1).label == "a2");
    CHECK(d.span(2).label == "negative times are fine");
    CHECK(d.span(3).label == "b");
    CHECK(d.span(4).label == "zero");
    CHECK(d.lane_count() == 2);
    CHECK(d.lane_range(0).first == 0);
    CHECK(d.lane_range(0).last == 2);
    CHECK(d.lane_range(1).first == 2);
    CHECK(d.lane_range(1).last == 5);
    CHECK(d.lane_range(2).empty());
    CHECK(d.lane_range(-3).empty());
}

TEST_CASE("SpanData: from a custom source")
{
    SpanData d{CustomSource{{3.0, 1.0, 2.0}}};
    REQUIRE(d.size() == 3);
    CHECK(d.span(0).start == 1.0);
    CHECK(d.span(2).start == 3.0);
}

TEST_CASE("visible_spans: a long span that starts before the view and ends inside it is found")
{
    SpanData d{std::vector<Span>{
        {0.0, 50.0, 0, "long"},
        {10.0, 12.0, 0, "short, hidden left"},
        {60.0, 70.0, 0, "in view"},
        {200.0, 210.0, 0, "after"},
        {0.0, 1.0, 1, "other lane"},
    }};
    auto r = visible_spans(d, 0, 40.0, 100.0);
    REQUIRE_FALSE(r.empty());
    CHECK(d.span(r.first).label == "long");
    CHECK(d.span(r.last - 1).label == "in view");
    CHECK(r.last == 3);
}

TEST_CASE("visible_spans: non-overlapping lane gives the exact range")
{
    std::vector<Span> v;
    for (int i = 0; i < 100; ++i) v.push_back(Span{double(i), double(i) + 0.5, 0, ""});
    SpanData d{std::move(v)};
    auto r = visible_spans(d, 0, 10.2, 20.2);
    CHECK(r.first == 10);
    CHECK(r.last == 21);
    CHECK(visible_spans(d, 0, 500.0, 600.0).empty());
    CHECK(visible_spans(d, 0, -10.0, -1.0).empty());
    CHECK(visible_spans(d, 3, 0.0, 100.0).empty());
}

TEST_CASE("merge_lane: wide spans are their own blocks; adjacent sub-pixel spans merge")
{
    std::vector<Span> v{{10.0, 20.0, 0, "wide"}, {30.0, 40.0, 0, "wide2"}};
    for (int i = 0; i < 1000; ++i) v.push_back(Span{100.0 + i * 0.001, 100.0 + i * 0.001 + 0.0005, 0, ""});
    SpanData d{std::move(v)};
    const SpanXScale xs{mapping()};
    std::vector<SpanBlock> out;
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), xs, out);
    REQUIRE(out.size() == 3);
    CHECK(out[0].count == 1);
    CHECK(out[0].left.raw() == doctest::Approx(10.0));
    CHECK(out[0].right.raw() == doctest::Approx(20.0));
    CHECK(out[1].count == 1);
    CHECK(out[2].count == 1000);
    CHECK((out[2].right - out[2].left).raw() >= 1.f);
}

TEST_CASE("merge_lane: sub-pixel spans far apart stay separate; zero-length spans get 1 px")
{
    SpanData d{std::vector<Span>{{100.0, 100.0, 0, "zero"}, {500.0, 500.2, 0, "tiny"}}};
    std::vector<SpanBlock> out;
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), SpanXScale{mapping()}, out);
    REQUIRE(out.size() == 2);
    CHECK((out[0].right - out[0].left).raw() == doctest::Approx(1.0));
    CHECK((out[1].right - out[1].left).raw() == doctest::Approx(1.0));
}

TEST_CASE("merge_lane: the output buffer is reused, not reallocated")
{
    std::vector<Span> v;
    for (int i = 0; i < 100; ++i) v.push_back(Span{i * 10.0, i * 10.0 + 5.0, 0, ""});
    SpanData d{std::move(v)};
    const SpanXScale xs{mapping()};
    std::vector<SpanBlock> out;
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), xs, out);
    const auto* buffer = out.data();
    out.clear();
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), xs, out);
    CHECK(out.size() == 100);
    CHECK(out.data() == buffer);
}

TEST_CASE("merge_lane: a span 1e6 px wide is clamped to the plot, no float overflow")
{
    SpanData d{std::vector<Span>{{-1e300, 1e300, 0, "huge"}}};
    std::vector<SpanBlock> out;
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), SpanXScale{mapping()}, out);
    REQUIRE(out.size() == 1);
    CHECK(std::isfinite(out[0].left.raw()));
    CHECK(std::isfinite(out[0].right.raw()));
    CHECK(out[0].left.raw() >= -1.f);
    CHECK(out[0].right.raw() <= 1001.f);
}

TEST_CASE("merge_lane: 1M spans in one pixel become one block in a few steps")
{
    std::vector<Span> v;
    v.reserve(1'000'000);
    for (int i = 0; i < 1'000'000; ++i) v.push_back(Span{500.0 + i * 1e-7, 500.0 + i * 1e-7 + 5e-8, 0, {}});
    SpanData d{std::move(v)};
    std::vector<SpanBlock> out;
    const std::size_t steps = merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), SpanXScale{mapping()}, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].count == 1'000'000);
    CHECK(steps <= 2);   // the dense-run skip absorbs the run in one binary search
}

TEST_CASE("merge_lane: dense spans crossing pixel boundaries still merge in a few steps")
{
    std::vector<Span> v;
    for (int i = 0; i < 100'000; ++i) v.push_back(Span{i * 0.01, i * 0.01 + 0.006, 0, {}});
    SpanData d{std::move(v)};
    std::vector<SpanBlock> out;
    const std::size_t steps = merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), SpanXScale{mapping()}, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].count == 100'000);
    CHECK(steps <= 8);
}

TEST_CASE("merge_lane: overlapping spans in one lane")
{
    std::vector<Span> v{{0.0, 1000.0, 0, "long"}, {600.0, 700.0, 0, "wide inside"}};
    for (int i = 0; i < 100; ++i) v.push_back(Span{500.0 + i * 0.001, 500.0 + i * 0.001 + 0.0005, 0, ""});
    SpanData d{std::move(v)};
    std::vector<SpanBlock> out;
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), SpanXScale{mapping()}, out);
    REQUIRE(out.size() == 3);
    CHECK(d.span(out[0].first).label == "long");
    CHECK(out[0].count == 1);
    CHECK(out[1].count == 100);
    CHECK(out[1].left.raw() == doctest::Approx(500.0));
    CHECK(d.span(out[2].first).label == "wide inside");
    CHECK(out[2].count == 1);

    out.clear();
    merge_lane(d, visible_spans(d, 0, 800.0, 900.0), SpanXScale{mapping(800.0, 900.0)}, out);
    REQUIRE(out.size() == 1);   // the hidden short spans and the wide one end before the view
    CHECK(d.span(out[0].first).label == "long");
}

TEST_CASE("fit_label: whole, ellipsized, too narrow, empty")
{
    // Without a measurer a code point is 0.6 * size wide: 6 px at size 10.
    CHECK(fit_label(nullptr, "abc", Width{100.f}, 10.f) == "abc");
    CHECK(fit_label(nullptr, "abcdefgh", Width{30.f}, 10.f) == "abcd…");
    CHECK(fit_label(nullptr, "abcdefgh", Width{18.f}, 10.f) == "ab…");
    CHECK(fit_label(nullptr, "abcdefgh", Width{17.f}, 10.f).empty());
    CHECK(fit_label(nullptr, "a", Width{6.f}, 10.f) == "a");
    CHECK(fit_label(nullptr, "", Width{100.f}, 10.f).empty());
    CHECK(fit_label(nullptr, "abc", Width{-5.f}, 10.f).empty());
}

TEST_CASE("fit_label: non-ASCII is cut on a code-point boundary")
{
    const std::string label = "été→日本語テキスト";
    for (float w = 0.f; w < 120.f; w += 1.f) {
        const auto fitted = fit_label(nullptr, label, Width{w}, 10.f);
        CHECK(valid_utf8(fitted));
        CHECK(text_width(nullptr, fitted, 10.f) <= w);
    }
    CHECK(fit_label(nullptr, label, Width{30.f}, 10.f) == "été→…");
}

TEST_CASE("fit_label: a very long label is cut fast")
{
    const std::string label(1'000'000, 'x');
    const auto fitted = fit_label(nullptr, label, Width{60.f}, 10.f);
    CHECK(fitted == "xxxxxxxxx…");
}

TEST_CASE("span colors: stable per label, text readable on them")
{
    const Theme dark{};
    CHECK(span_color(dark, label_hash("parse")) == span_color(dark, label_hash("parse")));
    CHECK(label_hash("parse") == label_hash(std::string("parse")));
    int distinct = 0;
    const Color first = span_color(dark, label_hash("a"));
    for (auto name : {"b", "c", "d", "e", "f", "g"})
        if (span_color(dark, label_hash(name)) != first) ++distinct;
    CHECK(distinct >= 3);
    for (auto name : {"a", "b", "main", "lex", "", "日本"}) {
        const Color bg = span_color(dark, label_hash(name));
        const Color fg = text_color_on(bg);
        const auto luma = [](Color c) { return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b; };
        CHECK(std::abs(luma(fg) - luma(bg)) > 90.0);
    }
}

TEST_CASE("hit_span: lane from y, then the span containing x")
{
    SpanData d{std::vector<Span>{
        {0.0, 100.0, 0, "outer"},
        {10.0, 20.0, 0, "inner, starts later"},
        {50.0, 60.0, 1, "lane 1"},
        {70.0, 70.0, 1, "zero"},
    }};
    auto h = hit_span(d, 15.0, 0.5, 0.0);
    REQUIRE(h.has_value());
    CHECK(h->span.label == "inner, starts later");
    CHECK(hit_span(d, 30.0, 0.2, 0.0)->span.label == "outer");
    CHECK(hit_span(d, 55.0, 1.9, 0.0)->span.label == "lane 1");
    CHECK_FALSE(hit_span(d, 65.0, 1.5, 0.0).has_value());
    CHECK_FALSE(hit_span(d, 55.0, 2.5, 0.0).has_value());
    CHECK_FALSE(hit_span(d, 55.0, -0.5, 0.0).has_value());
    CHECK_FALSE(hit_span(d, 55.0, 1e300, 0.0).has_value());
    CHECK_FALSE(hit_span(d, nan_v, 0.5, 0.0).has_value());
    CHECK_FALSE(hit_span(d, 5.0, nan_v, 0.0).has_value());
    CHECK(hit_span(d, 70.4, 1.5, 0.5)->span.label == "zero");
    CHECK(h->index == 1);
}

TEST_CASE("si_duration: SI prefixes, unit chosen after rounding")
{
    CHECK(si_duration(0.0) == "0 s");
    CHECK(si_duration(1.5) == "1.5 s");
    CHECK(si_duration(0.004) == "4 ms");
    CHECK(si_duration(2.5e-6) == "2.5 µs");
    CHECK(si_duration(12e-9) == "12 ns");
    CHECK(si_duration(120.0) == "120 s");
    CHECK(si_duration(0.9999996) == "1 s");
    CHECK(si_duration(0.9994) == "999 ms");
    CHECK(si_duration(0.0009999996) == "1 ms");
    CHECK(si_duration(9.999996e-7) == "1 µs");
    CHECK(si_duration(999.96e-9) == "1 µs");
    CHECK(si_duration(999.6) == "1000 s");
    CHECK(si_duration(12345.0) == "12345 s");
    CHECK(si_duration(1e300) == "1e+300 s");
    CHECK(si_duration(-0.004) == "-4 ms");
}

TEST_CASE("a span has its own colour, or the one its label gives")
{
    const Color own = Color::rgba(1, 2, 3);
    const SpanData data{std::vector{Span{0.0, 1.0, 0, "a", "", own}, Span{1.0, 2.0, 0, "a"}}};
    CHECK(span_color(Theme{}, data, 0) == own);
    CHECK(span_color(Theme{}, data, 1) == span_color(Theme{}, label_hash("a")));
}

TEST_CASE("GraphKind over spans: fit, describe")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{2.0, 6.0, 0, "a"}, {1.0, 3.0, 2, "b"}}}, {}}};
    const auto fit = kind.fit();
    REQUIRE(fit.has_value());
    CHECK(fit->x.min == 1.0);
    CHECK(fit->x.max == 6.0);
    CHECK(fit->y.min == 0.0);
    CHECK(fit->y.max == 3.0);
    CHECK(kind.describe(SpanHit{.span = Span{0.0, 0.004, 0, "parse"}}) == "parse — 4 ms");
    CHECK(kind.describe(SpanHit{.span = Span{0.0, 0.004, 0, ""}}) == "4 ms");
    CHECK(kind.describe(SpanHit{.span = Span{0.0, 0.004, 0, "parse", "a tile"}}) == "a tile");

    GraphKind empty{SpanKind{}};
    CHECK_FALSE(empty.fit().has_value());
}

TEST_CASE("GraphKind over spans: hit through a mapping")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{100.0, 200.0, 0, "a"}, {300.0, 300.0, 1, "zero"}}}, {}}};
    const auto map = mapping();
    // Lane 0 is the bottom half of the 100 px plot.
    auto h = kind.hit(map, Point{X{150.f}, Y{75.f}});
    REQUIRE(h.has_value());
    CHECK(std::get<SpanHit>(*h).span.label == "a");
    CHECK(std::get<SpanHit>(*kind.hit(map, Point{X{300.5f}, Y{25.f}})).span.label == "zero");
    CHECK_FALSE(kind.hit(map, Point{X{150.f}, Y{25.f}}).has_value());
}

TEST_CASE("GraphKind over spans: draw visits visible spans, labels inside, bad spans skipped")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{
        {100.0, 400.0, 0, "visible"},
        {nan_v, 400.0, 0, "bad"},
        {2000.0, 3000.0, 0, "off screen"},
        {-1e300, 1e300, 1, "huge"},
    }}, {}}};
    const auto map = mapping();
    const Theme theme{};
    DrawList dl;
    auto cache = kind.make_cache();
    kind.draw(dl, map, theme, cache);
    const auto rects = rects_of(dl);
    REQUIRE(rects.size() == 2);
    for (auto* r : rects) {
        CHECK(r->rect.origin.x.raw() >= -1.f);
        CHECK(r->rect.origin.x.raw() + r->rect.extent.w.raw() <= 1001.f);
        CHECK(r->rect.origin.y.raw() >= 0.f);
        CHECK(r->rect.origin.y.raw() + r->rect.extent.h.raw() <= 100.f);
    }
    const auto texts = texts_of(dl);
    REQUIRE(texts.size() == 2);
    for (auto* t : texts) {
        CHECK(t->origin.x.raw() >= 0.f);
        CHECK(t->origin.x.raw() + text_width(nullptr, t->text, t->size) <= 1000.f);
        CHECK(t->text != "bad");
    }

    DrawList empty_dl;
    GraphKind empty{SpanKind{}};
    auto empty_cache = empty.make_cache();
    empty.draw(empty_dl, map, theme, empty_cache);
    CHECK(empty_dl.commands.empty());
}

TEST_CASE("GraphKind over spans: a degenerate mapping draws nothing")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{1.0, 2.0, 0, "a"}}}, {}}};
    DrawList dl;
    auto cache = kind.make_cache();
    kind.draw(dl, mapping(5.0, 5.0), Theme{}, cache);
    kind.draw(dl, mapping(nan_v, 5.0), Theme{}, cache);
    CHECK(dl.commands.empty());
}

TEST_CASE("SpanData: each span keeps its index in the caller's input")
{
    SpanData d{std::vector<Span>{
        {5.0, 6.0, 1, "b"},
        {nan_v, 2.0, 0, "bad"},
        {1.0, 2.0, 0, "a"},
        {1.0, 2.0, 0, "a"},
    }};
    REQUIRE(d.size() == 3);
    CHECK(d.source_index(0) == 2);
    CHECK(d.source_index(1) == 3);
    CHECK(d.source_index(2) == 0);
    auto h = hit_span(d, 5.5, 1.5, 0.0);
    REQUIRE(h.has_value());
    CHECK(h->source_index == 0);
    CHECK(h->index == 2);
    CHECK(h->kind == 0);   // the owner of the kind fills it in
    CHECK(hit_span(d, 1.5, 0.5, 0.0)->source_index == 3);   // equal spans: the later one is on top
}

TEST_CASE("SpanData: lanes are capped; a lane far above the others costs nothing extra")
{
    SpanData d{std::vector<Span>{
        {0.0, 1.0, INT_MAX, "int max"},
        {0.0, 1.0, max_lane + 1, "over the cap"},
        {0.0, 1.0, max_lane, "at the cap"},
        {0.0, 1.0, 50'000, "thread id"},
        {0.0, 1.0, 0, "zero"},
    }};
    REQUIRE(d.size() == 3);
    CHECK(d.lane_count() == max_lane + 1);
    CHECK(d.next_lane(0) == 0);
    CHECK(d.next_lane(1) == 50'000);
    CHECK(d.next_lane(50'001) == max_lane);
    CHECK_FALSE(d.next_lane(max_lane + 1).has_value());
    CHECK_FALSE(SpanData{}.next_lane(0).has_value());
}

TEST_CASE("draw visits only the lanes that hold spans")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{0.0, 500.0, 0, "a"}, {0.0, 500.0, 50'000, "b"}}}, {}}};
    DrawList dl;
    auto cache = kind.make_cache();
    kind.draw(dl, mapping(0.0, 1000.0, 0.0, 50'001.0), Theme{}, cache);
    CHECK(std::any_cast<KindDrawCache&>(cache).lanes_visited == 2);
}

TEST_CASE("hit_span: overlap and slop")
{
    SpanData d{std::vector<Span>{{0.0, 1000.0, 0, "long"}, {500.3, 500.3, 0, "marker"}, {600.0, 700.0, 0, "inner"}}};
    CHECK(hit_span(d, 650.0, 0.5, 1.0)->span.label == "inner");
    CHECK(hit_span(d, 500.0, 0.5, 1.0)->span.label == "long");   // inside long beats near the marker
    CHECK(hit_span(d, 800.0, 0.5, 1.0)->span.label == "long");
}

TEST_CASE("span_rect: the rectangle a span is drawn in, at least a pixel wide")
{
    const auto map = mapping();
    const Rect r = span_rect(map, Span{100.0, 200.0, 1, ""});
    CHECK(r.origin.x.raw() == doctest::Approx(100.0));
    CHECK(r.extent.w.raw() == doctest::Approx(100.0));
    CHECK(r.origin.y.raw() >= 0.f);
    CHECK(r.origin.y.raw() + r.extent.h.raw() == doctest::Approx(50.0));
    CHECK(span_rect(map, Span{300.0, 300.0, 0, ""}).extent.w.raw() == doctest::Approx(1.0));
    const LaneRows rows = lane_rows(map, 0);
    CHECK(rows.bottom.raw() == doctest::Approx(100.0));
}

// ---- Spans in PlotModel and PlotPanel ----

namespace {

struct PlotRig {
    Theme theme = classic_dark_theme();
    WidgetNode node;
    Rect bounds{Point{X{0}, Y{0}}, Size{Width{400}, Height{300}}};
    PlotRig()
    {
        node.theme = &theme;
        node.canvas_bounds = bounds;
        node.visual_state.hovered = true;   // the pointer is on the plot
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

// The middle of a span's rectangle in canvas pixels.
Point centre_of(const PlotMapping& map, const Span& s)
{
    const Rect r = span_rect(map, s);
    return Point{r.origin.x + DX{r.extent.w.raw() / 2.f}, r.origin.y + DY{r.extent.h.raw() / 2.f}};
}

std::vector<Span> three_lanes()
{
    return {{0.0, 0.004, 0, "parse"}, {0.004, 0.010, 1, "render"}, {0.002, 0.003, 2, "lex"}};
}

bool has_text(const DrawList& dl, std::string_view text)
{
    for (auto* t : texts_of(dl))
        if (t->text == text) return true;
    return false;
}

const RectOutline* outline_of(const DrawList& dl, Rect r)
{
    for (const auto& c : dl.commands)
        if (auto* o = std::get_if<RectOutline>(&c))
            if (std::abs(o->rect.origin.x.raw() - r.origin.x.raw()) < 1.5f
                && std::abs(o->rect.extent.w.raw() - r.extent.w.raw()) < 3.f
                && std::abs(o->rect.origin.y.raw() - r.origin.y.raw()) < 1.5f)
                return o;
    return nullptr;
}

} // namespace

TEST_CASE("PlotModel: spans are added, counted, removed and cleared")
{
    PlotModel plot;
    CHECK(plot.spans_count() == 0);
    plot.add_spans(SpanData{three_lanes()});
    plot.add_spans(std::vector<Span>{{0.0, 1.0, 0, "x"}}, SpanStyle{.labels = false});
    CHECK(plot.spans_count() == 2);
    plot.remove_spans(5);
    CHECK(plot.spans_count() == 2);
    plot.remove_spans(0);
    CHECK(plot.spans_count() == 1);
    plot.clear_spans();
    CHECK(plot.spans_count() == 0);
}

TEST_CASE("PlotModel: the fit takes the spans' x extent and lanes 0 .. lane_count, unpadded")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    plot.lane_height = 0.f;   // the lanes stretch: the y range is the fit
    const auto map = plot.mapping(rig.bounds);
    CHECK(map.x_range.min == doctest::Approx(0.0));
    CHECK(map.x_range.max == doctest::Approx(0.010));
    // Lanes run top-down by default: lane L covers data y from -(L + 1) to -L.
    CHECK(map.y_range.min == doctest::Approx(-3.0));
    CHECK(map.y_range.max == doctest::Approx(0.0));
    plot.lane_order = LaneOrder::BottomUp;
    const auto up = plot.mapping(rig.bounds);
    CHECK(up.y_range.min == doctest::Approx(0.0));
    CHECK(up.y_range.max == doctest::Approx(3.0));
}

TEST_CASE("PlotModel: line series and spans fit together")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 10.0, 0, "a"}}});
    plot.add_series(XYData{{-10.0, 0.0}, {0.0, 5.0}}, SeriesStyle{});
    const auto map = plot.mapping(rig.bounds);
    CHECK(map.x_range.min < -10.0);   // the series' padded range
    CHECK(map.x_range.max >= 10.0);
    CHECK(map.y_range.max > 5.0);
    CHECK(map.y_range.min <= 0.0);
}

TEST_CASE("PlotModel: adding spans after a first fit refits at once")
{
    PlotRig rig;
    PlotModel plot;
    plot.lane_height = 0.f;
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 1.0, 0, "a"}}});
    (void)rig.draw(plot);
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 5.0, 3, "b"}}});
    const auto map = plot.mapping(rig.bounds);
    CHECK(map.x_range.max == doctest::Approx(5.0));
    CHECK(map.y_range.min == doctest::Approx(-4.0));
}

TEST_CASE("PlotModel: lane names on the y axis, lane numbers when there are none")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    auto y_axis_texts = [&](const DrawList& dl) {
        const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
        std::vector<std::string> out;
        for (auto* t : texts_of(dl))
            if (t->origin.x < map.left() && t->origin.y < map.bottom()) out.push_back(t->text);
        return out;
    };
    const auto numbers = y_axis_texts(rig.draw(plot));
    CHECK(numbers == std::vector<std::string>{"0", "1", "2"});

    plot.lane_labels.set({"main", "worker", "io"});
    const auto names = y_axis_texts(rig.draw(plot));
    CHECK(names == std::vector<std::string>{"main", "worker", "io"});
    // Each name is centred on its lane.
    const DrawList drawn = rig.draw(plot);
    for (auto* t : texts_of(drawn))
        if (t->text == "worker") {
            const LaneRows rows = lane_rows(plot.mapping(rig.bounds, rig.theme.measurer), 1);
            CHECK(t->origin.y > rows.top - DY{2.f});
            CHECK(t->origin.y < rows.bottom);
        }
}

TEST_CASE("PlotModel: many thin lanes keep their labels apart")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<Span> spans;
    for (int lane = 0; lane < 1000; ++lane) spans.push_back({0.0, 1.0, lane, ""});
    plot.add_spans(SpanData{std::move(spans)});
    const DrawList dl = rig.draw(plot);
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    std::vector<float> ys;
    for (auto* t : texts_of(dl))
        if (t->origin.x < map.left() && t->origin.y < map.bottom()) ys.push_back(t->origin.y.raw());
    REQUIRE(ys.size() >= 2);
    std::ranges::sort(ys);
    for (size_t i = 1; i < ys.size(); ++i) CHECK(ys[i] - ys[i - 1] >= line_height(nullptr, tick_font_size));
}

TEST_CASE("PlotModel: hovering a span describes it; empty space clears it")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 1.0, 0, "x"}}});
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{centre_of(map, three_lanes()[0])});
    REQUIRE(plot.hovered.get().has_value());
    CHECK(plot.hovered.get()->span.label == "parse");
    CHECK(plot.hovered.get()->kind == 1);
    CHECK(has_text(rig.draw(plot), "parse — 4 ms"));

    rig.send(plot, MouseMove{centre_of(map, Span{0.008, 0.009, 2, ""})});
    CHECK_FALSE(plot.hovered.get().has_value());
    CHECK_FALSE(has_text(rig.draw(plot), "parse — 4 ms"));
}

TEST_CASE("PlotModel: the tooltip formats the duration with the spans' own format, else SI; never the x tick format")
{
    PlotRig rig;
    PlotModel plot;
    plot.x_tick_format = [](double v) { return fmt::format("{:g} w", v * 1000.0); };
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{centre_of(map, three_lanes()[0])});
    CHECK(has_text(rig.draw(plot), "parse — 4 ms"));

    plot.clear_spans();
    plot.add_spans(SpanData{three_lanes()}, SpanStyle{.duration_format = [](double) { return std::string{"own"}; }});
    rig.send(plot, MouseMove{centre_of(map, three_lanes()[0])});
    CHECK(has_text(rig.draw(plot), "parse — own"));
}

TEST_CASE("PlotModel: hovering a merged block says how many spans it holds")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<Span> spans{{0.0, 1000.0, 1, "wide"}};
    for (int i = 0; i < 500; ++i) spans.push_back({500.0 + i * 1e-4, 500.0 + i * 1e-4 + 1e-5, 0, "tiny"});
    plot.add_spans(SpanData{std::move(spans)});
    const auto map = plot.mapping(rig.bounds);
    const Point at = map.to_pixel(500.025, lane_space(0.5, map.lane_order));
    rig.send(plot, MouseMove{at});
    REQUIRE(plot.hovered.get().has_value());
    CHECK(plot.hovered.get()->merged == 500);
    CHECK(has_text(rig.draw(plot), "500 spans"));
}

TEST_CASE("PlotModel: a click selects the span under it and outlines it; a click on empty space clears")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<SpanHit> clicked;
    plot.on_span_click = [&](const SpanHit& h) { clicked.push_back(h); };
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    rig.click(plot, centre_of(map, three_lanes()[1]));
    REQUIRE(plot.selected.get().has_value());
    CHECK(plot.selected.get()->span.label == "render");
    CHECK(plot.selected.get()->source_index == 1);
    REQUIRE(clicked.size() == 1);
    CHECK(clicked[0] == *plot.selected.get());

    const DrawList dl = rig.draw(plot);
    // The draw list is in canvas coordinates; span_rect over the canvas mapping is too.
    CHECK(outline_of(dl, span_rect(map, three_lanes()[1])) != nullptr);

    rig.click(plot, centre_of(map, Span{0.008, 0.009, 2, ""}));
    CHECK_FALSE(plot.selected.get().has_value());
    CHECK(clicked.size() == 1);
}

TEST_CASE("PlotModel: a drag pans and does not select")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    const Point p = centre_of(map, three_lanes()[1]);
    rig.send(plot, MouseButton{p, buttons::left, true});
    rig.send(plot, MouseMove{Point{p.x + DX{60.f}, p.y}});
    rig.send(plot, MouseButton{Point{p.x + DX{60.f}, p.y}, buttons::left, false});
    CHECK_FALSE(plot.selected.get().has_value());
    CHECK(plot.view.get().offset_x != 0.0);
}

TEST_CASE("PlotModel: a plot of spans only zooms and pans along x; with series both axes move")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    const Point c = map.plot_area.center();
    rig.send(plot, MouseScroll{c, DX{0}, DY{3}});
    CHECK(plot.view.get().scale_x > 1.0);
    CHECK(plot.view.get().scale_y == 1.0);
    rig.send(plot, MouseButton{c, buttons::left, true});
    rig.send(plot, MouseMove{Point{c.x + DX{30.f}, c.y + DY{40.f}}});
    rig.send(plot, MouseButton{Point{c.x + DX{30.f}, c.y + DY{40.f}}, buttons::left, false});
    CHECK(plot.view.get().offset_x != 0.0);
    CHECK(plot.view.get().offset_y == 0.0);
    CHECK(plot.y_range.get().auto_fit);   // y keeps following the lanes

    plot.reset_view();
    plot.lane_height = 0.f;   // rows of a fixed height have no y zoom
    plot.zoom_axes = ZoomAxes::Both;
    rig.send(plot, MouseScroll{c, DX{0}, DY{3}});
    CHECK(plot.view.get().scale_y > 1.0);

    PlotModel mixed;
    mixed.add_spans(SpanData{three_lanes()});
    mixed.add_series(XYData{{0.0, 0.01}, {0.0, 3.0}}, SeriesStyle{});
    rig.send(mixed, MouseScroll{c, DX{0}, DY{3}});
    CHECK(mixed.view.get().scale_y > 1.0);
}

namespace {
struct SpanPlotApp {
    PlotModel plot;
    void view(WidgetTree::ViewBuilder& vb) { vb.canvas(plot); }
};
struct SpanPanelApp {
    PlotGroup group;
    PlotPanel* panel = &group.add_plot("a");
    void view(WidgetTree::ViewBuilder& vb) { group.view(vb); }
};
template <typename M, typename Poke>
bool poke_dirties(Poke poke)
{
    auto m = std::make_unique<M>();
    WidgetTree tree(*m);
    tree.clear_dirty();
    poke(*m);
    return tree.any_dirty();
}
} // namespace

TEST_CASE("vb.canvas(plot) repaints on the span state: selection, hover, lane names")
{
    CHECK(poke_dirties<SpanPlotApp>([](auto& m) { m.plot.selected.set(SpanHit{}); }));
    CHECK(poke_dirties<SpanPlotApp>([](auto& m) { m.plot.hovered.set(SpanHit{}); }));
    CHECK(poke_dirties<SpanPlotApp>([](auto& m) { m.plot.lane_labels.set({"a"}); }));
    CHECK(poke_dirties<SpanPanelApp>([](auto& m) { m.panel->selected.set(SpanHit{}); }));
    CHECK(poke_dirties<SpanPanelApp>([](auto& m) { m.panel->hovered.set(SpanHit{}); }));
    CHECK(poke_dirties<SpanPanelApp>([](auto& m) { m.panel->lane_labels.set({"a"}); }));
}

TEST_CASE("PlotModel: a plot without spans draws exactly what it drew before spans were added and cleared")
{
    PlotRig rig;
    PlotModel plain;
    plain.add_series(XYData{{0.0, 1.0, 2.0}, {0.0, 1.0, 0.0}}, SeriesStyle{});
    PlotModel cleared;
    cleared.add_series(XYData{{0.0, 1.0, 2.0}, {0.0, 1.0, 0.0}}, SeriesStyle{});
    cleared.add_spans(SpanData{three_lanes()});
    cleared.clear_spans();
    CHECK(rig.draw(plain).commands == rig.draw(cleared).commands);
}

TEST_CASE("PlotGroup: a span panel shares x zoom, pan and cursor with a line panel, whose drawing is unchanged")
{
    PlotRig rig;
    PlotGroup lines_only;
    auto& a1 = lines_only.add_plot("A");
    a1.add_series(XYData{{0.0, 0.005, 0.010}, {0.0, 1.0, 0.0}}, SeriesStyle{});
    auto& a2 = lines_only.add_plot("B");
    a2.add_series(XYData{{0.0, 0.010}, {0.0, 1.0}}, SeriesStyle{});

    PlotGroup with_spans;
    auto& b1 = with_spans.add_plot("A");
    b1.add_series(XYData{{0.0, 0.005, 0.010}, {0.0, 1.0, 0.0}}, SeriesStyle{});
    auto& spans = with_spans.add_plot("B");
    spans.add_spans(SpanData{three_lanes()});

    CHECK(rig.draw(a1).commands == rig.draw(b1).commands);

    const auto map = spans.mapping(rig.bounds);
    const Point c = map.plot_area.center();
    rig.send(spans, MouseScroll{c, DX{0}, DY{3}});
    CHECK(with_spans.x_view.get().scale_x > 1.0);
    CHECK(spans.y_view.get().scale_y == 1.0);
    CHECK(b1.mapping(rig.bounds).x_range == spans.mapping(rig.bounds).x_range);

    rig.send(spans, MouseMove{centre_of(spans.mapping(rig.bounds), three_lanes()[1])});
    CHECK(with_spans.cursor.get().visible);
    REQUIRE(spans.hovered.get().has_value());
    CHECK(spans.hovered.get()->span.label == "render");

    rig.click(spans, centre_of(spans.mapping(rig.bounds), three_lanes()[1]));
    REQUIRE(spans.selected.get().has_value());
    CHECK(spans.selected.get()->span.label == "render");
}

// ---- Fix round 1 ----

TEST_CASE("Lanes run top-down by default, bottom-up as an option: drawing, hit test and labels agree")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    plot.lane_labels.set({"main", "worker", "io"});
    auto check_order = [&](bool top_down) {
        const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
        const LaneRows l0 = lane_rows(map, 0), l1 = lane_rows(map, 1);
        CHECK((l0.top < l1.top) == top_down);
        rig.send(plot, MouseMove{centre_of(map, three_lanes()[0])});
        REQUIRE(plot.hovered.get().has_value());
        CHECK(plot.hovered.get()->span.label == "parse");
        float main_y = 0.f, worker_y = 0.f;
        const DrawList drawn = rig.draw(plot);
        for (auto* t : texts_of(drawn)) {
            if (t->text == "main") main_y = t->origin.y.raw();
            if (t->text == "worker") worker_y = t->origin.y.raw();
        }
        CHECK((main_y < worker_y) == top_down);
        CHECK(main_y > l0.top.raw() - 2.f);
        CHECK(main_y < l0.bottom.raw());
    };
    check_order(true);
    plot.lane_order = LaneOrder::BottomUp;
    check_order(false);
}

TEST_CASE("Adjacent lanes keep a visible gap")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    const LaneRows l0 = lane_rows(map, 0), l1 = lane_rows(map, 1);
    CHECK((l1.top - l0.bottom).raw() >= 2.f - 1e-3f);
}

TEST_CASE("PlotGroup: only the hovered panel shows a tooltip")
{
    PlotRig rig;
    PlotGroup group;
    auto& a = group.add_plot("A");
    auto& b = group.add_plot("B");
    a.add_spans(SpanData{three_lanes()});
    b.add_spans(SpanData{three_lanes()});
    WidgetNode node_a, node_b;
    for (WidgetNode* n : {&node_a, &node_b}) {
        n->theme = &rig.theme;
        n->canvas_bounds = rig.bounds;
    }
    node_a.visual_state.hovered = true;

    a.handle_canvas_input(MouseMove{centre_of(a.mapping(rig.bounds), three_lanes()[0])}, node_a, rig.bounds);
    auto draw = [&](PlotPanel& p, WidgetNode& n) {
        DrawList dl;
        p.canvas(dl, rig.bounds, n);
        return dl;
    };
    CHECK(has_text(draw(a, node_a), "parse — 4 ms"));

    node_a.visual_state.hovered = false;   // the pointer moves on to B
    node_b.visual_state.hovered = true;
    b.handle_canvas_input(MouseMove{centre_of(b.mapping(rig.bounds), three_lanes()[1])}, node_b, rig.bounds);
    CHECK_FALSE(has_text(draw(a, node_a), "parse — 4 ms"));
    CHECK(has_text(draw(b, node_b), "render — 6 ms"));
}

TEST_CASE("PlotModel: the cursor line is not drawn once the pointer has left the plot")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{0.0, 1.0}, {0.0, 1.0}}, SeriesStyle{});
    PlotModel no_cursor;
    no_cursor.add_series(XYData{{0.0, 1.0}, {0.0, 1.0}}, SeriesStyle{});
    rig.send(plot, MouseMove{plot.mapping(rig.bounds).plot_area.center()});
    CHECK(rig.draw(plot).commands != rig.draw(no_cursor).commands);
    rig.node.visual_state.hovered = false;
    CHECK(rig.draw(plot).commands == rig.draw(no_cursor).commands);
}

TEST_CASE("PlotGroup: the span click hook can zoom the group's x axis")
{
    PlotRig rig;
    PlotGroup group;
    auto& spans = group.add_plot("S");
    spans.add_spans(SpanData{three_lanes()});
    spans.on_span_click = [&](const SpanHit& h) {
        group.x_range.set(AxisRange{h.span.start, h.span.end, false});
        group.x_view.set(ViewTransform{});
    };
    rig.send(spans, MouseScroll{spans.mapping(rig.bounds).plot_area.center(), DX{0}, DY{2}});
    REQUIRE(group.x_view.get().scale_x > 1.0);
    rig.click(spans, centre_of(spans.mapping(rig.bounds), three_lanes()[1]));
    REQUIRE(spans.selected.get().has_value());
    CHECK(group.x_view.get() == ViewTransform{});
    CHECK(group.x_range.get() == AxisRange{0.004, 0.010, false});
}

TEST_CASE("A click that selects a span leaves x auto-fitting: spans added later are in view")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    rig.click(plot, centre_of(plot.mapping(rig.bounds), three_lanes()[1]));
    REQUIRE(plot.selected.get().has_value());
    CHECK(plot.x_range.get().auto_fit);
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 0.050, 0, "later"}}});
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(0.050));
}

TEST_CASE("PlotGroup: panels share one x fit and one left edge before any pan")
{
    PlotRig rig;
    PlotGroup group;
    auto& signal = group.add_plot("signal");
    signal.add_series(XYData{{-0.002, 0.020}, {0.0, 1.0}}, SeriesStyle{});
    auto& timeline = group.add_plot("");
    timeline.add_spans(SpanData{three_lanes()});
    timeline.lane_labels.set({"the main thread of the app", "worker", "io"});
    const auto ms = signal.mapping(rig.bounds, rig.theme.measurer);
    const auto mt = timeline.mapping(rig.bounds, rig.theme.measurer);
    CHECK(ms.x_range == mt.x_range);
    CHECK(ms.x_range.min < -0.002);   // the series' padded fit holds the spans too
    CHECK(ms.plot_area.origin.x == mt.plot_area.origin.x);
    CHECK(ms.plot_area.extent.w == mt.plot_area.extent.w);

    // The panels draw what their mappings say: the plot background starts at that edge.
    auto background_left = [&](PlotPanel& p) {
        DrawList dl;
        p.canvas(dl, rig.bounds, rig.node);
        return rects_of(dl).front()->rect.origin.x;
    };
    CHECK(background_left(signal) == background_left(timeline));
    CHECK(background_left(signal) == ms.plot_area.origin.x);
}

TEST_CASE("PlotGroup of line panels: one left edge, wide enough for every panel's ticks")
{
    PlotRig rig;
    PlotGroup group;
    auto& small = group.add_plot("a");
    small.add_series(XYData{{0.0, 1.0}, {0.0, 1.0}}, SeriesStyle{});
    auto& big = group.add_plot("b");
    big.add_series(XYData{{0.0, 1.0}, {0.0, 123456.0}}, SeriesStyle{});
    const auto m1 = small.mapping(rig.bounds, rig.theme.measurer);
    const auto m2 = big.mapping(rig.bounds, rig.theme.measurer);
    CHECK(m1.plot_area.origin.x == m2.plot_area.origin.x);
}

TEST_CASE("span colours: many distinct fills, so two frames rarely look alike")
{
    const Theme dark = classic_dark_theme();
    std::vector<Color> seen;
    for (int i = 0; i < 400; ++i) {
        const Color c = span_color(dark, label_hash("frame" + std::to_string(i)));
        if (std::find(seen.begin(), seen.end(), c) == seen.end()) seen.push_back(c);
    }
    CHECK(seen.size() >= 48);
}

TEST_CASE("adjacent spans in a lane are told apart by a 1 px gap")
{
    const Theme theme = classic_dark_theme();
    KindDrawCache cache;
    DrawList dl;
    SpanKind kind{SpanData{std::vector<Span>{{0.0, 500.0, 0, "a"}, {500.0, 1000.0, 0, "b"}}}, {}};
    kind.draw(dl, mapping(0.0, 1000.0, 0.0, 1.0), theme, cache);
    const auto rects = rects_of(dl);
    REQUIRE(rects.size() == 2);
    const float first_right = rects[0]->rect.origin.x.raw() + rects[0]->rect.extent.w.raw();
    CHECK(rects[1]->rect.origin.x.raw() - first_right >= 1.f);
}

TEST_CASE("lane_window: rows of fixed height from the root side, panned within the lanes")
{
    const AxisRange top = lane_window(3.0, 200.f, 20.f, LaneOrder::TopDown, 0.0);
    CHECK(top.min == doctest::Approx(-10.0));
    CHECK(top.max == doctest::Approx(0.0));
    const AxisRange bottom = lane_window(3.0, 200.f, 20.f, LaneOrder::BottomUp, 0.0);
    CHECK(bottom.min == doctest::Approx(0.0));
    CHECK(bottom.max == doctest::Approx(10.0));
    CHECK(lane_window(3.0, 200.f, 20.f, LaneOrder::TopDown, -4.0) == top);   // nothing to scroll
    const AxisRange scrolled = lane_window(30.0, 200.f, 20.f, LaneOrder::TopDown, -5.0);
    CHECK(scrolled.min == doctest::Approx(-15.0));
    CHECK(scrolled.max == doctest::Approx(-5.0));
    CHECK(lane_window(30.0, 200.f, 20.f, LaneOrder::TopDown, -100.0).min == doctest::Approx(-30.0));
    CHECK(lane_window(30.0, 200.f, 20.f, LaneOrder::TopDown, 3.0).max == doctest::Approx(0.0));
    CHECK(lane_window(30.0, 200.f, 20.f, LaneOrder::BottomUp, 100.0).max == doctest::Approx(30.0));
    CHECK(lane_window(30.0, 200.f, 20.f, LaneOrder::BottomUp, -3.0).min == doctest::Approx(0.0));
}

TEST_CASE("a span plot has rows of lane_height, the first lane at the root side, empty space beyond")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    const auto map = plot.mapping(rig.bounds);
    const Rect lane0 = span_rect(map, three_lanes()[0]);
    const Rect lane2 = span_rect(map, three_lanes()[2]);
    CHECK(lane0.origin.y.raw() <= map.top().raw() + 2.5f);
    CHECK(lane0.extent.h.raw() >= 16.f);
    CHECK(lane0.extent.h.raw() <= 20.f);
    CHECK(lane2.origin.y.raw() + lane2.extent.h.raw() < map.bottom().raw() - 100.f);

    plot.lane_order = LaneOrder::BottomUp;
    const auto up = plot.mapping(rig.bounds);
    const Rect up0 = span_rect(up, three_lanes()[0]);
    CHECK(up0.origin.y.raw() + up0.extent.h.raw() >= up.bottom().raw() - 1.f);
    CHECK(span_rect(up, three_lanes()[2]).origin.y.raw() > up.top().raw() + 100.f);

    plot.lane_height = 0.f;
    const Rect stretched = span_rect(plot.mapping(rig.bounds), three_lanes()[0]);
    CHECK(stretched.extent.h.raw() > 60.f);
}

TEST_CASE("lanes taller than the plot scroll with a drag, clamped; the wheel keeps zooming x only")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<Span> deep;
    for (int l = 0; l < 100; ++l) deep.push_back({0.0, 10.0, l, "f"});
    plot.add_spans(SpanData{deep});
    const auto start = plot.mapping(rig.bounds);
    const Point from = start.plot_area.center();
    const auto above = [&](float px) { return Point{from.x, from.y + DY{-px}}; };
    rig.send(plot, MouseButton{from, buttons::left, true});
    rig.send(plot, MouseMove{above(100.f)});
    rig.send(plot, MouseButton{above(100.f), buttons::left, false});
    const auto moved = plot.mapping(rig.bounds);
    CHECK(moved.y_range.min < start.y_range.min - 4.0);   // 100 px = 5 rows
    CHECK(moved.y_range.max - moved.y_range.min == doctest::Approx(start.y_range.max - start.y_range.min));

    rig.send(plot, MouseButton{from, buttons::left, true});
    rig.send(plot, MouseMove{above(5000.f)});
    rig.send(plot, MouseButton{above(5000.f), buttons::left, false});
    CHECK(plot.mapping(rig.bounds).y_range.min == doctest::Approx(-100.0));

    rig.send(plot, MouseScroll{from, DX{0}, DY{3}});
    CHECK(plot.view.get().scale_y == 1.0);
    CHECK(plot.view.get().scale_x > 1.0);
}

TEST_CASE("without lane numbers the y axis is empty and takes no width")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    plot.lane_numbers = false;
    const auto axis = plot.lane_axis(nullptr);
    REQUIRE(axis.has_value());
    CHECK(axis->widest.raw() == 0.f);
    CHECK(compute_ticks(plot.mapping(rig.bounds), nullptr, &*axis).y.empty());
    plot.lane_labels.set({"main"});
    const auto named = plot.lane_axis(nullptr);
    CHECK(named->widest.raw() > 0.f);
}

TEST_CASE("lane numbers stop at the last lane when the plot has room beyond it")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    const auto axis = plot.lane_axis(nullptr);
    REQUIRE(axis.has_value());
    const auto map = plot.mapping(rig.bounds);
    CHECK(lane_tick_text(*axis, lane_space(1.5, map.lane_order)) == "1");
    CHECK(lane_tick_text(*axis, lane_space(5.5, map.lane_order)).empty());
    for (double t : compute_ticks(map, nullptr, &*axis).y)
        CHECK(!lane_tick_text(*axis, t).empty());
}

// ---- Final fix wave ----

TEST_CASE("an empty span set does not pull the auto-fit toward 0..1")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{1000.0, 2000.0}, {5.0, 6.0}}, SeriesStyle{});
    plot.add_spans(SpanData{});
    const auto map = plot.mapping(rig.bounds);
    CHECK(map.x_range.min >= 900.0);
    CHECK(map.y_range.min >= 4.0);
}

TEST_CASE("PlotGroup: a panel with only an empty span set leaves the shared x fit alone")
{
    PlotRig rig;
    PlotGroup group;
    auto& signal = group.add_plot("signal");
    signal.add_series(XYData{{1000.0, 2000.0}, {5.0, 6.0}}, SeriesStyle{});
    auto& timeline = group.add_plot("timeline");
    timeline.add_spans(SpanData{});
    CHECK(signal.mapping(rig.bounds).x_range.min >= 900.0);
    CHECK(timeline.mapping(rig.bounds).x_range.min >= 900.0);
}

TEST_CASE("a trailing empty timeline track gets its lane, so its name shows")
{
    PlotRig rig;
    PlotModel plot;
    plot.lane_height = 0.f;
    const std::vector<timeline::Track> tracks{{"CPU", {{0.0, 1.0, "a"}}}, {"GPU", {}}};
    plot.add_timeline(timeline::build(tracks));
    const auto axis = plot.lane_axis(nullptr);
    REQUIRE(axis.has_value());
    CHECK(axis->count == 2);
    const auto map = plot.mapping(rig.bounds);
    CHECK(map.y_range.max - map.y_range.min == doctest::Approx(2.0));
    const auto names = [&] {
        std::vector<std::string> out;
        const DrawList drawn = rig.draw(plot);
        for (auto* t : texts_of(drawn))
            if (t->origin.x < map.left()) out.push_back(t->text);
        return out;
    }();
    CHECK(std::ranges::find(names, std::string{"GPU"}) != names.end());
}

TEST_CASE("PlotModel: a cursor the app sets draws whether or not the pointer is over the plot")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{0.0, 1.0}, {0.0, 1.0}}, SeriesStyle{});
    PlotModel no_cursor;
    no_cursor.add_series(XYData{{0.0, 1.0}, {0.0, 1.0}}, SeriesStyle{});
    rig.node.visual_state.hovered = false;
    plot.cursor.set(CursorState{0.5, 0.5, true});
    CHECK(rig.draw(plot).commands != rig.draw(no_cursor).commands);

    rig.node.visual_state.hovered = true;
    rig.send(plot, MouseMove{plot.mapping(rig.bounds).plot_area.center()});
    rig.node.visual_state.hovered = false;   // the pointer moves on: its cursor goes
    CHECK(rig.draw(plot).commands == rig.draw(no_cursor).commands);
    plot.cursor.set(CursorState{0.25, 0.25, true});   // the app moves it again: it is back
    CHECK(rig.draw(plot).commands != rig.draw(no_cursor).commands);
}

TEST_CASE("ZoomAxes::Both zooms the rows of a fixed-row plot")
{
    PlotRig rig;
    PlotModel plot;
    plot.zoom_axes = ZoomAxes::Both;
    plot.add_spans(SpanData{three_lanes()});
    const float before = lane_rows(plot.mapping(rig.bounds), 0).height().raw();
    rig.send(plot, MouseScroll{plot.mapping(rig.bounds).plot_area.center(), DX{0}, DY{3}});
    CHECK(plot.view.get().scale_y > 1.0);
    CHECK(lane_rows(plot.mapping(rig.bounds), 0).height().raw() > before + 1.f);
}

TEST_CASE("clear_spans undoes what add_timeline and add_flame_graph set, not what the app set")
{
    PlotModel plot;
    plot.add_timeline(timeline::build(std::vector<timeline::Track>{{"CPU", {{0.0, 1.0, "a"}}}}));
    CHECK(plot.lane_labels.get() == std::vector<std::string>{"CPU"});
    plot.clear_spans();
    CHECK(plot.lane_labels.get().empty());

    plot.lane_labels.set({"mine"});
    plot.add_spans(SpanData{three_lanes()});
    plot.clear_spans();
    CHECK(plot.lane_labels.get() == std::vector<std::string>{"mine"});

    plot.add_flame_graph(flame::layout(flame::Stacks{}));
    CHECK_FALSE(plot.lane_numbers);
    plot.clear_spans();
    CHECK(plot.lane_numbers);
}

TEST_CASE("a second add_timeline replaces the lane names of the first")
{
    PlotModel plot;
    plot.add_timeline(timeline::build(std::vector<timeline::Track>{{"A", {{0.0, 1.0, "a"}}}}));
    plot.add_timeline(timeline::build(std::vector<timeline::Track>{{"B", {{0.0, 1.0, "b"}}}}));
    CHECK(plot.lane_labels.get() == std::vector<std::string>{"B"});
}

TEST_CASE("the tooltip is cut to the plot's width")
{
    PlotRig rig;
    PlotModel plot;
    const std::string huge(10'000, 'x');
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 1.0, 0, huge}}});
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{Point{map.plot_area.center().x, map.top() + DY{5.f}}});
    REQUIRE(plot.hovered.get().has_value());
    const DrawList drawn = rig.draw(plot);
    for (auto* t : texts_of(drawn))
        CHECK(text_width(rig.theme.measurer, t->text, t->size) <= map.plot_area.extent.w.raw());
}

TEST_CASE("lane_rows at a plot of no height stays finite")
{
    const PlotMapping flat{AxisRange{0.0, 1.0, false}, AxisRange{0.0, 0.0, false},
                           Rect{Point{X{0.f}, Y{0.f}}, Size{Width{100.f}, Height{0.f}}}};
    const LaneRows rows = lane_rows(flat, 0);
    CHECK(std::isfinite(rows.top.raw()));
    CHECK(std::isfinite(rows.bottom.raw()));
}

TEST_CASE("a series, lane names and an empty span set keep x at the series' range")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{1000.0, 2000.0}, {5.0, 6.0}}, SeriesStyle{});
    plot.lane_labels.set({"a", "b"});
    plot.add_spans(SpanData{});
    CHECK(plot.mapping(rig.bounds).x_range.min >= 900.0);
}

TEST_CASE("merge_lane: a span a pixel wide that overlaps a pending block is drawn on its own")
{
    SpanData d{std::vector<Span>{{100.0, 100.3, 0, "a"}, {100.1, 101.2, 0, "wide"}, {101.5, 101.6, 0, "c"}}};
    std::vector<SpanBlock> out;
    merge_lane(d, visible_spans(d, 0, 0.0, 1000.0), SpanXScale{mapping()}, out);
    REQUIRE(out.size() == 3);
    CHECK(out[0].left.raw() == doctest::Approx(100.0));
    CHECK(out[0].right.raw() == doctest::Approx(101.0));
    CHECK(out[1].count == 1);
    CHECK(d.span(out[1].first).label == "wide");
    CHECK(out[1].left.raw() == doctest::Approx(100.1));
    CHECK(out[1].right.raw() == doctest::Approx(101.2));
    CHECK(out[2].left.raw() == doctest::Approx(101.5));
}

TEST_CASE("GraphKind over spans: a hit on a merged block reports the drawn block's count and extent")
{
    std::vector<Span> v;
    for (int i = 0; i < 100; ++i) v.push_back(Span{100.0 + i * 0.5, 100.0 + i * 0.5 + 0.1, 0, ""});
    GraphKind kind{SpanKind{SpanData{std::move(v)}, {}}};
    const auto h = kind.hit(mapping(), Point{X{125.f}, Y{75.f}});
    REQUIRE(h.has_value());
    const auto& span_hit = std::get<SpanHit>(*h);
    CHECK(span_hit.merged == 100);
    CHECK(span_hit.span.start == doctest::Approx(100.0));
    CHECK(span_hit.span.end == doctest::Approx(149.6));
}

TEST_CASE("si_duration: a time that is not finite prints a dash, not 'nan ns'")
{
    CHECK(si_duration(nan_v) == "—");
    CHECK(si_duration(inf_v) == "—");
    CHECK(si_duration(-inf_v) == "—");
}

TEST_CASE("PlotModel: removing or clearing spans leaves no hover or selection that points at another slot")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    plot.add_spans(std::vector<Span>{{0.0, 0.01, 0, "second"}});
    const auto map = plot.mapping(rig.bounds);
    const Point on_second = centre_of(map, Span{0.0, 0.01, 0, "second"});
    rig.send(plot, MouseMove{on_second});
    rig.click(plot, on_second);
    REQUIRE(plot.selected.get().has_value());
    REQUIRE(plot.selected.get()->kind == 1);
    plot.remove_spans(0);
    CHECK_FALSE(plot.hovered.get().has_value());
    CHECK_FALSE(plot.selected.get().has_value());
    rig.send(plot, MouseMove{on_second});
    plot.clear_spans();
    CHECK_FALSE(plot.hovered.get().has_value());
}

TEST_CASE("ZoomAxes::Both: the wheel zooms the rows about the pointer")
{
    PlotRig rig;
    PlotModel plot;
    plot.zoom_axes = ZoomAxes::Both;
    std::vector<Span> v;
    for (int lane = 0; lane < 60; ++lane) v.push_back(Span{0.0, 1.0, lane, ""});
    plot.add_spans(SpanData{std::move(v)});
    const auto before = plot.mapping(rig.bounds);
    const LaneRows lane_before = lane_rows(before, 3);
    const Point at{before.plot_area.center().x, lane_before.top + DY{lane_before.height().raw() / 2.f}};
    rig.send(plot, MouseScroll{at, DX{0}, DY{3}});
    const LaneRows lane_after = lane_rows(plot.mapping(rig.bounds), 3);
    REQUIRE(lane_after.height().raw() > lane_before.height().raw() + 1.f);
    CHECK(at.y > lane_after.top);
    CHECK(at.y < lane_after.bottom);
}

namespace {
struct CountingMeasurer : TextMeasurer {
    mutable int calls = 0;
    float width(std::string_view s, float size, FontStyle) const override
    {
        ++calls;
        return 0.6f * size * static_cast<float>(s.size());
    }
};

int measurements_per_frame(int panels)
{
    PlotRig rig;
    CountingMeasurer counter;
    rig.theme.measurer = &counter;
    PlotGroup group;
    std::vector<PlotPanel*> all;
    for (int i = 0; i < panels; ++i) {
        all.push_back(&group.add_plot("y"));
        all.back()->add_series(XYData{{0.0, 1.0, 2.0}, {0.0, 1.0, 0.0}}, SeriesStyle{});
    }
    const auto draw_all = [&] {
        for (auto* p : all) rig.draw(*p);
    };
    draw_all();
    counter.calls = 0;
    draw_all();
    return counter.calls;
}
} // namespace

TEST_CASE("PlotGroup: the left margin is not measured again by every panel on every frame")
{
    CHECK(measurements_per_frame(16) <= 6 * measurements_per_frame(4));   // quadratic would be 16 against 4
}

TEST_CASE("PlotModel: line series and spans in one panel are all drawn, and a span can be hovered")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{0.0, 0.01}, {0.0, 3.0}}, SeriesStyle{});
    plot.add_spans(SpanData{three_lanes()});
    const DrawList dl = rig.draw(plot);
    CHECK(std::ranges::any_of(dl.commands, [](const auto& c) { return std::holds_alternative<prism::render::Polyline>(c); }));
    CHECK(has_text(dl, "parse"));   // the span's label inside its rectangle
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{centre_of(map, three_lanes()[0])});
    REQUIRE(plot.hovered.get().has_value());
    CHECK(plot.hovered.get()->span.label == "parse");
}

TEST_CASE("PlotPanel: line series and spans in one panel fit together and are hit")
{
    PlotRig rig;
    PlotGroup group;
    auto& panel = group.add_plot("both");
    panel.add_series(XYData{{-10.0, 0.0}, {0.0, 5.0}}, SeriesStyle{});
    panel.add_spans(SpanData{std::vector<Span>{{0.0, 10.0, 0, "a"}}});
    const auto map = panel.mapping(rig.bounds);
    CHECK(map.x_range.min < -10.0);
    CHECK(map.x_range.max >= 10.0);
    CHECK(std::ranges::any_of(rig.draw(panel).commands,
                              [](const auto& c) { return std::holds_alternative<prism::render::Polyline>(c); }));
    rig.send(panel, MouseMove{centre_of(map, Span{0.0, 10.0, 0, "a"})});
    REQUIRE(panel.hovered.get().has_value());
    CHECK(panel.hovered.get()->span.label == "a");
}

TEST_CASE("vb.canvas(plot).depends_on(a watched field) subscribes once")
{
    struct App {
        PlotModel plot;
        std::size_t plain = 0, doubled = 0;
        void view(WidgetTree::ViewBuilder& vb)
        {
            plain = vb.canvas(plot).node_ref.dependencies.size();
            doubled = vb.canvas(plot).depends_on(plot.x_range, plot.hovered).node_ref.dependencies.size();
        }
    };
    App app;
    WidgetTree tree(app);
    CHECK(app.plain > 0);
    CHECK(app.doubled == app.plain);
}

// ---- Kind-neutral hits and per-kind draw caches ----

namespace {

struct CellKind {
    using Cache = int;
    std::optional<BothAxisFit> fit() const { return std::nullopt; }
    void draw(DrawList&, const PlotMapping&, const Theme&, Cache& draws) const { ++draws; }
    std::optional<CellHit> hit(const PlotMapping& map, Point p) const
    {
        if (!map.plot_area.contains(p)) return std::nullopt;
        return CellHit{.row = 3, .bin = 4, .value = 2.5, .x0 = 1.0, .x1 = 2.0, .y0 = 0.0, .y1 = 1.0};
    }
    std::string describe(const KindHit& h) const
    {
        const auto* c = std::get_if<CellHit>(&h);
        return c ? fmt::format("cell {}/{}", c->row, c->bin) : std::string{};
    }
};

} // namespace

TEST_CASE("PlotModel: a cell hit sets hovered_cell, not hovered, and shows its tooltip")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{std::vector<Span>{{0.0, 1.0, 0, "x"}}});
    const std::size_t slot = plot.add_kind(GraphKind{CellKind{}});
    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseMove{Point{map.plot_area.origin.x + DX{50.f}, map.plot_area.origin.y + DY{50.f}}});
    REQUIRE(plot.hovered_cell.get().has_value());
    CHECK(plot.hovered_cell.get()->kind == slot);
    CHECK(plot.hovered_cell.get()->row == 3);
    CHECK_FALSE(plot.hovered.get().has_value());
    CHECK(has_text(rig.draw(plot), "cell 3/4"));

    rig.send(plot, MouseMove{Point{X{-5.f}, Y{-5.f}}});
    CHECK_FALSE(plot.hovered_cell.get().has_value());
    CHECK_FALSE(has_text(rig.draw(plot), "cell 3/4"));
}

TEST_CASE("PlotModel: a click on a cell does not select a span or call on_span_click")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_kind(GraphKind{CellKind{}});
    int clicks = 0;
    plot.on_span_click = [&](const SpanHit&) { ++clicks; };
    const auto map = plot.mapping(rig.bounds);
    rig.click(plot, Point{map.plot_area.origin.x + DX{50.f}, map.plot_area.origin.y + DY{50.f}});
    CHECK(clicks == 0);
    CHECK_FALSE(plot.selected.get().has_value());
}

TEST_CASE("PlotModel: a click on a cell calls on_cell_click")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_kind(GraphKind{CellKind{}});
    std::vector<std::size_t> rows;
    plot.on_cell_click = [&](const CellHit& h) { rows.push_back(h.row); };
    rig.click(plot, plot.mapping(rig.bounds).plot_area.center());
    CHECK(rows == std::vector<std::size_t>{3});
}

TEST_CASE("PlotModel: the pointer leaving the plot for another widget clears what is hovered")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_spans(SpanData{three_lanes()});
    rig.send(plot, MouseMove{centre_of(plot.mapping(rig.bounds), three_lanes()[1])});
    REQUIRE(plot.hovered.get().has_value());
    rig.send(plot, MouseLeave{});
    CHECK_FALSE(plot.hovered.get().has_value());
}

TEST_CASE("PlotModel: a click hook that shows another graph is not zoomed by its own click")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_flame_graph(flame::layout(flame::parse_folded("main;a 30\nmain;b 10\n")));
    plot.on_span_click = [&](const SpanHit&) {
        plot.clear_spans();
        plot.add_flame_graph(flame::layout(flame::parse_folded("other 1000\n")));
        plot.reset_view();
    };
    const auto map = plot.mapping(rig.bounds);
    rig.click(plot, Point{map.left() + DX{20.f}, map.top() + DY{30.f}});
    CHECK(plot.x_range.get().auto_fit);
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(1000.0));
}

TEST_CASE("GraphKind: each kind owns its draw cache, kept across draws")
{
    GraphKind counter{CellKind{}};
    auto cache = counter.make_cache();
    DrawList dl;
    for (int i = 0; i < 3; ++i) counter.draw(dl, mapping(), Theme{}, cache);
    CHECK(std::any_cast<int&>(cache) == 3);
    auto other = counter.make_cache();
    CHECK(std::any_cast<int&>(other) == 0);
}

// ---- Point tips ----

TEST_CASE("point tips: the nearest point's text replaces the coordinates, and a click reports it")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{1.0, 2.0, 3.0}, {30.0, 20.0, 10.0}}, SeriesStyle{});
    plot.set_point_tips({{1.0, 2.0, 3.0}, {"a.c", "b.c", "c.c"}});
    std::vector<std::size_t> clicked;
    auto listening = plot.point_clicked.connect([&](std::size_t i) { clicked.push_back(i); });
    const Point near_b = plot.mapping(rig.bounds).to_pixel(2.2, 12.0);   // above the bar, off its middle

    rig.send(plot, MouseMove{near_b});
    const auto shown = rig.draw(plot);
    CHECK(has_text(shown, "b.c"));
    for (auto* t : texts_of(shown)) CHECK_FALSE(t->text.starts_with("("));
    rig.click(plot, near_b);
    CHECK(clicked == std::vector<std::size_t>{1});

    rig.send(plot, MouseButton{near_b, buttons::left, true});   // a pan is no click
    const Point away{near_b.x + DX{40.f}, near_b.y};
    rig.send(plot, MouseMove{away, buttons::left});
    rig.send(plot, MouseButton{away, buttons::left, false});
    CHECK(clicked.size() == 1);
}

TEST_CASE("point tips: go with the series, and one that is out of view is not shown")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_series(XYData{{1.0, 2.0}, {1.0, 2.0}}, SeriesStyle{});
    plot.set_point_tips({{50.0}, {"far"}});
    rig.send(plot, MouseMove{plot.mapping(rig.bounds).to_pixel(1.5, 1.5)});
    CHECK_FALSE(has_text(rig.draw(plot), "far"));
    plot.clear_series();
    CHECK_FALSE(plot.has_point_tips());
}
