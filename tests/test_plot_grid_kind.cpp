#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <limits>
#include <optional>
#include <set>
#include <thread>
#include <vector>

using namespace prism;
using namespace prism::plot;

namespace {

constexpr float nan_v = std::numeric_limits<float>::quiet_NaN();

PlotMapping mapping(AxisRange x, AxisRange y, float w, float h, Point origin = Point{X{0.f}, Y{0.f}})
{
    return PlotMapping{AxisRange{x.min, x.max, false}, AxisRange{y.min, y.max, false},
                       Rect{origin, Size{Width{w}, Height{h}}}};
}

// rows x bins cells, cell (r, b) = r * 10 + b.
EvenGrid even(std::size_t rows, std::size_t bins, double x0 = 0.0, double dx = 1.0)
{
    EvenGrid g{.x0 = x0, .dx = dx, .row_count = rows, .bin_count = bins, .values = {}};
    for (std::size_t r = 0; r < rows; ++r)
        for (std::size_t b = 0; b < bins; ++b) g.values.push_back(float(r * 10 + b));
    return g;
}

std::vector<const ImageCmd*> images_of(const DrawList& dl)
{
    std::vector<const ImageCmd*> out;
    for (const auto& c : dl.commands)
        if (const auto* i = std::get_if<ImageCmd>(&c)) out.push_back(i);
    return out;
}

bool has_text(const DrawList& dl, std::string_view text)
{
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
    return false;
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
    template <typename P> DrawList draw(P& plot)
    {
        DrawList dl;
        plot.canvas(dl, bounds, node);
        return dl;
    }
    template <typename P> void send(P& plot, InputEvent ev) { plot.handle_canvas_input(ev, node, bounds); }
};

bool same_float(float a, float b) { return (std::isnan(a) && std::isnan(b)) || a == b; }

bool same_values(std::span<const float> a, std::span<const float> b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!same_float(a[i], b[i])) return false;
    return true;
}

// The texels a full resample gives over the cache's lattice, and their colours in its range.
struct Expected {
    std::vector<float> values;
    std::vector<std::uint32_t> rgba;
};

template <typename S>
Expected full_resample(const S& g, const GridDrawCache& c, const GridStyle& style)
{
    Expected e;
    e.values.assign(c.lattice.cols * c.lattice.rows, -1.f);
    resample(g, c.lattice.mapping(), style.orientation, style.reduce, e.values, Width{float(c.lattice.cols)},
             Height{float(c.lattice.rows)});
    e.rgba.assign(e.values.size(), 0u);
    const auto fresh = value_range(e.values, style.scale);
    const float slack = 0.1001f * (fresh.second - fresh.first);   // what a scrolling grid may keep
    CHECK(std::abs(c.range.first - fresh.first) <= slack);
    CHECK(std::abs(c.range.second - fresh.second) <= slack);
    colorize(e.values, style.scale, c.range, style.map, e.rgba);
    return e;
}

bool image_holds(const GridDrawCache& c)
{
    if (!c.image()) return false;
    const auto px = c.image()->pixels();
    return px.size() == c.rgba.size() * 4 && std::memcmp(px.data(), c.rgba.data(), px.size()) == 0;
}

// A live waterfall drawn the way a plot draws it: the view follows the newest `history` rows
// (the kind's own fit), `w` x `h` pixels. Cell (r, b) of the r-th row ever pushed is a pattern
// with holes, so a texel read from the wrong rows shows.
struct Waterfall {
    std::size_t bins;
    std::size_t history;
    GridStyle style;
    float w;
    float h;
    std::shared_ptr<LiveGrid> grid = std::make_shared<LiveGrid>(bins, history, 0.5, 100.0, 2.0);
    GridKind<LiveGrid> kind{grid, style};
    GridDrawCache cache{};
    std::size_t pushed = 0;

    void push(std::size_t n)
    {
        std::vector<float> row(bins);
        for (std::size_t i = 0; i < n; ++i, ++pushed) {
            for (std::size_t b = 0; b < bins; ++b)
                row[b] = (pushed * 7 + b) % 13 == 0 ? nan_v : float((pushed * 37 + b * 11) % 23);
            REQUIRE(grid->push(row, 1000.0 + 0.5 * double(pushed)));
        }
        grid->drain();
    }
    PlotMapping view() const
    {
        const auto f = kind.fit();
        REQUIRE(f);
        return mapping(f->x, f->y, w, h);
    }
    void draw(const PlotMapping& m) { DrawList dl; kind.draw(dl, m, Theme{}, cache); }
    void draw() { draw(view()); }
};

// After each push, the texels kept and shifted by the scroll path equal a full resample over the
// same lattice, and the image holds their colours.
void check_scroll_matches_full(Waterfall& wf, std::initializer_list<std::size_t> pushes, bool follow = true)
{
    const PlotMapping frozen = wf.view();
    std::size_t scrolled = 0, frames = 0;
    for (std::size_t n : pushes) {
        wf.push(n);
        wf.draw(follow ? wf.view() : frozen);
        ++frames;
        scrolled += wf.cache.scrolled ? 1 : 0;
        const Expected e = full_resample(*wf.grid, wf.cache, wf.style);
        INFO("after " << wf.pushed << " rows, scrolled " << wf.cache.scrolled);
        REQUIRE(same_values(wf.cache.values, e.values));
        REQUIRE(wf.cache.rgba == e.rgba);
        REQUIRE(image_holds(wf.cache));
    }
    CHECK(scrolled >= frames - 1);
}

}  // namespace

// ---- GraphKind plumbing (carried from Task 1) ----

namespace {
struct Stateless {   // names no Cache
    std::optional<BothAxisFit> fit() const { return std::nullopt; }
    void draw(DrawList& dl, const PlotMapping&, const Theme& t) const { dl.filled_rect(Rect{}, t.text); }
    std::optional<SpanHit> hit(const PlotMapping&, Point) const { return std::nullopt; }
    std::string describe(const KindHit&) const { return {}; }
};
}  // namespace

