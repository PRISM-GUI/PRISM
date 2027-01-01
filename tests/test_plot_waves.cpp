#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::plot;

namespace {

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
    void click(PlotModel& plot, Point p, std::uint16_t mods = 0)
    {
        send(plot, MouseButton{p, buttons::left, true, mods});
        send(plot, MouseButton{p, buttons::left, false, mods});
    }
    Point at(PlotModel& plot, double time, int row) { return plot.mapping(bounds).to_pixel(time, -(row + 0.5)); }
};

std::vector<Rect> rects_of(const DrawList& dl, Color fill)
{
    std::vector<Rect> out;
    for (const auto& c : dl.commands)
        if (const auto* r = std::get_if<FilledRect>(&c); r && r->color == fill) out.push_back(r->rect);
    return out;
}

bool says(const DrawList& dl, std::string_view text)
{
    return std::ranges::any_of(dl.commands, [&](const auto& c) {
        const auto* t = std::get_if<TextCmd>(&c);
        return t && t->text == text;
    });
}

WaveData some_waves()
{
    return WaveData{{{"clk", {{0, 10, 20, 30, 40}, "01010"}},
                     {"data", {{0, 20, 30}, std::vector<std::string>{"xx", "A5", "zz"}}},
                     {"ready", {{10, 30}, "x1"}}},
                    100.0};
}

WaveData fast_clock(std::size_t changes)
{
    std::vector<double> times;
    std::string letters;
    for (std::size_t i = 0; i < changes; ++i) {
        times.push_back(static_cast<double>(i));
        letters.push_back(i % 2 ? '1' : '0');
    }
    return WaveData{{Wave{"clk", {std::move(times), std::move(letters)}}}};
}

std::vector<WaveRun> runs_of(const WaveData& d, std::size_t row, double from, double to, double pixel)
{
    std::vector<WaveRun> out;
    wave_runs(d, row, from, to, pixel, out);
    return out;
}

}   // namespace

TEST_CASE("waves: the value at a time, and the changes around it")
{
    const WaveData d = some_waves();
    CHECK(d.value_at(0, 10.0) == "1");
    CHECK(d.value_at(0, 19.9) == "1");
    CHECK(d.value_at(1, 99.0) == "zz");
    CHECK(d.value_at(2, 5.0) == "");
    CHECK(d.next_change(0, 10.0) == 20.0);
    CHECK(d.previous_change(0, 10.0) == 0.0);
    CHECK_FALSE(d.next_change(0, 40.0));
    CHECK_FALSE(d.previous_change(2, 10.0));
    CHECK(d.start() == 0.0);
    CHECK(d.end() == 100.0);
}

TEST_CASE("waves: changes that go back, repeat a value or are not finite are left out")
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const WaveData d{{{"a", {{0, 5, 3, nan, 8, 9}, "010100"}}}, 1.0};
    CHECK(std::ranges::equal(d.times(0), std::vector<double>{0, 5, 9}) == false);
    CHECK(std::ranges::equal(d.times(0), std::vector<double>{0, 5, 8}));
    CHECK(d.end() == 8.0);   // never before the last change
    CHECK(WaveData{}.size() == 0);
}

TEST_CASE("waves: what is known of a bus from its text")
{
    CHECK(bus_level("A5") == WaveLevel::Value);
    CHECK(bus_level("0x1F") == WaveLevel::Value);
    CHECK(bus_level("1x") == WaveLevel::Unknown);
    CHECK(bus_level("ZZ") == WaveLevel::Floating);
    CHECK(bus_level("INDEX") == WaveLevel::Value);
    CHECK(bus_level("-12") == WaveLevel::Value);
}

TEST_CASE("waves: runs are exact when there is room, and one block where there is none")
{
    const WaveData d = some_waves();
    const auto wide = runs_of(d, 0, 0.0, 100.0, 1.0);
    REQUIRE(wide.size() == 5);
    CHECK(wide[1].from == 10.0);
    CHECK(wide[1].to == 20.0);
    CHECK(wide[4].to == 100.0);

    const auto dense = runs_of(d, 0, 0.0, 100.0, 25.0);   // 50 units a column
    REQUIRE(dense.size() == 2);
    CHECK(dense[0].changes == 5);
    CHECK(dense[1].changes == 1);
    CHECK(d.value(0, dense[1].change) == "0");
}

