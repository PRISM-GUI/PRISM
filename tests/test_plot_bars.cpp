#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::plot;

namespace {

constexpr double nan_v = std::numeric_limits<double>::quiet_NaN();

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
    DrawList draw(PlotModel& plot)
    {
        DrawList dl;
        plot.canvas(dl, bounds, node);
        return dl;
    }
    void send(PlotModel& plot, InputEvent ev) { plot.handle_canvas_input(ev, node, bounds); }
    void click(PlotModel& plot, Point p)
    {
        send(plot, MouseButton{p, buttons::left, true});
        send(plot, MouseButton{p, buttons::left, false});
    }
};

std::vector<Rect> bars_in(const DrawList& dl, Color fill)
{
    std::vector<Rect> out;
    for (const auto& c : dl.commands)
        if (const auto* r = std::get_if<FilledRect>(&c); r && r->color == fill) out.push_back(r->rect);
    return out;
}

std::vector<TextCmd> texts_in(const DrawList& dl)
{
    std::vector<TextCmd> out;
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<TextCmd>(&c)) out.push_back(*t);
    return out;
}

bool says(const DrawList& dl, std::string_view text)
{
    return std::ranges::any_of(texts_in(dl), [&](const TextCmd& t) { return t.text == text; });
}

std::vector<std::string> many_names(std::size_t n)
{
    std::vector<std::string> out;
    for (std::size_t i = 0; i < n; ++i) out.push_back("src/widgets/some_long_folder/file_" + std::to_string(i) + ".cpp");
    return out;
}

double bar_value(const BarData& d, std::size_t i) { return d.bar(i).value; }

}   // namespace

TEST_CASE("histogram: equal bins over the samples, both ends counted")
{
    const std::vector<double> samples{0.0, 1.0, 1.5, 2.0, 3.0, 4.0, nan_v};
    const BarData h = histogram(samples, {.bins = 4});
    REQUIRE(h.size() == 4);
    CHECK(h.bar(0).start == 0.0);
    CHECK(h.bar(3).end == 4.0);
    CHECK(bar_value(h, 0) == 1.0);
    CHECK(bar_value(h, 1) == 2.0);
    CHECK(bar_value(h, 2) == 1.0);
    CHECK(bar_value(h, 3) == 2.0);
    CHECK(bar_name(h.bar(1)) == "1 – 2");
}

TEST_CASE("histogram: a range leaves out what is outside; no sample, no bar; equal samples, one place")
{
    const std::vector<double> samples{-5.0, 0.5, 0.6, 9.0};
    const BarData h = histogram(samples, {.bins = 2, .range = std::pair{0.0, 1.0}});
    REQUIRE(h.size() == 2);
    CHECK(bar_value(h, 0) + bar_value(h, 1) == 2.0);
    CHECK(histogram(std::vector<double>{}).size() == 0);
    const BarData one = histogram(std::vector<double>{3.0, 3.0, 3.0});
    double count = 0.0;
    for (std::size_t i = 0; i < one.size(); ++i) count += bar_value(one, i);
    CHECK(count == 3.0);
    CHECK(one.extent() == std::pair{2.5, 3.5});
}