TEST_CASE("GraphKind: a kind without a Cache draws; an empty or foreign cache is replaced, not thrown on")
{
    GraphKind stateless{Stateless{}};
    KindCache cache = stateless.make_cache();
    DrawList dl;
    stateless.draw(dl, mapping({0, 1}, {0, 1}, 10, 10), Theme{}, cache);
    CHECK(dl.commands.size() == 1);

    GraphKind grid{GridKind<EvenGrid>{std::make_shared<const EvenGrid>(even(2, 2)), {}}};
    KindCache empty;
    KindCache foreign = 42;
    CHECK_NOTHROW(grid.draw(dl, mapping({0, 2}, {0, 2}, 10, 10), Theme{}, empty));
    CHECK_NOTHROW(grid.draw(dl, mapping({0, 2}, {0, 2}, 10, 10), Theme{}, foreign));
    CHECK(std::any_cast<GridDrawCache>(&foreign) != nullptr);
    CHECK_FALSE(grid.lanes());
    CHECK(stateless.lanes());
}

// ---- Fit ----

TEST_CASE("grid fit: x from the rows, y from the bins; swapped for FrequencyX")
{
    auto g = std::make_shared<const EvenGrid>(EvenGrid{.x0 = 10, .dx = 2, .y0 = -1, .dy = 0.5, .row_count = 4,
                                                       .bin_count = 6, .values = std::vector<float>(24, 1.f)});
    const auto t = GridKind<EvenGrid>{g, {}}.fit();
    REQUIRE(t);
    CHECK(t->x.min == 10.0);
    CHECK(t->x.max == 18.0);
    CHECK(t->y.min == -1.0);
    CHECK(t->y.max == 2.0);
    const auto f = GridKind<EvenGrid>{g, {.orientation = GridOrientation::FrequencyX}}.fit();
    REQUIRE(f);
    CHECK(f->x.min == -1.0);
    CHECK(f->y.max == 18.0);
    CHECK_FALSE(GridKind<EvenGrid>{std::make_shared<const EvenGrid>(), {}}.fit());
}

TEST_CASE("live grid fit follows the newest history rows, even before the ring is full")
{
    auto live = std::make_shared<LiveGrid>(3, 10, 0.5);
    const std::vector<float> row{1, 2, 3};
    for (int i = 0; i < 4; ++i) live->push(row, 100.0 + 0.5 * i);
    live->drain();
    const auto f = GridKind<LiveGrid>{live, {}}.fit();
    REQUIRE(f);
    CHECK(f->x.max == doctest::Approx(102.0));
    CHECK(f->x.min == doctest::Approx(97.0));   // 10 rows of 0.5 back from the newest end
}

TEST_CASE("PlotModel with a grid: a numeric y axis, y zoom free, the view on the grid")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_grid(even(4, 3), {.color_bar = false});
    CHECK_FALSE(plot.lane_axis(nullptr).has_value());
    CHECK_FALSE(plot.locks_y(false));
    const auto map = plot.mapping(rig.bounds);
    CHECK(map.x_range.min == 0.0);
    CHECK(map.x_range.max == 4.0);
    CHECK(map.y_range.max == 3.0);
}

// ---- Draw ----

TEST_CASE("a grid draws exactly one image, covering the plot area, inside the plot's clip")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_grid(even(4, 3));
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    const DrawList dl = rig.draw(plot);
    const auto imgs = images_of(dl);
    REQUIRE(imgs.size() == 2);   // the grid, then the colour bar's gradient
    const Rect r = imgs[0]->rect;
    CHECK(r.origin.x.raw() == doctest::Approx(map.left().raw()));
    CHECK(r.origin.y.raw() == doctest::Approx(map.top().raw()));
    CHECK(r.extent.w.raw() >= map.plot_area.extent.w.raw());
    CHECK(r.extent.w.raw() <= map.plot_area.extent.w.raw() + 2.f);
    CHECK(r.extent.h.raw() >= map.plot_area.extent.h.raw());
    CHECK(imgs[0]->image->width() == int(r.extent.w.raw()));   // one texel per pixel
    CHECK(imgs[1]->rect.origin.x > map.right());
}

TEST_CASE("NaN cells are transparent, not the low end of the map; an empty grid draws nothing")
{
    EvenGrid g = even(2, 1);
    g.values[0] = nan_v;
    GridKind<EvenGrid> kind{std::make_shared<const EvenGrid>(g), {}};
    GridDrawCache cache;
    DrawList dl;
    kind.draw(dl, mapping({0, 2}, {0, 1}, 20, 10), Theme{}, cache);
    REQUIRE(cache.image());
    const auto px = cache.image()->pixels();
    const std::size_t cols = cache.lattice.cols;
    CHECK(px[(5 * cols + 2) * 4 + 3] == 0);     // in row 0's half
    CHECK(px[(5 * cols + 15) * 4 + 3] == 255);  // in row 1's half

    GridKind<EvenGrid> none{std::make_shared<const EvenGrid>(), {}};
    GridDrawCache empty_cache;
    DrawList empty_dl;
    none.draw(empty_dl, mapping({0, 1}, {0, 1}, 20, 10), Theme{}, empty_cache);
    CHECK(images_of(empty_dl).empty());
}

TEST_CASE("bad values and extreme zoom: no crash, no division by zero")
{
    for (const PlotMapping& m : {mapping({0, 1e-9}, {0, 1}, 200, 100),          // one cell far wider than the plot
                                 mapping({-1e300, 1e300}, {0, 1}, 200, 100),    // huge range
                                 mapping({0, 0}, {0, 1}, 200, 100),             // zero-width range
                                 mapping({0, 1}, {0, 1}, 0.5f, 100)}) {         // under a pixel wide
        GridKind<EvenGrid> kind{std::make_shared<const EvenGrid>(even(3, 2)), {}};
        GridDrawCache cache;
        DrawList dl;
        CHECK_NOTHROW(kind.draw(dl, m, Theme{}, cache));
        CHECK_NOTHROW(kind.hit(m, Point{X{50}, Y{50}}));
    }
    EvenGrid flat{.row_count = 1, .bin_count = 1, .values = {3.f}};
    GridKind<EvenGrid> one{std::make_shared<const EvenGrid>(flat), {}};
    GridDrawCache cache;
    DrawList dl;
    one.draw(dl, mapping({0, 1}, {0, 1}, 20, 10), Theme{}, cache);
    CHECK(cache.range.first == cache.range.second);   // all cells equal: the middle colour, no NaN
    CHECK(cache.image()->pixels()[3] == 255);
}