TEST_CASE("waves: a short pulse in a long wait is still seen")
{
    const WaveData d{{{"irq", {{0, 5000, 5001}, "010"}}}, 10000.0};
    const auto runs = runs_of(d, 0, 0.0, 10000.0, 25.0);
    REQUIRE(runs.size() == 3);
    CHECK(runs[1].changes == 2);
    CHECK(runs[1].from == doctest::Approx(5000.0));
    CHECK(runs[2].to == 10000.0);
}

TEST_CASE("waves: a million changes cost what the pixels cost")
{
    const WaveData d = fast_clock(1'000'000);
    const auto started = std::chrono::steady_clock::now();
    std::size_t runs = 0;
    for (int i = 0; i < 100; ++i) runs = runs_of(d, 0, 0.0, 1e6, 1e6 / 1500.0).size();
    const auto took = std::chrono::steady_clock::now() - started;
    CHECK(runs <= 2);
    CHECK(took < std::chrono::seconds(1));   // 100 rows of 1500 pixels
}

TEST_CASE("waves: a bit is a line up or down, X a red box, a bus says its value")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves());
    const DrawList dl = rig.draw(plot);
    CHECK(says(dl, "clk"));
    CHECK(says(dl, "A5"));
    CHECK(says(dl, "xx"));
    CHECK_FALSE(says(dl, "zz"));   // a line half way up
    const auto wire = rects_of(dl, rig.theme.line_added);
    CHECK(std::ranges::count_if(wire, [](const Rect& r) { return r.extent.h.raw() < 2.f && r.extent.w.raw() > 5.f; }) == 6);
    CHECK(rects_of(dl, rig.theme.warning).size() == 1);
    CHECK(std::ranges::any_of(dl.commands, [&](const auto& c) {
        const auto* r = std::get_if<FilledRect>(&c);
        return r && r->color.r == rig.theme.error.r && r->color.a < 255;
    }));
}

TEST_CASE("waves: a click puts the first cursor on the change next to it, Shift the second")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves(), {.tick = 1e-9});
    std::vector<WaveHit> hits;
    plot.on_wave_click = [&](const WaveHit& h) { hits.push_back(h); };
    rig.click(plot, rig.at(plot, 20.6, 1));
    REQUIRE(plot.cursors.get().first);
    CHECK(*plot.cursors.get().first == 20.0);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].name == "data");
    CHECK(hits[0].value == "A5");
    CHECK(hits[0].time == 20.0);
    CHECK(hits[0].end == 30.0);
    CHECK(plot.picked_lane.get() == std::size_t{1});

    rig.click(plot, rig.at(plot, 70.3, 1), 0x1);   // left Shift; no change near: a whole time
    CHECK(plot.cursors.get().second == 70.0);
    const DrawList dl = rig.draw(plot);
    CHECK(says(dl, "20  Δ 50"));   // plain numbers without an x format
    plot.x_tick_format = [](double t) { return wave_time_text(t, 1e-9); };
    CHECK(says(rig.draw(plot), "20 ns  Δ 50 ns"));
}

TEST_CASE("waves: the values at the first cursor are beside the names, without moving the plot")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves());
    const auto before = plot.mapping(rig.bounds);
    plot.cursors.set({25.0, std::nullopt});
    CHECK(plot.mapping(rig.bounds) == before);
    CHECK(says(rig.draw(plot), "1") == false);   // clk is 0 there, ready is x
    CHECK(says(rig.draw(plot), "x"));
    plot.cursors.set({35.0, std::nullopt});
    CHECK(says(rig.draw(plot), "1"));
}

TEST_CASE("waves: Left and Right go from change to change of the row clicked, and the view follows")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves());
    rig.click(plot, rig.at(plot, 20.0, 0));
    rig.send(plot, KeyPress{keys::right, 0});
    CHECK(plot.cursors.get().first == 30.0);
    rig.send(plot, KeyPress{keys::left, 0});
    rig.send(plot, KeyPress{keys::left, 0});
    CHECK(plot.cursors.get().first == 10.0);
    plot.set_visible_x(0.0, 15.0);
    rig.send(plot, KeyPress{keys::right, 0});
    CHECK(plot.visible_x().min == doctest::Approx(12.5));
    CHECK(plot.visible_x().max == doctest::Approx(27.5));
}

