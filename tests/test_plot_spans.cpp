#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot_spans.hpp>
#include <prism/core/utf8.hpp>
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

TEST_CASE("GraphKind over spans: fit, describe")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{2.0, 6.0, 0, "a"}, {1.0, 3.0, 2, "b"}}}, {}}};
    const auto fit = kind.fit();
    CHECK(fit.x.min == 1.0);
    CHECK(fit.x.max == 6.0);
    CHECK(fit.y.min == 0.0);
    CHECK(fit.y.max == 3.0);
    CHECK(kind.describe(SpanHit{.span = Span{0.0, 0.004, 0, "parse"}}) == "parse — 4 ms");
    CHECK(kind.describe(SpanHit{.span = Span{0.0, 0.004, 0, ""}}) == "4 ms");

    GraphKind empty{SpanKind{}};
    CHECK(empty.fit().x.min == 0.0);
    CHECK(empty.fit().x.max == 1.0);
}

TEST_CASE("GraphKind over spans: hit through a mapping")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{100.0, 200.0, 0, "a"}, {300.0, 300.0, 1, "zero"}}}, {}}};
    const auto map = mapping();
    // Lane 0 is the bottom half of the 100 px plot.
    auto h = kind.hit(map, Point{X{150.f}, Y{75.f}});
    REQUIRE(h.has_value());
    CHECK(h->span.label == "a");
    CHECK(kind.hit(map, Point{X{300.5f}, Y{25.f}})->span.label == "zero");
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
    KindDrawCache cache;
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
    GraphKind{SpanKind{}}.draw(empty_dl, map, theme, cache);
    CHECK(empty_dl.commands.empty());
}

TEST_CASE("GraphKind over spans: a degenerate mapping draws nothing")
{
    GraphKind kind{SpanKind{SpanData{std::vector<Span>{{1.0, 2.0, 0, "a"}}}, {}}};
    DrawList dl;
    KindDrawCache cache;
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
    KindDrawCache cache;
    kind.draw(dl, mapping(0.0, 1000.0, 0.0, 50'001.0), Theme{}, cache);
    CHECK(cache.lanes_visited == 2);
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