TEST_CASE("a steady plot reuses its image: 100 unchanged frames allocate none")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_grid(even(50, 20));
    rig.draw(plot);
    const auto first = images_of(rig.draw(plot)).front()->image;
    for (int i = 0; i < 100; ++i) CHECK(images_of(rig.draw(plot)).front()->image == first);
}

TEST_CASE("a live grid rewrites its image in place for each frame that brings rows")
{
    Waterfall wf{.bins = 8, .history = 100, .style = {}, .w = 100, .h = 40};
    wf.push(50);
    wf.draw();
    const std::size_t before = wf.cache.images_made;
    const std::uint64_t v0 = wf.cache.image()->version();
    for (int i = 0; i < 20; ++i) {
        wf.push(1);
        wf.draw();
        wf.draw();   // no new row: nothing written
    }
    CHECK(wf.cache.images_made == before);
    CHECK(wf.cache.image()->version() - v0 == 20);
}

// ---- The scroll fast path ----

TEST_CASE("scroll path, TimeX, whole-pixel shifts: texels equal a full rebuild of the plot's own lattice")
{
    Waterfall wf{.bins = 16, .history = 120, .style = {}, .w = 120, .h = 30};   // a row is one pixel
    wf.push(150);
    wf.draw();
    check_scroll_matches_full(wf, {1, 1, 3, 7, 1, 2, 30, 1});

    GridDrawCache fresh;   // a cold cache draws the same image
    DrawList dl;
    wf.kind.draw(dl, wf.view(), Theme{}, fresh);
    CHECK(same_values(fresh.values, wf.cache.values));
    CHECK(fresh.rgba == wf.cache.rgba);
    CHECK(fresh.image_at.x.raw() == doctest::Approx(wf.cache.image_at.x.raw()).epsilon(1e-3));
}

TEST_CASE("scroll path, TimeX, fractional shifts: the lattice stays, the image is drawn offset by the fraction")
{
    Waterfall wf{.bins = 9, .history = 100, .style = {.reduce = Reduce::Mean}, .w = 170, .h = 23};   // 1.7 px a row
    wf.push(30);
    wf.draw();
    check_scroll_matches_full(wf, {1, 2, 1, 5, 1, 1, 3, 11, 1, 99, 1});
    CHECK(wf.cache.image_at.x.raw() <= 1e-3f);
    CHECK(wf.cache.image_at.x.raw() > -1.f);
}

TEST_CASE("scroll path, FrequencyX waterfall: new rows on top, rows of 0.85 px")
{
    Waterfall wf{.bins = 40, .history = 200, .style = {.orientation = GridOrientation::FrequencyX}, .w = 60,
                 .h = 170};
    wf.push(250);   // the ring has wrapped
    wf.draw();
    check_scroll_matches_full(wf, {1, 1, 2, 4, 1, 13, 1});
    CHECK(wf.cache.image_at.y.raw() <= 1e-3f);
}

TEST_CASE("scroll path while the view is frozen (panned): the ring wraps under it, still a full rebuild's pixels")
{
    Waterfall wf{.bins = 6, .history = 40, .style = {}, .w = 80, .h = 20};
    wf.push(40);
    wf.draw();
    check_scroll_matches_full(wf, {3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3}, false);
}

TEST_CASE("scroll path reads only the new strip; a resize or zoom rebuilds")
{
    Waterfall wf{.bins = 64, .history = 200, .style = {}, .w = 200, .h = 64};
    wf.push(200);
    wf.draw();
    const std::size_t full_cost = wf.cache.cells_read;
    wf.push(1);
    wf.draw();
    CHECK(wf.cache.scrolled);
    CHECK(wf.cache.cells_read * 20 < full_cost);

    wf.push(1);
    wf.draw(mapping(wf.view().x_range, wf.view().y_range, 150, 64));   // resized mid-stream
    CHECK_FALSE(wf.cache.scrolled);
    const Expected e = full_resample(*wf.grid, wf.cache, wf.style);
    CHECK(same_values(wf.cache.values, e.values));
}

TEST_CASE("rows pushed from another thread while the plot draws and drains")
{
    Waterfall wf{.bins = 32, .history = 64, .style = {}, .w = 64, .h = 32};
    std::atomic<bool> stop{false};
    std::thread producer([&] {
        std::vector<float> row(32, 1.f);
        double x = 0.0;
        while (!stop.load()) wf.grid->push(row, x += 0.5);
    });
    for (int i = 0; i < 200 || (wf.grid->rows() == 0 && i < 10'000'000); ++i) {
        wf.grid->drain();
        if (wf.grid->rows() > 0) wf.draw();
    }
    stop = true;
    producer.join();
    CHECK(wf.grid->rows() > 0);
}