TEST_CASE("plot: the x range on show is read and set")
{
    PlotModel plot;
    plot.add_series({0.0, 100.0}, {0.0, 1.0}, {});
    CHECK(plot.visible_x().min < 0.0);
    plot.set_visible_x(20.0, 30.0);
    CHECK(plot.visible_x().min == 20.0);
    CHECK(plot.visible_x().max == 30.0);
    plot.set_visible_x(5.0, 5.0);
    CHECK(plot.visible_x().min == 20.0);
    plot.fit_x();
    CHECK(plot.visible_x().max > 100.0);
}

TEST_CASE("waves: the wheel over the names scrolls the rows")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<Wave> many;
    for (int i = 0; i < 40; ++i) many.push_back({"s" + std::to_string(i), {{0, 1}, "01"}});
    plot.add_waves(WaveData{std::move(many)});
    CHECK(says(rig.draw(plot), "s0"));
    const auto shown = plot.visible_x();
    rig.send(plot, MouseScroll{Point{X{8}, Y{50}}, DX{0}, DY{-1}});
    CHECK_FALSE(says(rig.draw(plot), "s0"));
    CHECK(says(rig.draw(plot), "s5"));
    CHECK(plot.visible_x() == shown);
}

TEST_CASE("waves: a time in the unit that suits it")
{
    CHECK(wave_time_text(12500, 1e-12) == "12.5 ns");
    CHECK(wave_time_text(1000, 1e-9) == "1 µs");
    CHECK(wave_time_text(1001, 1e-9) == "1.001 µs");
    CHECK(wave_time_text(0, 1e-12) == "0 s");
    CHECK(wave_time_text(3, 1e-15) == "3 fs");
    CHECK(wave_time_text(0.25) == "250 ms");
}

TEST_CASE("waves: clearing them takes the row lit and the names back")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves());
    rig.click(plot, rig.at(plot, 20.0, 0));
    plot.clear_spans();
    CHECK_FALSE(plot.picked_lane.get());
    CHECK(plot.lane_labels.get().empty());
    rig.send(plot, KeyPress{keys::right, 0});   // nothing to step on
    rig.draw(plot);
}

TEST_CASE("waves: copies share their changes")
{
    const WaveChanges one{{0, 5}, std::vector<std::string>{"00", "11"}};
    const WaveData d{{{"a", one, WaveRadix::Hex, 2}, {"b", one, WaveRadix::Binary, 2}}};
    CHECK(d.times(0).data() == one.times().data());
    CHECK(d.value(0, 1).data() == d.value(1, 1).data());
    CHECK(d.text(0, 1) == "3");
    CHECK(d.text(1, 1) == "11");
    CHECK(WaveChanges{}.size() == 0);
}

TEST_CASE("wave values: the same bits in each radix")
{
    CHECK(wave_value_text("10100101", 8, WaveRadix::Hex) == "A5");
    CHECK(wave_value_text("10100101", 8, WaveRadix::Decimal) == "165");
    CHECK(wave_value_text("10100101", 8, WaveRadix::Signed) == "-91");
    CHECK(wave_value_text("10100101", 8, WaveRadix::Octal) == "245");
    CHECK(wave_value_text("0100100001101001", 16, WaveRadix::Ascii) == "Hi");
    CHECK(wave_value_text("101", 8, WaveRadix::Binary) == "00000101");
    CHECK(wave_value_text("101", 8, WaveRadix::Signed) == "5");      // the zeros a simulator leaves out
    CHECK(wave_value_text("10000000", 8, WaveRadix::Signed) == "-128");
    CHECK(wave_value_text("11111111", 8, WaveRadix::Signed) == "-1");
    CHECK(wave_value_text("1", 70, WaveRadix::Hex) == "000000000000000001");
    CHECK(wave_value_text(std::string(70, '1'), 70, WaveRadix::Decimal) == "1180591620717411303423");   // no integer holds it
    CHECK(wave_value_text("idle", 0, WaveRadix::Text) == "idle");
    CHECK(wave_value_text("", 8, WaveRadix::Hex) == "");
}

TEST_CASE("wave values: a bus too wide for a decimal that can be read is in hexadecimal")
{
    const std::string wide(256, '1'), wider(260, '1');
    CHECK(wave_value_text(wide, 256, WaveRadix::Decimal).size() == 78);
    CHECK(wave_value_text(wider, 260, WaveRadix::Decimal) == std::string(65, 'F'));
    CHECK(wave_value_text(wider, 260, WaveRadix::Signed) == std::string(65, 'F'));
    CHECK(wave_value_length(260, WaveRadix::Decimal) == 65);
}