TEST_CASE("histogram: the bins chosen are few for few samples and never past 200")
{
    std::vector<double> samples;
    for (int i = 0; i < 100'000; ++i) samples.push_back(std::fmod(i * 0.618033988749895, 1.0));
    samples.push_back(1e6);
    CHECK(histogram(samples).size() <= 200);
    CHECK(histogram(std::vector<double>{1.0, 2.0, 3.0}).size() >= 2);
}

TEST_CASE("bars thinner than a pixel merge, and the tallest of each pixel shows")
{
    std::vector<double> values(10'000, 1.0);
    values[5'000] = 9.0;
    const BarData data = named_bars(many_names(values.size()), values);
    std::vector<BarBlock> blocks;
    merge_bars(data, {0, data.size()}, 0.04, blocks);   // 25 bars a pixel
    CHECK(blocks.size() <= 401);
    std::size_t covered = 0;
    for (const BarBlock& b : blocks) covered += b.count;
    CHECK(covered == values.size());
    const BarBlock tall = std::ranges::max(blocks, {}, &BarBlock::high);
    CHECK(tall.high == 9.0);
    CHECK(tall.tallest == 5'000);
}

TEST_CASE("bars stand on 0, each in its place, and a negative one hangs")
{
    PlotRig rig;
    PlotModel plot;
    const Color fill = Color::rgba(1, 2, 3);
    plot.add_bars(named_bars({"a", "b", "c"}, std::vector<double>{2.0, -1.0, nan_v}), {.color = fill});
    const float slot = plot.mapping(rig.bounds).plot_area.extent.w.raw() / 3.f;
    const auto rects = bars_in(rig.draw(plot), fill);
    REQUIRE(rects.size() == 2);   // no bar for a value that is not a number
    const float bottom = rects[0].origin.y.raw() + rects[0].extent.h.raw();
    CHECK(bottom == doctest::Approx(rects[1].origin.y.raw()));
    CHECK(rects[0].extent.h.raw() == doctest::Approx(2.f * rects[1].extent.h.raw()));
    CHECK((rects[1].origin.x - rects[0].origin.x).raw() == doctest::Approx(slot));
    CHECK(rects[0].extent.w.raw() < slot);
}

TEST_CASE("short names go side by side under the bars, long ones are turned, and the plot makes room")
{
    PlotRig rig;
    PlotModel few, many;
    few.add_bars(named_bars({"a", "b"}, std::vector<double>{1.0, 2.0}));
    many.add_bars(named_bars(many_names(12), std::vector<double>(12, 1.0)));

    const auto flat = texts_in(rig.draw(few));
    const auto a = std::ranges::find(flat, std::string("a"), &TextCmd::text);
    REQUIRE(a != flat.end());
    CHECK(a->angle == 0.f);

    const auto map = many.mapping(rig.bounds);
    CHECK(map.bottom() < few.mapping(rig.bounds).bottom());
    std::size_t drawn = 0;
    for (const TextCmd& t : texts_in(rig.draw(many))) {
        if (t.angle != 90.f) continue;
        ++drawn;
        const float half = text_width(nullptr, t.text, t.size) / 2.f;
        CHECK(t.origin.y.raw() - half >= map.bottom().raw());
        CHECK(t.origin.y.raw() + half <= rig.bounds.extent.h.raw());
        CHECK(t.text.ends_with(".cpp"));   // the end of a path is what tells it from the others
    }
    CHECK(drawn == 12);
}

TEST_CASE("zooming in does not turn the names back: the plot keeps its height, the bars stay on 0")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_bars(named_bars(many_names(30), std::vector<double>(30, 1.0)));
    const auto before = plot.mapping(rig.bounds);
    rig.send(plot, MouseScroll{before.plot_area.center(), DX{0}, DY{10}});
    const auto after = plot.mapping(rig.bounds);
    CHECK(after.x_range.max - after.x_range.min < 20.0);
    CHECK(after.plot_area == before.plot_area);
    CHECK(after.y_range.min == before.y_range.min);
    CHECK(after.y_range.max == before.y_range.max);
}

TEST_CASE("more names than room: some are left out, none overlap")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_bars(named_bars(many_names(500), std::vector<double>(500, 1.0)));
    std::vector<float> xs;
    for (const TextCmd& t : texts_in(rig.draw(plot)))
        if (t.angle == 90.f) xs.push_back(t.origin.x.raw());
    REQUIRE(xs.size() > 5);
    for (std::size_t i = 1; i < xs.size(); ++i) CHECK(xs[i] - xs[i - 1] >= line_height(nullptr, tick_font_size) - 0.01f);
}

TEST_CASE("the tooltip gives a thin bar's whole name and its value, above it as well as on it")
{
    PlotRig rig;
    PlotModel plot;
    const auto names = many_names(100);
    std::vector<double> values(100, 1.0);
    values[50] = 12.0;
    plot.add_bars(named_bars(names, values), {.value_format = [](double v) { return std::to_string(int(v)) + " s"; }});
    rig.send(plot, MouseMove{plot.mapping(rig.bounds).to_pixel(20.5, 11.0)});
    REQUIRE(plot.hovered_bar.get().has_value());
    CHECK(plot.hovered_bar.get()->index == 20);
    const DrawList drawn = rig.draw(plot);
    CHECK(says(drawn, names[20]));
    CHECK(says(drawn, "1 s"));
    rig.send(plot, MouseLeave{});
    CHECK_FALSE(says(rig.draw(plot), names[20]));
}

TEST_CASE("a name longer than the plot is wide goes on several lines of the tooltip")
{
    PlotRig rig;
    PlotModel plot;
    const std::string path = "/home/someone/projects/a/quite/deep/tree/of/folders/with/long/names/and/then/the_file_itself.cpp";
    plot.add_bars(named_bars({path}, std::vector<double>{1.0}));
    rig.send(plot, MouseMove{plot.mapping(rig.bounds).plot_area.center()});
    std::string joined;
    for (const TextCmd& t : texts_in(rig.draw(plot)))
        if (t.size == label_font_size) joined += t.text;
    CHECK(joined.starts_with(path));
}

TEST_CASE("where several bars share a pixel, the pointer is on the tallest")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<double> values(20'000, 1.0);
    values[10'000] = 5.0;
    plot.add_bars(named_bars(many_names(values.size()), values));
    std::vector<std::size_t> clicked;
    plot.on_bar_click = [&](const BarHit& h) { clicked.push_back(h.index); };
    rig.click(plot, plot.mapping(rig.bounds).to_pixel(10'000.5, 0.5));
    CHECK(clicked == std::vector<std::size_t>{10'000});
}

TEST_CASE("bar rows: a name and a value a row, the wheel scrolls the list and x stays")
{
    PlotRig rig;
    PlotModel plot;
    const Color fill = Color::rgba(1, 2, 3);
    std::vector<std::string> names;
    std::vector<double> values;
    for (int i = 0; i < 100; ++i) {
        names.push_back("f" + std::to_string(i) + ".cpp");
        values.push_back(100.0 - i);
    }
    plot.add_bar_rows(named_bars(names, values), {.color = fill});
    const auto before = plot.mapping(rig.bounds);
    const DrawList top = rig.draw(plot);
    CHECK(says(top, "f0.cpp"));
    CHECK(says(top, "99"));   // the value of f1.cpp, by its bar
    CHECK_FALSE(says(top, "f50.cpp"));
    const auto rects = bars_in(top, fill);
    REQUIRE(rects.size() >= 2);
    CHECK(rects[0].origin.x == rects[1].origin.x);
    CHECK(rects[0].extent.w > rects[1].extent.w);

    for (int i = 0; i < 13; ++i) rig.send(plot, MouseScroll{before.plot_area.center(), DX{0}, DY{-1}});
    CHECK(says(rig.draw(plot), "f45.cpp"));
    CHECK(plot.mapping(rig.bounds).x_range.min == before.x_range.min);
    CHECK(plot.mapping(rig.bounds).x_range.max == before.x_range.max);
    CHECK(plot.x_range.get().auto_fit);
    for (int i = 0; i < 100; ++i) rig.send(plot, MouseScroll{before.plot_area.center(), DX{0}, DY{-1}});
    CHECK(says(rig.draw(plot), "f99.cpp"));

    std::vector<std::size_t> clicked;
    plot.on_bar_click = [&](const BarHit& h) { clicked.push_back(h.index); };
    rig.click(plot, Point{before.right() - DX{5.f}, before.bottom() - DY{5.f}});   // right of its short bar
    CHECK(clicked == std::vector<std::size_t>{99});
}

TEST_CASE("clearing the bars takes their names and their scrolling back")
{
    PlotModel plot;
    plot.add_bars(named_bars({"a"}, std::vector<double>{1.0}));
    CHECK(plot.x_names.get().size() == 1);
    plot.clear_spans();
    CHECK(plot.x_names.get().empty());
    plot.add_bar_rows(named_bars({"a"}, std::vector<double>{1.0}));
    CHECK(plot.wheel_scrolls_rows);
    plot.clear_spans();
    CHECK_FALSE(plot.wheel_scrolls_rows);
    CHECK(plot.lane_labels.get().empty());
}

TEST_CASE("a bar's own colour wins")
{
    PlotRig rig;
    PlotModel plot;
    const Color red = Color::rgba(200, 0, 0);
    std::vector<Bar> bars(2);
    bars[0] = {.start = 0.0, .end = 1.0, .value = 1.0, .color = red};
    bars[1] = {.start = 1.0, .end = 2.0, .value = 1.0};
    plot.add_bars(BarData{std::move(bars)});
    CHECK(bars_in(rig.draw(plot), red).size() == 1);
}

TEST_CASE("fit_middle keeps the start and the end")
{
    CHECK(fit_middle(nullptr, "abc", Width{100.f}, 10.f) == "abc");
    CHECK(fit_middle(nullptr, "abcdefghijkl", Width{43.f}, 10.f) == "ab…ijkl");   // 6 px a character
    CHECK(fit_middle(nullptr, "éééééééééééé", Width{43.f}, 10.f) == "éé…éééé");
    CHECK(fit_middle(nullptr, "abcdef", Width{10.f}, 10.f).empty());
}