TEST_CASE("scroll path at 2-3 rows per pixel: texels stay equal to a full resample while the history fills and scrolls")
{
    for (auto o : {GridOrientation::TimeX, GridOrientation::FrequencyX}) {
        for (Reduce r : {Reduce::Max, Reduce::Mean}) {
            CAPTURE(int(o));
            CAPTURE(int(r));
            // 240 rows of 0.5 over 100 px: 2.4 rows per screen pixel along the scroll axis
            // (the SDR regime: 600 rows in ~270 px). 200 frames of 1-5 rows: the 240-row
            // history fills around frame 90, then the ring drops old rows while scrolling
            // for 100+ more frames.
            Waterfall wf{.bins = 24, .history = 240, .style = {.reduce = r, .orientation = o},
                         .w = o == GridOrientation::TimeX ? 100.f : 60.f,
                         .h = o == GridOrientation::TimeX ? 60.f : 100.f};
            const std::size_t batches[] = {1, 2, 3, 5};
            std::size_t pushed = 0, frames = 0, scrolled = 0;
            for (std::size_t f = 0; f < 200; ++f) {
                for (std::size_t i = 0; i < batches[f % 4]; ++i, ++pushed) {
                    std::vector<float> row(wf.bins);
                    for (std::size_t b = 0; b < wf.bins; ++b) row[b] = float((pushed * 37 + b * 11) % 23);
                    if (pushed % 7 == 0) {
                        row[3] = 1000.f;
                        row[5] = 1000.f;   // a one-row burst in a few bins
                    }
                    REQUIRE(wf.grid->push(row, 1000.0 + 0.5 * double(pushed)));
                }
                wf.grid->drain();
                wf.draw();
                ++frames;
                scrolled += wf.cache.scrolled ? 1 : 0;
                wf.pushed = pushed;
                const Expected e = full_resample(*wf.grid, wf.cache, wf.style);
                const double tol = r == Reduce::Max ? 0.0 : 1e-5;
                std::optional<std::size_t> bad;
                for (std::size_t t = 0; t < wf.cache.values.size(); ++t) {
                    const bool same_v = (std::isnan(wf.cache.values[t]) && std::isnan(e.values[t]))
                                        || std::abs(double(wf.cache.values[t]) - double(e.values[t])) <= tol;
                    if (!same_v) {
                        bad = t;
                        break;
                    }
                }
                CHECK_MESSAGE(!bad.has_value(),
                              "frame " << f << " texel " << bad.value_or(0) << ": scroll "
                                       << wf.cache.values[bad.value_or(0)] << " full "
                                       << e.values[bad.value_or(0)]);
                CHECK(wf.cache.rgba == e.rgba);
                CHECK(image_holds(wf.cache));
            }
            CHECK(scrolled >= frames - 1);
        }
    }
}

TEST_CASE("scroll path with uneven row spacing: texels stay equal to a full resample while the history fills and scrolls")
{
    for (auto o : {GridOrientation::TimeX, GridOrientation::FrequencyX}) {
        for (Reduce r : {Reduce::Max, Reduce::Mean}) {
            CAPTURE(int(o));
            CAPTURE(int(r));
            // 240 rows over 100 px: 2.4 rows per screen pixel along the scroll axis. Rows
            // arrive at uneven wall-clock times: gaps between 0.35 x dx and 1.35 x dx, so row
            // extents clamp (gap < dx) and gap (gap > dx) both happen, like a producer that
            // sleeps 16 ms against a nominal 16.667 ms step. 260 frames: the 240-row history
            // fills around frame 145, then the ring scrolls with old rows dropped for 100+
            // more frames.
            Waterfall wf{.bins = 24, .history = 240, .style = {.reduce = r, .orientation = o},
                         .w = o == GridOrientation::TimeX ? 100.f : 60.f,
                         .h = o == GridOrientation::TimeX ? 60.f : 100.f};
            const std::size_t batches[] = {3, 1, 2, 3, 0, 1};
            std::size_t pushed = 0, frames = 0, scrolled = 0;
            double x = 1000.0;
            for (std::size_t f = 0; f < 260; ++f) {
                for (std::size_t i = 0; i < batches[f % 6]; ++i, ++pushed) {
                    x += 0.5 * (1.0 + 0.35 * std::sin(double(pushed) * 1.7) * std::sin(double(pushed) * 0.31));
                    std::vector<float> row(wf.bins);
                    for (std::size_t b = 0; b < wf.bins; ++b) row[b] = float((pushed * 37 + b * 11) % 23);
                    if (pushed % 7 == 0) {
                        row[3] = 1000.f;
                        row[5] = 1000.f;   // a one-row burst in a few bins
                    }
                    REQUIRE(wf.grid->push(row, x));
                }
                wf.grid->drain();
                wf.draw();
                ++frames;
                scrolled += wf.cache.scrolled ? 1 : 0;
                wf.pushed = pushed;
                const Expected e = full_resample(*wf.grid, wf.cache, wf.style);
                const double tol = r == Reduce::Max ? 0.0 : 1e-5;
                std::optional<std::size_t> bad;
                for (std::size_t t = 0; t < wf.cache.values.size(); ++t) {
                    const bool same_v = (std::isnan(wf.cache.values[t]) && std::isnan(e.values[t]))
                                        || std::abs(double(wf.cache.values[t]) - double(e.values[t])) <= tol;
                    if (!same_v) {
                        bad = t;
                        break;
                    }
                }
                CHECK_MESSAGE(!bad.has_value(),
                              "frame " << f << " texel " << bad.value_or(0) << ": scroll "
                                       << wf.cache.values[bad.value_or(0)] << " full "
                                                                                << e.values[bad.value_or(0)]);
                CHECK(wf.cache.rgba == e.rgba);
                CHECK(image_holds(wf.cache));
            }
            CHECK(scrolled >= frames - 1);
        }
    }
}

// ---- Hover ----

TEST_CASE("hover over a grid cell sets hovered_cell and shows x — y: value")
{
    PlotRig rig;
    PlotModel plot;
    const std::size_t slot = plot.add_grid(even(4, 3), {.scale = {.kind = ValueScale::Log}});
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    rig.send(plot, MouseMove{map.to_pixel(2.5, 1.5)});   // row 2, bin 1: value 21
    const auto& h = plot.hovered_cell.get();
    REQUIRE(h.has_value());
    CHECK(h->kind == slot);
    CHECK(h->row == 2);
    CHECK(h->bin == 1);
    CHECK(h->value == 21.0);
    CHECK_FALSE(plot.hovered.get().has_value());
    CHECK(has_text(rig.draw(plot), fmt::format("2.5 — 1.5: {:.3g} dB", 10.0 * std::log10(21.0))));

    plot.x_tick_format = [](double v) { return fmt::format("t={}", v); };
    CHECK(has_text(rig.draw(plot), fmt::format("t=2.5 — 1.5: {:.3g} dB", 10.0 * std::log10(21.0))));
}