TEST_CASE("wave values: unknown and floating bits are said")
{
    CHECK(wave_value_text("x", 8, WaveRadix::Hex) == "xx");
    CHECK(wave_value_text("z0001", 8, WaveRadix::Hex) == "z1");
    CHECK(wave_value_text("0000x001", 8, WaveRadix::Decimal) == "0x");
    CHECK(std::isnan(wave_value_number("0x", 2, WaveRadix::Hex)));
    CHECK(wave_value_number("11111110", 8, WaveRadix::Signed) == -2.0);
    CHECK(wave_value_number("11111110", 8, WaveRadix::Hex) == 254.0);
    CHECK(wave_value_number("-1.5", 0, WaveRadix::Text) == -1.5);
    CHECK(std::isnan(wave_value_number("idle", 0, WaveRadix::Text)));
}

namespace {
// A heading, a clock, a curve on three rows and a bus in decimal with a marked stretch.
WaveData dressed_waves()
{
    return WaveData{{{.name = "dut", .heading = true},
                     {.name = "clk", .changes = {{0, 10, 20}, std::string{"010"}}, .color = Color::rgba(1, 2, 3)},
                     {.name = "level", .changes = {{0, 10, 20}, std::vector<std::string>{"00", "11", "01"}},
                      .radix = WaveRadix::Decimal, .width = 2, .curve = true, .rows = 3},
                     {.name = "count", .changes = {{0, 50}, std::vector<std::string>{"1100", "1"}},
                      .radix = WaveRadix::Decimal, .width = 4, .marks = {{60, 70}, {20, 30}}}},
                    100.0};
}
}   // namespace

TEST_CASE("waves: a value is written in its row's radix, in its box, beside its name and in a hit")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(dressed_waves());
    CHECK(says(rig.draw(plot), "12"));
    plot.cursors.set({55.0, std::nullopt});
    CHECK(dressed_waves().value_at(3, 55.0) == "1");
    CHECK(says(rig.draw(plot), "1"));
}

TEST_CASE("waves: a curve goes from its least value to its greatest, over its rows")
{
    PlotRig rig;
    PlotModel plot;
    const WaveData d = dressed_waves();
    CHECK(d.row_count() == 6);
    CHECK(d.first_row(3) == 5);
    CHECK(d.height(2, 0) == 0.0);
    CHECK(d.height(2, 1) == 1.0);
    CHECK(d.height(2, 2) == doctest::Approx(1.0 / 3.0));
    plot.add_waves(d);
    const auto lines = rects_of(rig.draw(plot), rig.theme.accent);
    float top = 1e9f, bottom = 0.f;
    for (const Rect& r : lines) {
        if (r.origin.y >= rig.at(plot, 0, 5).y - DY{12}) continue;   // the bus below
        top = std::min(top, r.origin.y.raw());
        bottom = std::max(bottom, (r.origin.y + DY{r.extent.h.raw()}).raw());
    }
    CHECK(bottom - top == doctest::Approx(58.f).epsilon(0.05));   // three rows of 20 pixels, but for the gap
}