TEST_CASE("log10 colours: the colour bar and the tooltip write powers of ten, and an axis of powers its energies")
{
    PlotRig rig;
    PlotModel plot;
    EvenGrid grid = even(4, 3);
    for (std::size_t i = 0; i < grid.values.size(); ++i) grid.values[i] = std::pow(10.f, static_cast<float>(i % 6));
    plot.add_grid(std::move(grid), {.scale = {.kind = ValueScale::Log10}});
    plot.y_log10 = true;
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    rig.send(plot, MouseMove{map.to_pixel(0.5, 1.5)});
    const auto drawn = rig.draw(plot);
    CHECK(has_text(drawn, "10⁵"));
    CHECK(has_text(drawn, "0.5 — 31.62: 10¹"));
}

TEST_CASE("a grid on an epoch axis, drawn at a non-zero canvas origin: no blank columns, hover on the right row")
{
    PlotRig rig;
    rig.bounds = Rect{Point{X{37}, Y{23}}, Size{Width{400}, Height{300}}};
    rig.node.canvas_bounds = rig.bounds;
    PlotModel plot;
    plot.add_grid(even(1000, 4, 1.7e9, 0.001), {.color_bar = false});   // 1 ms rows over one second
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    const DrawList dl = rig.draw(plot);
    const auto imgs = images_of(dl);
    REQUIRE(imgs.size() == 1);
    CHECK(imgs[0]->rect.origin.x.raw() == doctest::Approx(map.left().raw()));
    const auto& img = *imgs[0]->image;
    const auto px = img.pixels();
    const int inside = int(map.plot_area.extent.w.raw());
    int blank = 0;
    for (int y = 0; y < int(map.plot_area.extent.h.raw()); ++y)
        for (int x = 0; x < inside; ++x) blank += px[std::size_t(y * img.width() + x) * 4 + 3] == 0 ? 1 : 0;
    CHECK(blank == 0);

    const Point at = map.to_pixel(1.7e9 + 0.5105, 2.5);
    rig.send(plot, MouseMove{at});
    REQUIRE(plot.hovered_cell.get().has_value());
    CHECK(std::abs(long(plot.hovered_cell.get()->row) - 510) <= 2);
    CHECK(plot.hovered_cell.get()->bin == 2);
}

// ---- Colour bar and margins ----

TEST_CASE("the colour bar takes the right margin: the plot area shrinks by its width; none, the plain margin")
{
    PlotRig rig;
    PlotModel bar, plain, lines;
    bar.add_grid(even(4, 3));
    plain.add_grid(even(4, 3), {.color_bar = false});
    lines.add_series(XYData{{0.0, 4.0}, {0.0, 3.0}}, SeriesStyle{});
    const TextMeasurer* m = rig.theme.measurer;
    const auto mb = bar.mapping(rig.bounds, m), mp = plain.mapping(rig.bounds, m), ml = lines.mapping(rig.bounds, m);
    CHECK(bar.right_margin(m).raw() > margin_right.raw());
    CHECK((rig.bounds.extent.w.raw() - mb.right().raw()) == doctest::Approx(bar.right_margin(m).raw()));
    CHECK((rig.bounds.extent.w.raw() - mp.right().raw()) == doctest::Approx(margin_right.raw()));
    CHECK((rig.bounds.extent.w.raw() - ml.right().raw()) == doctest::Approx(margin_right.raw()));
    const DrawList dl = rig.draw(bar);
    CHECK(has_text(dl, "0"));    // value ticks: cells run 0 .. 32
    CHECK(has_text(dl, "30"));
}

TEST_CASE("PlotGroup: a grid panel with a colour bar under a line panel; both share left and right edges")
{
    PlotRig rig;
    PlotGroup group;
    auto& signal = group.add_plot("signal");
    signal.add_series(XYData{{0.0, 4.0}, {0.0, 123456.0}}, SeriesStyle{});
    auto& grid = group.add_plot("bins");
    grid.add_grid(even(4, 3));
    const TextMeasurer* m = rig.theme.measurer;
    const auto ms = signal.mapping(rig.bounds, m), mg = grid.mapping(rig.bounds, m);
    CHECK(ms.plot_area.origin.x == mg.plot_area.origin.x);
    CHECK(ms.right() == mg.right());
    CHECK((rig.bounds.extent.w.raw() - mg.right().raw()) == doctest::Approx(grid.right_margin(m).raw()));
    CHECK(ms.x_range == mg.x_range);

    // Shared x zoom from the grid panel moves both.
    rig.send(grid, MouseScroll{mg.plot_area.center(), DX{0}, DY{2}});
    CHECK(group.x_view.get().scale_x > 1.0);
    CHECK(signal.mapping(rig.bounds, m).x_range == grid.mapping(rig.bounds, m).x_range);

    // The panels draw what their mappings say.
    auto background = [&](PlotPanel& p) {
        DrawList dl;
        p.canvas(dl, rig.bounds, rig.node);
        for (const auto& c : dl.commands)
            if (const auto* r = std::get_if<FilledRect>(&c)) return r->rect;
        return Rect{};
    };
    CHECK(background(signal).origin.x == background(grid).origin.x);
    CHECK(background(signal).extent.w == background(grid).extent.w);
}

TEST_CASE("PlotGroup without colour bars keeps the plain right margin")
{
    PlotRig rig;
    PlotGroup group;
    auto& a = group.add_plot("a");
    a.add_series(XYData{{0.0, 4.0}, {0.0, 1.0}}, SeriesStyle{});
    auto& b = group.add_plot("b");
    b.add_grid(even(4, 3), {.color_bar = false});
    const auto ma = a.mapping(rig.bounds, rig.theme.measurer);
    CHECK((rig.bounds.extent.w.raw() - ma.right().raw()) == doctest::Approx(margin_right.raw()));
}

TEST_CASE("a live grid in a plot: follows new rows while x auto-fits, a pan stops it, a reset resumes")
{
    PlotRig rig;
    PlotModel plot;
    auto live = std::make_shared<LiveGrid>(4, 20, 1.0);
    plot.add_grid(live);
    const std::vector<float> row{1, 2, 3, 4};
    double x = 0.0;
    auto push = [&](int n) {
        for (int i = 0; i < n; ++i) live->push(row, x++);
        live->drain();
        plot.notify();
    };
    push(30);
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(30.0));
    push(5);
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(35.0));

    const auto map = plot.mapping(rig.bounds);
    rig.send(plot, MouseButton{map.plot_area.center(), buttons::left, true});
    rig.send(plot, MouseMove{map.plot_area.center() + Offset{DX{40}, DY{0}}});
    rig.send(plot, MouseButton{map.plot_area.center() + Offset{DX{40}, DY{0}}, buttons::left, false});
    const double panned = plot.mapping(rig.bounds).x_range.max;
    push(5);
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(panned));

    rig.send(plot, KeyPress{keys::m, 0});
    CHECK(plot.mapping(rig.bounds).x_range.max == doctest::Approx(40.0));
}

// ---- Fix round 1 ----

TEST_CASE("a live plot rewrites its images in place: no new image in steady state, even while the last frame is held")
{
    PlotRig rig;
    PlotModel plot;
    auto live = std::make_shared<LiveGrid>(16, 100, 1.0);
    plot.add_grid(live);
    std::vector<float> row(16);
    double x = 0.0;
    std::vector<const Image*> seen;
    std::vector<std::uint64_t> ids;
    DrawList held;   // the previous frame, as a snapshot or the render thread holds it
    for (int frame = 0; frame < 100; ++frame) {
        for (std::size_t b = 0; b < row.size(); ++b) row[b] = float((frame * 3 + int(b)) % 7);
        live->push(row, x++);
        live->drain();
        plot.notify();
        DrawList dl = rig.draw(plot);
        const auto imgs = images_of(dl);
        REQUIRE(!imgs.empty());
        const Image* img = imgs.front()->image.get();
        if (std::find(seen.begin(), seen.end(), img) == seen.end()) seen.push_back(img);
        held = std::move(dl);
    }
    CHECK(seen.size() <= 2);   // two buffers take turns
}

TEST_CASE("a rewritten grid image names the rows it changed, and holds the new texels")
{
    Waterfall wf{.bins = 8, .history = 40, .style = {.orientation = GridOrientation::FrequencyX}, .w = 30, .h = 40};
    wf.push(40);
    wf.draw();
    const Image* first = wf.cache.image().get();   // a raw pointer: a shared copy would block the rewrite
    const auto v0 = first->version();
    wf.push(1);
    wf.draw();
    REQUIRE(wf.cache.image().get() == first);   // nothing else held it: rewritten in place
    CHECK(first->version() > v0);
    CHECK(image_holds(wf.cache));
    const auto [a, b] = first->dirty_rows();
    CHECK(a == 0);
    CHECK(b == int(wf.cache.lattice.rows));   // the rows moved down: all of them changed
    CHECK(wf.cache.images_made == 1);
}

TEST_CASE("set_grid_style keeps the slot and the draw order, and redraws with the new style")
{
    PlotRig rig;
    PlotModel plot;
    const std::size_t grid = plot.add_grid(even(4, 3), {.map = ColorMap::Grey, .color_bar = false});
    const auto pixels = [&] {
        const auto img = images_of(rig.draw(plot)).front()->image;
        return std::vector<std::uint8_t>(img->pixels().begin(), img->pixels().end());
    };
    const auto grey = pixels();
    CHECK(plot.set_grid_style(grid, {.map = ColorMap::Magma, .color_bar = false}));
    CHECK(pixels() != grey);

    const std::size_t spans = plot.add_spans(std::vector<Span>{{0.0, 1.0, 0, "s"}});
    CHECK(plot.set_grid_style(grid, {}));
    CHECK_FALSE(plot.set_grid_style(spans, {}));   // not a grid
    CHECK_FALSE(plot.set_grid_style(9, {}));
    REQUIRE(plot.spans_count() == 2);
    CHECK_FALSE(plot.kinds()[grid].lanes());   // the grid kept its slot, the spans theirs
    CHECK(plot.kinds()[spans].lanes());
}

TEST_CASE("hover near a cell edge reads the right cell with the colour bar's room, in a plot and a group panel")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_grid(even(4, 3));
    rig.send(plot, MouseMove{plot.mapping(rig.bounds, rig.theme.measurer).to_pixel(3.05, 0.5)});
    REQUIRE(plot.hovered_cell.get().has_value());
    CHECK(plot.hovered_cell.get()->row == 3);

    PlotGroup group;
    auto& top = group.add_plot("a");
    top.add_series(XYData{{0.0, 4.0}, {0.0, 1.0}}, SeriesStyle{});
    auto& panel = group.add_plot("b");
    panel.add_grid(even(4, 3));
    group.x_range.set(AxisRange{0.0, 4.0, false});
    rig.send(panel, MouseMove{panel.mapping(rig.bounds, rig.theme.measurer).to_pixel(2.95, 0.5)});
    REQUIRE(panel.hovered_cell.get().has_value());
    CHECK(panel.hovered_cell.get()->row == 2);
}