TEST_CASE("waves: a curve with more values than pixels keeps its shape")
{
    std::vector<double> times;
    std::vector<std::string> values;
    for (int i = 0; i < 10'000; ++i) times.push_back(i), values.push_back(std::to_string(i));   // a counter: one slope
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(WaveData{{{.name = "timer", .changes = {std::move(times), std::move(values)}, .curve = true, .rows = 3}}, 10'000.0});
    const auto columns = rects_of(rig.draw(plot), rig.theme.accent);
    REQUIRE(columns.size() > 100);
    const Rect &first = columns.front(), &last = columns.back();
    CHECK(first.origin.y - last.origin.y > DY{50.f});   // over its three rows, from the bottom on the left to the top on the right
    for (const Rect& r : columns) CHECK(r.extent.h < Height{12.f});   // a line that rises, no block
}

TEST_CASE("waves: the gap between two signals is the app's choice, and a signal keeps half of its row")
{
    PlotRig rig;
    const auto rows = [&](float gap, std::size_t i) {
        PlotModel plot;
        plot.add_waves(dressed_waves(), {.gap = gap});
        rig.draw(plot);
        return WaveKind{std::make_shared<WaveData>(dressed_waves()), {.gap = gap}}.rows_of(plot.mapping(rig.bounds), i);
    };
    CHECK((rows(2.f, 3).top - rows(2.f, 2).bottom).raw() == doctest::Approx(2.f));
    CHECK((rows(8.f, 3).top - rows(8.f, 2).bottom).raw() == doctest::Approx(8.f));
    CHECK((rows(0.f, 3).top - rows(0.f, 2).bottom).raw() == doctest::Approx(2.f));
    CHECK(rows(1000.f, 3).height().raw() == doctest::Approx(9.f));   // of 18
}

TEST_CASE("waves: a signal's own colour, and what is marked in red")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(dressed_waves());
    const DrawList dl = rig.draw(plot);
    CHECK_FALSE(rects_of(dl, Color::rgba(1, 2, 3)).empty());
    const Color mark = Color::rgba(rig.theme.error.r, rig.theme.error.g, rig.theme.error.b, 80);
    const auto marks = rects_of(dl, mark);
    REQUIRE(marks.size() == 2);
    CHECK(marks[0].origin.x < marks[1].origin.x);
}

TEST_CASE("waves: Up and Down light the row above and below, not a heading, and a curve once")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(dressed_waves());
    std::vector<std::size_t> seen;
    for (const auto key : {keys::down, keys::down, keys::down, keys::down, keys::up}) {
        rig.send(plot, KeyPress{key, 0});
        seen.push_back(*plot.picked_row());
    }
    CHECK(seen == std::vector<std::size_t>{1, 2, 3, 3, 2});
    CHECK(plot.picked_lanes() == std::pair<std::size_t, std::size_t>{2, 5});
}

TEST_CASE("waves: Down past the last row in sight scrolls to it")
{
    PlotRig rig;
    PlotModel plot;
    std::vector<Wave> many;
    for (int i = 0; i < 40; ++i) many.push_back({"s" + std::to_string(i), {{0, 1}, "01"}});
    plot.add_waves(WaveData{std::move(many)});
    for (int i = 0; i < 40; ++i) rig.send(plot, KeyPress{keys::down, 0});
    CHECK(says(rig.draw(plot), "s39"));
    CHECK_FALSE(says(rig.draw(plot), "s0"));
    for (int i = 0; i < 40; ++i) rig.send(plot, KeyPress{keys::up, 0});
    CHECK(says(rig.draw(plot), "s0"));
}

TEST_CASE("waves: a click on a name lights its row and says so, a drag of it asks for another place")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves());
    std::vector<std::size_t> clicked;
    std::vector<std::pair<std::size_t, std::size_t>> moved;
    const auto one = plot.row_name_clicked.connect([&](std::size_t i) { clicked.push_back(i); });
    const auto two = plot.row_moved.connect([&](std::size_t from, std::size_t to) { moved.emplace_back(from, to); });
    const auto name = [&](int row) { return Point{X{12}, rig.at(plot, 0.0, row).y}; };
    rig.click(plot, name(1));
    CHECK(clicked == std::vector<std::size_t>{1});
    CHECK(plot.picked_row() == std::size_t{1});
    CHECK_FALSE(plot.cursors.get().first);   // no time was pointed at

    const auto shown = plot.visible_x();
    const auto drag = [&](int from, int to) {
        rig.send(plot, MouseButton{name(from), buttons::left, true, 0});
        rig.send(plot, MouseMove{name(to) + Offset{DX{0}, DY{4}}});
        CHECK(plot.drop_row.get().has_value());
        rig.send(plot, MouseButton{name(to) + Offset{DX{0}, DY{4}}, buttons::left, false, 0});
        CHECK_FALSE(plot.drop_row.get().has_value());
    };
    drag(0, 2);
    drag(2, 0);
    drag(1, 0);   // let go below the first row's middle: where it was
    CHECK(moved == std::vector<std::pair<std::size_t, std::size_t>>{{0, 2}, {2, 1}});
    CHECK(clicked.size() == 1);
    CHECK(plot.visible_x() == shown);
}

TEST_CASE("waves: a right click lights the row, and leaves the zoom where a menu opens")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_waves(some_waves());
    plot.right_click_resets = false;
    plot.set_visible_x(10.0, 30.0);
    rig.send(plot, MouseButton{rig.at(plot, 20.0, 2), buttons::right, true, 0});
    CHECK(plot.picked_row() == std::size_t{2});
    CHECK(plot.visible_x().min == 10.0);
    plot.right_click_resets = true;
    rig.send(plot, MouseButton{rig.at(plot, 20.0, 2), buttons::right, true, 0});
    CHECK(plot.visible_x().max > 90.0);
}