TEST_CASE("hover on a FrequencyX grid swaps rows and bins; a NaN cell gives no hit")
{
    PlotRig rig;
    PlotModel plot;
    EvenGrid g = even(4, 3);
    g.values[1 * 3 + 2] = nan_v;   // row 1, bin 2
    plot.add_grid(g, {.orientation = GridOrientation::FrequencyX});
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    rig.send(plot, MouseMove{map.to_pixel(0.5, 2.5)});   // x = bin 0, y = row 2
    REQUIRE(plot.hovered_cell.get().has_value());
    CHECK(plot.hovered_cell.get()->row == 2);
    CHECK(plot.hovered_cell.get()->bin == 0);
    CHECK(plot.hovered_cell.get()->value == 20.0);
    rig.send(plot, MouseMove{map.to_pixel(2.5, 1.5)});
    CHECK_FALSE(plot.hovered_cell.get().has_value());
}

TEST_CASE("a large cell's tooltip sits by the pointer, and the crosshair drops its label meanwhile")
{
    PlotRig rig;
    PlotModel plot;
    plot.add_grid(EvenGrid{.row_count = 1, .bin_count = 1, .values = {5.f}}, {.color_bar = false});
    const auto map = plot.mapping(rig.bounds, rig.theme.measurer);
    const Point at = map.to_pixel(0.3, 0.3);   // the cell covers the whole plot
    rig.send(plot, MouseMove{at});
    REQUIRE(plot.hovered_cell.get().has_value());
    const DrawList dl = rig.draw(plot);
    const TextCmd* tip = nullptr;
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<TextCmd>(&c); t && t->text.find(": 5") != std::string::npos) tip = t;
    REQUIRE(tip);
    CHECK(std::abs((tip->origin.y - at.y).raw()) < 40.f);
    CHECK(std::abs((tip->origin.x - at.x).raw()) < 40.f);
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<TextCmd>(&c)) CHECK(t->text.front() != '(');   // no "(x, y)" label
}

TEST_CASE("a shared grid the app changes redraws: an EvenGrid with its version bumped, a Grid replaced")
{
    const auto m = mapping({0, 2}, {0, 1}, 20, 10);
    auto even_grid = std::make_shared<EvenGrid>(even(2, 1));
    GridKind<EvenGrid> even_kind{even_grid, {}};
    GridDrawCache even_cache;
    DrawList dl;
    even_kind.draw(dl, m, Theme{}, even_cache);
    even_grid->values = {100.f, 200.f};
    ++even_grid->version;
    even_kind.draw(dl, m, Theme{}, even_cache);
    CHECK(even_cache.range.second == 200.f);

    auto grid = std::make_shared<Grid>(std::vector<double>{0.0, 1.0}, std::vector<double>{0.0, 1.0},
                                       std::vector<float>{1.f, 2.f});
    GridKind<Grid> kind{grid, {}};
    GridDrawCache cache;
    kind.draw(dl, m, Theme{}, cache);
    CHECK(cache.range.second == 2.f);
    *grid = Grid{{0.0, 1.0}, {0.0, 1.0}, {10.f, 30.f}};   // a Grid is immutable: the app replaces it
    kind.draw(dl, m, Theme{}, cache);
    CHECK(cache.range.second == 30.f);
}

namespace {
struct CountingMeasurer : TextMeasurer {
    mutable std::size_t probes = 0;   // colour bar probe labels measured
    float width(std::string_view s, float size, FontStyle) const override
    {
        if (s.find("888") != std::string_view::npos) ++probes;
        return 0.6f * size * float(s.size());
    }
};
}  // namespace

TEST_CASE("the colour bar's room is measured once, not on every draw and event of every panel")
{
    PlotRig rig;
    CountingMeasurer m;
    rig.theme.measurer = &m;
    PlotGroup group;
    std::vector<PlotPanel*> panels;
    for (int i = 0; i < 3; ++i) {
        panels.push_back(&group.add_plot("p"));
        panels.back()->add_grid(even(4, 3));
    }
    for (auto* p : panels) rig.draw(*p);
    const std::size_t first = m.probes;
    CHECK(first > 0);
    for (int frame = 0; frame < 5; ++frame)
        for (auto* p : panels) {
            rig.draw(*p);
            rig.send(*p, MouseMove{Point{X{100}, Y{100}}});
        }
    CHECK(m.probes == first);
    panels[1]->set_grid_style(0, {.value_format = [](double v) { return fmt::format("{:.0f} 888", v); }});
    rig.draw(*panels[0]);
    CHECK(m.probes > first);   // a new style is measured again
}

TEST_CASE("two images taking turns each catch up on the rows changed while the other was shown")
{
    for (auto o : {GridOrientation::FrequencyX, GridOrientation::TimeX}) {
        CAPTURE(int(o));
        Waterfall wf{.bins = 8, .history = 60, .style = {.orientation = o}, .w = 40, .h = 50};
        wf.push(20);
        // Panned to a view that reaches past the newest row: each new row lands in view and
        // changes a strip, and nothing scrolls.
        const AxisRange time{1005.0, 1020.0, false}, bins{100.0, 116.0, false};   // the oldest row off view
        const PlotMapping frozen = o == GridOrientation::TimeX ? mapping(time, bins, 40, 50) : mapping(bins, time, 40, 50);
        DrawList held;                         // the frame before, as a snapshot holds it
        std::vector<const Image*> seen;
        for (int frame = 0; frame < 12; ++frame) {
            if (frame == 6) {   // an outlier widens the value range: every texel is recoloured once
                REQUIRE(wf.grid->push(std::vector<float>(wf.bins, 500.f), 1000.0 + 0.5 * double(wf.pushed++)));
                wf.grid->drain();
            } else {
                wf.push(1);
            }
            DrawList dl;
            wf.kind.draw(dl, frozen, Theme{}, wf.cache);
            REQUIRE(image_holds(wf.cache));
            const auto [a, b] = wf.cache.image()->dirty_rows();
            const bool recoloured = frame == 6 || frame == 7;   // the outlier's frame, in each image
            if (frame > 2 && !recoloured && o == GridOrientation::FrequencyX)
                CHECK(b - a < int(wf.cache.lattice.rows));   // a strip
            if (std::find(seen.begin(), seen.end(), wf.cache.image().get()) == seen.end())
                seen.push_back(wf.cache.image().get());
            held = std::move(dl);
        }
        CHECK(seen.size() == 2);
    }
}

// ---- Fix round 2 ----

// The frame runtime keeps up to three earlier frames while the grid draws: the one the render
// thread draws, the one shown, and the old lists of the slot being rebuilt.
TEST_CASE("a following waterfall makes no image in steady state while three earlier frames hold theirs")
{
    Waterfall wf{.bins = 8, .history = 100, .style = {}, .w = 60, .h = 40};
    wf.push(30);
    std::deque<DrawList> held;
    std::size_t warm = 0;
    for (int frame = 0; frame < 40; ++frame) {
        wf.push(1);
        DrawList dl;
        wf.kind.draw(dl, wf.view(), Theme{}, wf.cache);
        REQUIRE(image_holds(wf.cache));
        held.push_back(std::move(dl));
        if (held.size() > 3) held.pop_front();
        if (frame == 9) warm = wf.cache.images_made;
    }
    CHECK(warm <= 4);
    CHECK(wf.cache.images_made == warm);
}

// A steady waterfall with one earlier frame held rewrites the newest free image first, so the
// rotation stays at two images: each is drawn every other frame and the backend's textures
// (evicted after two idle frames) survive it.
TEST_CASE("a following waterfall keeps a short rotation while one earlier frame holds its image")
{
    Waterfall wf{.bins = 8, .history = 100, .style = {}, .w = 60, .h = 40};
    wf.push(30);
    std::deque<DrawList> held;
    for (int frame = 0; frame < 10; ++frame) {   // hold two earlier frames: the pool grows past two
        wf.push(1);
        DrawList dl;
        wf.kind.draw(dl, wf.view(), Theme{}, wf.cache);
        held.push_back(std::move(dl));
        if (held.size() > 2) held.pop_front();
    }
    REQUIRE(wf.cache.images_made >= 3);
    held.clear();
    std::set<const Image*> shown;
    for (int frame = 0; frame < 50; ++frame) {   // steady state: only the previous frame holds
        wf.push(1);
        DrawList dl;
        wf.kind.draw(dl, wf.view(), Theme{}, wf.cache);
        REQUIRE(image_holds(wf.cache));
        if (frame >= 30) shown.insert(wf.cache.image().get());
        held.push_back(std::move(dl));
        if (held.size() > 1) held.pop_front();
    }
    CHECK(shown.size() <= 2);
}

TEST_CASE("set_grid_style repaints the plot by itself")
{
    PlotModel plot;
    const std::size_t slot = plot.add_grid(even(4, 3));
    const auto before = plot.revision.get();
    REQUIRE(plot.set_grid_style(slot, {.map = ColorMap::Magma}));
    CHECK(plot.revision.get() != before);
    CHECK_FALSE(plot.set_grid_style(7, {}));

    PlotGroup group;
    PlotPanel& panel = group.add_plot("p");
    const std::size_t panel_slot = panel.add_grid(even(4, 3));
    const auto panel_before = panel.revision.get();
    REQUIRE(panel.set_grid_style(panel_slot, {.map = ColorMap::Magma}));
    CHECK(panel.revision.get() != panel_before);
}

// The colour bar's probe labels (and so its margin) come from the fixed range in order: a
// reversed range is measured like the same range given in order, not as a one-tick zero range.
TEST_CASE("the colour bar measures a reversed fixed range in order, like the same range given in order")
{
    struct Recording : TextMeasurer {
        mutable std::vector<std::string> texts;
        float width(std::string_view s, float size, FontStyle) const override
        {
            texts.emplace_back(s);
            return 0.6f * size * float(s.size());
        }
    };
    const GridStyle ordered{.scale = {.range = std::pair<float, float>{-100.f, 0.f}}};
    const GridStyle reversed{.scale = {.range = std::pair<float, float>{0.f, -100.f}}};
    Recording a, b;
    const auto w_a = grid_detail::color_bar_width(ordered, &a);
    const auto w_b = grid_detail::color_bar_width(reversed, &b);
    CHECK(w_a == w_b);
    CHECK(a.texts == b.texts);
}

TEST_CASE("a grid zoomed far out: the redraws after the first read blocks of rows")
{
    PlotRig rig;
    EvenGrid g{.row_count = 300'000, .bin_count = 8, .values = {}};
    for (std::size_t i = 0; i < g.row_count * g.bin_count; ++i) g.values.push_back(float((i * 7919) % 101));
    GridDrawCache cache;
    const GridKind<EvenGrid> kind{std::make_shared<const EvenGrid>(std::move(g)), {}};
    std::vector<std::size_t> reads;
    for (double end : {300'000.0, 290'000.0, 280'000.0}) {
        DrawList dl;
        kind.draw(dl, mapping({0, end, false}, {0, 8, false}, 300, 100), rig.theme, cache);
        reads.push_back(cache.cells_read);
    }
    CHECK(reads[0] > 2'000'000);
    CHECK(reads[1] < reads[0] / 20);
    CHECK(reads[2] < reads[0] / 20);
}

TEST_CASE("a scrolling waterfall keeps its colours while the values' range hardly moves")
{
    Waterfall wf{.bins = 32, .history = 200, .style = {}, .w = 200, .h = 64};
    LiveGrid& g = *wf.grid;
    int n = 0;
    const auto push = [&](float top) {
        std::vector<float> row(32);
        for (std::size_t b = 0; b < 32; ++b) row[b] = top * float((std::size_t(n) * 13 + b * 7) % 100) / 100.f;
        g.push(row, 0.5 * double(n++));
        g.drain();
    };
    for (int i = 0; i < 200; ++i) push(100.f);
    wf.draw();
    const auto range = wf.cache.range;
    for (int i = 0; i < 20; ++i) {
        push(i % 2 ? 101.f : 99.f);
        wf.draw();
        CHECK(wf.cache.range == range);
    }
    for (int i = 0; i < 200; ++i) push(1000.f);
    wf.draw();
    CHECK(wf.cache.range.second > 900.f);
}
