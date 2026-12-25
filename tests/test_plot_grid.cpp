#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot_colormap.hpp>
#include <prism/widgets/plot_grid.hpp>
#include <algorithm>
#include <thread>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace prism;
using namespace prism::plot;

namespace {

constexpr float nanf_v = std::numeric_limits<float>::quiet_NaN();
constexpr float inff_v = std::numeric_limits<float>::infinity();

PlotMapping mapping(double x0, double x1, double y0, double y1, float w = 100.f, float h = 100.f)
{
    return PlotMapping{AxisRange{x0, x1, false}, AxisRange{y0, y1, false},
                       Rect{Point{X{0.f}, Y{0.f}}, Size{Width{w}, Height{h}}}};
}

// Cell (r, b) holds r * 10 + b.
EvenGrid even(std::size_t rows, std::size_t bins)
{
    EvenGrid g;
    g.row_count = rows;
    g.bin_count = bins;
    for (std::size_t r = 0; r < rows; ++r)
        for (std::size_t b = 0; b < bins; ++b) g.values.push_back(float(r * 10 + b));
    return g;
}

std::vector<float> run(const GridSource auto& g, const PlotMapping& m, std::size_t w, std::size_t h,
                       Reduce r = Reduce::Max, GridOrientation o = GridOrientation::TimeX)
{
    std::vector<float> out(w * h, -1.f);
    resample(g, m, o, r, out, Width{float(w)}, Height{float(h)});
    return out;
}

bool is_nan(float v) { return std::isnan(v); }

}  // namespace

TEST_CASE("even grid onto the same number of pixels is the identity (y flipped)")
{
    const auto out = run(even(4, 3), mapping(0, 4, 0, 3), 4, 3);
    for (std::size_t py = 0; py < 3; ++py)
        for (std::size_t px = 0; px < 4; ++px)
            CHECK(out[py * 4 + px] == float(px * 10 + (2 - py)));
}

TEST_CASE("fewer pixels than rows: max and mean over the covered cells")
{
    const auto mx = run(even(4, 3), mapping(0, 4, 0, 3), 2, 3, Reduce::Max);
    const auto mn = run(even(4, 3), mapping(0, 4, 0, 3), 2, 3, Reduce::Mean);
    for (std::size_t py = 0; py < 3; ++py) {
        const float b = float(2 - py);
        CHECK(mx[py * 2 + 0] == 10.f + b);
        CHECK(mx[py * 2 + 1] == 30.f + b);
        CHECK(mn[py * 2 + 0] == doctest::Approx(5.f + b));
        CHECK(mn[py * 2 + 1] == doctest::Approx(25.f + b));
    }
}

TEST_CASE("more pixels than cells: each pixel takes its cell")
{
    const auto out = run(even(1, 1), mapping(0, 1, 0, 1), 5, 4);
    for (float v : out) CHECK(v == 0.f);
}

TEST_CASE("one cell wider than the whole plot fills every pixel")
{
    auto g = even(1, 1);
    g.values[0] = 7.f;
    g.dx = 1e9;
    g.dy = 1e9;
    for (float v : run(g, mapping(1000, 2000, 5, 6), 8, 8)) CHECK(v == 7.f);
}

TEST_CASE("NaN and infinite cells are ignored when mixed, NaN when alone")
{
    auto g = even(2, 1);
    g.values = {nanf_v, 5.f};
    CHECK(run(g, mapping(0, 2, 0, 1), 1, 1, Reduce::Max)[0] == 5.f);
    CHECK(run(g, mapping(0, 2, 0, 1), 1, 1, Reduce::Mean)[0] == 5.f);
    CHECK(is_nan(run(g, mapping(0, 2, 0, 1), 2, 1)[0]));
    g.values = {inff_v, 3.f};
    CHECK(run(g, mapping(0, 2, 0, 1), 1, 1, Reduce::Max)[0] == 3.f);
    g.values = {nanf_v, nanf_v};
    CHECK(is_nan(run(g, mapping(0, 2, 0, 1), 1, 1, Reduce::Mean)[0]));
}

TEST_CASE("outside the grid is NaN")
{
    const auto out = run(even(2, 1), mapping(-2, 4, 0, 1), 6, 1);
    CHECK(is_nan(out[0]));
    CHECK(is_nan(out[1]));
    CHECK(out[2] == 0.f);
    CHECK(out[3] == 10.f);
    CHECK(is_nan(out[4]));
}

TEST_CASE("empty grids give NaN everywhere")
{
    for (float v : run(even(0, 3), mapping(0, 1, 0, 1), 3, 3)) CHECK(is_nan(v));
    for (float v : run(even(3, 0), mapping(0, 1, 0, 1), 3, 3)) CHECK(is_nan(v));
    for (float v : run(Grid{}, mapping(0, 1, 0, 1), 3, 3)) CHECK(is_nan(v));
}

TEST_CASE("an even grid with a bad step or wrong value count is empty")
{
    auto g = even(2, 2);
    CHECK(g.ok());
    g.dx = 0.0;
    CHECK_FALSE(g.ok());
    CHECK(g.rows() == 0);
    g = even(2, 2);
    g.values.pop_back();
    CHECK_FALSE(g.ok());
    for (float v : run(g, mapping(0, 2, 0, 2), 2, 2)) CHECK(is_nan(v));
}

TEST_CASE("a zero-width value range is fine")
{
    auto g = even(3, 3);
    for (auto& v : g.values) v = 4.f;
    for (float v : run(g, mapping(0, 3, 0, 3), 3, 3, Reduce::Mean)) CHECK(v == 4.f);
}

TEST_CASE("a gap between rows draws NaN pixels")
{
    Grid g({0, 1, 5, 6}, {0, 1}, {1.f, 2.f, 3.f, 4.f}, {.row_ends = {}, .max_gap = 2.0});
    REQUIRE(g.ok());
    const auto out = run(g, mapping(0, 7, 0, 1), 7, 1);
    CHECK(out[0] == 1.f);
    CHECK(out[1] == 2.f);
    CHECK(is_nan(out[2]));
    CHECK(is_nan(out[3]));
    CHECK(is_nan(out[4]));
    CHECK(out[5] == 3.f);
    CHECK(out[6] == 4.f);
}

TEST_CASE("explicit row ends leave gaps")
{
    Grid g({0, 2}, {0, 1}, {1.f, 2.f}, {.row_ends = {1.0, 3.0}, .max_gap = inff_v});
    REQUIRE(g.ok());
    const auto out = run(g, mapping(0, 3, 0, 1), 3, 1);
    CHECK(out[0] == 1.f);
    CHECK(is_nan(out[1]));
    CHECK(out[2] == 2.f);
}

TEST_CASE("uneven bin edges map to the right pixel rows")
{
    Grid g({0}, {0, 1, 3, 4}, {10.f, 11.f, 12.f});
    REQUIRE(g.ok());
    const auto out = run(g, mapping(0, 1, 0, 4), 1, 4);
    CHECK(out[0] == 12.f);
    CHECK(out[1] == 11.f);
    CHECK(out[2] == 11.f);
    CHECK(out[3] == 10.f);
}

TEST_CASE("bin edges that do not strictly increase are rejected")
{
    for (auto edges : {std::vector<double>{0, 1, 1, 2}, {2, 1, 0}, {0, std::nan(""), 2}, {0}, {}}) {
        Grid g({0, 1}, edges, std::vector<float>(2 * (edges.size() < 2 ? 0 : edges.size() - 1), 1.f));
        CHECK_FALSE(g.ok());
        CHECK(g.error() != GridError::None);
        CHECK(g.rows() == 0);
        CHECK(g.bins() == 0);
        for (float v : run(g, mapping(0, 2, 0, 2), 2, 2)) CHECK(is_nan(v));
    }
}

TEST_CASE("a wrong value count or a non-finite row start is rejected")
{
    CHECK(Grid({0, 1}, {0, 1}, {1.f}).error() == GridError::BadSize);
    CHECK(Grid({0, std::nan("")}, {0, 1}, {1.f, 2.f}).error() == GridError::BadRows);
}

TEST_CASE("unsorted rows are sorted together with their values")
{
    Grid g({2, 0, 1}, {0, 1, 2}, {3.f, 30.f, 1.f, 10.f, 2.f, 20.f});
    REQUIRE(g.ok());
    const auto out = run(g, mapping(0, 3, 0, 2), 3, 2);
    CHECK(out[0 * 3 + 0] == 10.f);
    CHECK(out[1 * 3 + 0] == 1.f);
    CHECK(out[0 * 3 + 1] == 20.f);
    CHECK(out[0 * 3 + 2] == 30.f);
}

TEST_CASE("one row, one bin")
{
    Grid g({5}, {0, 1}, {9.f});
    REQUIRE(g.ok());
    const auto out = run(g, mapping(4, 7, 0, 1), 3, 1);
    CHECK(is_nan(out[0]));
    CHECK(out[1] == 9.f);
}

TEST_CASE("FrequencyX puts bins along x and the newest row on top")
{
    const auto g = even(2, 3);
    const auto out = run(g, mapping(0, 3, 0, 2), 3, 2, Reduce::Max, GridOrientation::FrequencyX);
    for (std::size_t py = 0; py < 2; ++py)
        for (std::size_t px = 0; px < 3; ++px)
            CHECK(out[py * 3 + px] == float((1 - py) * 10 + px));
}

TEST_CASE("cost follows the cells covered, not the grid")
{
    EvenGrid g = even(0, 1);
    g.row_count = 1'000'000;
    g.values.assign(1'000'000, 1.f);
    std::vector<float> out(100);
    const auto m = mapping(0, 1e6, 0, 1);
    const auto all = resample(g, m, GridOrientation::TimeX, Reduce::Max, out, Width{100.f}, Height{1.f});
    CHECK(all <= 1'000'000 + 200);
    CHECK(out[0] == 1.f);
    out.assign(100, 0.f);
    const auto one = resample(g, m, GridOrientation::TimeX, Reduce::Max, out, Width{1.f}, Height{1.f});
    CHECK(one == 1'000'000);
    const auto zoomed = resample(g, mapping(500, 510, 0, 1), GridOrientation::TimeX, Reduce::Max, out,
                                 Width{100.f}, Height{1.f});
    CHECK(zoomed <= 200);
}

TEST_CASE("a scratch passed in is reused")
{
    GridScratch s;
    const auto g = even(4, 3);
    std::vector<float> out(12);
    resample(g, mapping(0, 4, 0, 3), GridOrientation::TimeX, Reduce::Max, out, Width{4.f}, Height{3.f}, &s);
    const auto cap = s.columns.capacity();
    resample(g, mapping(0, 4, 0, 3), GridOrientation::TimeX, Reduce::Max, out, Width{4.f}, Height{3.f}, &s);
    CHECK(s.columns.capacity() == cap);
    CHECK(out[0] == 2.f);
}

TEST_CASE("an output buffer too small or a degenerate size writes nothing")
{
    std::vector<float> out(3, -1.f);
    CHECK(resample(even(2, 2), mapping(0, 2, 0, 2), GridOrientation::TimeX, Reduce::Max, out, Width{4.f}, Height{4.f}) == 0);
    CHECK(out[0] == -1.f);
    CHECK(resample(even(2, 2), mapping(0, 2, 0, 2), GridOrientation::TimeX, Reduce::Max, out, Width{0.f}, Height{3.f}) == 0);
}

TEST_CASE("float rounding of the pixel edges does not pull neighbouring cells in")
{
    for (std::size_t n : {3u, 7u, 11u, 13u, 97u}) {
        const auto out = run(even(n, 1), mapping(0, double(n), 0, 1, 333.f, 77.f), n, 1);
        for (std::size_t i = 0; i < n; ++i) CHECK(out[i] == float(i * 10));
    }
}

namespace {

constexpr double epoch = 1.7e9;

// n rows of `dx` seconds from the epoch, one bin, row i holding i.
EvenGrid epoch_grid(std::size_t n, double dx)
{
    EvenGrid g = even(0, 1);
    g.x0 = epoch;
    g.dx = dx;
    g.row_count = n;
    for (std::size_t i = 0; i < n; ++i) g.values.push_back(float(i));
    return g;
}

}  // namespace

TEST_CASE("PlotMapping::to_data is exact in double on an epoch axis")
{
    const auto m = mapping(epoch, epoch + 1000.0, 0, 1, 1000.f, 100.f);
    CHECK(m.to_data(Point{X{333.f}, Y{0.f}}).first == doctest::Approx(epoch + 333.0).epsilon(1e-15));
    CHECK(std::abs(m.to_data(Point{X{333.f}, Y{0.f}}).first - (epoch + 333.0)) < 1e-6);
    CHECK(std::abs(m.to_data(Point{X{0.f}, Y{33.f}}).second - 0.67) < 1e-12);
}

TEST_CASE("1 ms rows on an epoch axis, a 1 s view on 1000 px: no pixel is lost")
{
    const auto out = run(epoch_grid(1000, 1e-3), mapping(epoch, epoch + 1.0, 0, 1), 1000, 1);
    for (std::size_t i = 0; i < 1000; ++i) CHECK(out[i] == float(i));
}

TEST_CASE("1 ms rows on an epoch axis, a 10 s view: a spike on a pixel edge survives Max")
{
    auto g = epoch_grid(10000, 1e-3);
    for (auto& v : g.values) v = 0.f;
    g.values[4999] = 99.f;
    const auto out = run(g, mapping(epoch, epoch + 10.0, 0, 1), 1000, 1, Reduce::Max);
    for (float v : out) CHECK_FALSE(is_nan(v));
    CHECK(out[499] == 99.f);
    CHECK(out[500] == 0.f);
}

TEST_CASE("epoch axis: Max of every pixel is its last row")
{
    const auto out = run(epoch_grid(10000, 1e-3), mapping(epoch, epoch + 10.0, 0, 1), 1000, 1);
    for (std::size_t p = 0; p < 1000; ++p) CHECK(out[p] == float(10 * p + 9));
}

TEST_CASE("1e7 rows on 1000 px: a spike row centred on a pixel edge is kept in both pixels")
{
    EvenGrid g = even(0, 1);
    g.x0 = -0.5e-7;
    g.dx = 1e-7;
    g.row_count = 10'000'000;
    g.values.assign(10'000'000, 0.f);
    g.values[5'000'000] = 5.f;
    const auto out = run(g, mapping(0, 1, 0, 1), 1000, 1, Reduce::Max);
    CHECK(out[499] == 5.f);
    CHECK(out[500] == 5.f);
}

TEST_CASE("a cell thinner than the rounding tolerance goes to the pixel holding its centre")
{
    Grid g({0.0, 0.5 - 1e-13, 0.5 + 1e-13}, {0, 1}, {1.f, 8.f, 2.f},
           {.row_ends = {0.5 - 1e-13, 0.5 + 1e-13, 1.0}, .max_gap = inff_v});
    REQUIRE(g.ok());
    const auto out = run(g, mapping(0, 1, 0, 1), 1000, 1, Reduce::Max);
    CHECK((out[499] == 8.f || out[500] == 8.f));
}

TEST_CASE("max_gap that is not positive and finite-or-infinite is rejected")
{
    for (double gap : {-1.0, 0.0, std::nan("")}) {
        Grid g({0, 1}, {0, 1}, {1.f, 2.f}, {.row_ends = {}, .max_gap = gap});
        CHECK(g.error() == GridError::BadGap);
        CHECK(g.rows() == 0);
    }
}

TEST_CASE("EvenGrid reports why it is empty")
{
    auto g = even(2, 2);
    CHECK(g.error() == GridError::None);
    g.dy = -1.0;
    CHECK(g.error() == GridError::BadRows);
    g = even(2, 2);
    g.values.pop_back();
    CHECK(g.error() == GridError::BadSize);
}

TEST_CASE("a lone row is max_gap wide when that is set, else 1 unit")
{
    CHECK(Grid({5}, {0, 1}, {1.f}).row_extent(0) == std::pair<double, double>(5.0, 6.0));
    CHECK(Grid({5}, {0, 1}, {1.f}, {.row_ends = {}, .max_gap = 0.25}).row_extent(0) == std::pair<double, double>(5.0, 5.25));
}

TEST_CASE("duplicate row starts: the earlier one is zero wide but still read")
{
    Grid g({0, 0}, {0, 1}, {2.f, 4.f});
    REQUIRE(g.ok());
    CHECK(g.row_extent(0) == std::pair<double, double>(0.0, 0.0));
    CHECK(run(g, mapping(0, 1, 0, 1), 1, 1, Reduce::Mean)[0] == 3.f);
    CHECK(run(g, mapping(0, 1, 0, 1), 1, 1, Reduce::Max)[0] == 4.f);
}

TEST_CASE("viridis endpoints and midpoint match the published table")
{
    CHECK(color_at(ColorMap::Viridis, 0.f) == Color{68, 1, 84, 255});
    CHECK(color_at(ColorMap::Viridis, 1.f) == Color{253, 231, 37, 255});
    CHECK(color_at(ColorMap::Viridis, 128.f / 255.f) == Color{33, 145, 140, 255});
    CHECK(color_at(ColorMap::Magma, 0.f) == Color{0, 0, 4, 255});
    CHECK(color_at(ColorMap::Inferno, 1.f) == Color{252, 255, 164, 255});
}

TEST_CASE("t outside 0..1 or NaN is clamped")
{
    CHECK(color_at(ColorMap::Viridis, -3.f) == color_at(ColorMap::Viridis, 0.f));
    CHECK(color_at(ColorMap::Viridis, 9.f) == color_at(ColorMap::Viridis, 1.f));
    CHECK(color_at(ColorMap::Viridis, nanf_v) == color_at(ColorMap::Viridis, 0.f));
}

TEST_CASE("grey and diverging maps")
{
    CHECK(color_at(ColorMap::Grey, 0.f) == Color{0, 0, 0, 255});
    CHECK(color_at(ColorMap::Grey, 1.f) == Color{255, 255, 255, 255});
    const Color lo = color_at(ColorMap::Diverging, 0.f);
    const Color mid = color_at(ColorMap::Diverging, 0.5f);
    const Color hi = color_at(ColorMap::Diverging, 1.f);
    CHECK(lo.b > lo.r);
    CHECK(mid == Color{255, 255, 255, 255});
    CHECK(hi.r > hi.b);
}

TEST_CASE("log scale: 1 is 0 dB, 100 is 20 dB, 0 and negatives hit the floor, never -inf")
{
    const ValueScale log{.kind = ValueScale::Log};
    CHECK(scale_value(log, 1.f) == doctest::Approx(0.f));
    CHECK(scale_value(log, 100.f) == doctest::Approx(20.f));
    CHECK(scale_value(log, 0.f) == db_floor);
    CHECK(scale_value(log, -5.f) == db_floor);
    CHECK(std::isfinite(scale_value(log, 1e-30f)));
    CHECK(is_nan(scale_value(log, nanf_v)));
    const ValueScale powers{.kind = ValueScale::Log10, .range = std::pair{1.f, 1000.f}};
    CHECK(scale_value(powers, 100.f) == doctest::Approx(2.0));
    CHECK(std::isnan(scale_value(powers, 0.f)));
    CHECK(value_range(std::vector<float>{5.f}, powers).second == doctest::Approx(3.0));
    CHECK_FALSE(ValueScale{.kind = ValueScale::Log10, .range = std::pair{0.f, 10.f}}.fixed());
    const ValueScale already{.kind = ValueScale::Log, .already_db = true};
    CHECK(scale_value(already, -30.f) == -30.f);
    CHECK(scale_value(ValueScale{}, 42.f) == 42.f);
}

TEST_CASE("auto range is min/max of the finite scaled values")
{
    const std::vector<float> v{3.f, nanf_v, -2.f, inff_v, 8.f};
    CHECK(value_range(v, ValueScale{}) == std::pair<float, float>(-2.f, 8.f));
    CHECK(value_range(std::vector<float>{1.f, 100.f}, ValueScale{.kind = ValueScale::Log})
          == std::pair<float, float>(0.f, 20.f));
    CHECK(value_range(std::vector<float>{nanf_v}, ValueScale{}) == std::pair<float, float>(0.f, 1.f));
    CHECK(value_range(std::vector<float>{}, ValueScale{}) == std::pair<float, float>(0.f, 1.f));
    CHECK(value_range(v, ValueScale{.range = std::pair<float, float>{0.f, 1.f}}) == std::pair<float, float>(0.f, 1.f));
}

namespace {
Color unpack(std::uint32_t p)
{
    std::array<std::uint8_t, 4> b;
    std::memcpy(b.data(), &p, 4);
    return {b[0], b[1], b[2], b[3]};
}
}  // namespace

TEST_CASE("colorize: range ends map to the ends, NaN and inf are transparent")
{
    const std::vector<float> v{0.f, 10.f, 5.f, nanf_v, inff_v};
    std::vector<std::uint32_t> px(v.size());
    colorize(v, ValueScale{}, {0.f, 10.f}, ColorMap::Viridis, px);
    CHECK(unpack(px[0]) == color_at(ColorMap::Viridis, 0.f));
    CHECK(unpack(px[1]) == color_at(ColorMap::Viridis, 1.f));
    CHECK(unpack(px[2]) == color_at(ColorMap::Viridis, 0.5f));
    CHECK(unpack(px[3]).a == 0);
    CHECK(unpack(px[4]).a == 0);
}

TEST_CASE("colorize: values outside the range clamp, a zero-width range gives the middle colour")
{
    const std::vector<float> v{-5.f, 50.f};
    std::vector<std::uint32_t> px(2);
    colorize(v, ValueScale{}, {0.f, 10.f}, ColorMap::Grey, px);
    CHECK(unpack(px[0]) == color_at(ColorMap::Grey, 0.f));
    CHECK(unpack(px[1]) == color_at(ColorMap::Grey, 1.f));
    colorize(v, ValueScale{}, {3.f, 3.f}, ColorMap::Viridis, px);
    for (auto p : px) CHECK(unpack(p) == color_at(ColorMap::Viridis, 0.5f));
}

TEST_CASE("colorize: log scale colours by dB and ignores a short output")
{
    const std::vector<float> v{1.f, 100.f};
    std::vector<std::uint32_t> px(2);
    colorize(v, ValueScale{.kind = ValueScale::Log}, {0.f, 20.f}, ColorMap::Grey, px);
    CHECK(unpack(px[0]) == color_at(ColorMap::Grey, 0.f));
    CHECK(unpack(px[1]) == color_at(ColorMap::Grey, 1.f));
    std::vector<std::uint32_t> small(1, 7u);
    colorize(v, ValueScale{}, {0.f, 1.f}, ColorMap::Grey, small);
    CHECK(small[0] == 7u);
}

namespace {
std::vector<float> row_of(std::size_t bins, float v) { return std::vector<float>(bins, v); }
}  // namespace

TEST_CASE("live grid: pushed rows appear after drain, rows extend from x by dx")
{
    LiveGrid g(3, 4, 0.5);
    CHECK(g.rows() == 0);
    CHECK(g.push(row_of(3, 1.f), 10.0));
    CHECK(g.push(row_of(3, 2.f), 11.0));
    CHECK(g.rows() == 0);
    CHECK(g.drain() == 2);
    REQUIRE(g.rows() == 2);
    CHECK(g.bins() == 3);
    CHECK(g.row_extent(0) == std::pair<double, double>(10.0, 10.5));
    CHECK(g.row_extent(1) == std::pair<double, double>(11.0, 11.5));
    CHECK(g.value(1, 2) == 2.f);
    CHECK(g.drain() == 0);
}

TEST_CASE("live grid rejects rows of the wrong size or a non-finite x")
{
    LiveGrid g(3, 4, 1.0);
    CHECK_FALSE(g.push(row_of(2, 1.f), 0.0));
    CHECK_FALSE(g.push(row_of(3, 1.f), nanf_v));
    CHECK_FALSE(g.push(row_of(3, 1.f), std::numeric_limits<double>::infinity()));
    CHECK(g.drain() == 0);
}

TEST_CASE("live grid ring wraps after history rows and extents keep increasing")
{
    LiveGrid g(2, 3, 1.0);
    for (int i = 0; i < 7; ++i) g.push(row_of(2, float(i)), double(i));
    g.drain();
    REQUIRE(g.rows() == 3);
    for (std::size_t r = 0; r < 3; ++r) {
        CHECK(g.value(r, 0) == float(4 + r));
        CHECK(g.row_extent(r).first == double(4 + r));
        if (r > 0) CHECK(g.row_extent(r).first > g.row_extent(r - 1).first);
    }
}

TEST_CASE("live grid: a step shorter than dx keeps rows from overlapping")
{
    LiveGrid g(1, 4, 1.0);
    g.push(row_of(1, 0.f), 0.0);
    g.push(row_of(1, 1.f), 0.25);
    g.drain();
    CHECK(g.row_extent(0) == std::pair<double, double>(0.0, 0.25));
    CHECK(g.row_extent(1) == std::pair<double, double>(0.25, 1.25));
}

TEST_CASE("live grid: appended_since counts rows applied since a revision")
{
    LiveGrid g(1, 8, 1.0);
    const auto r0 = g.revision();
    CHECK(g.appended_since(r0) == 0);
    for (int i = 0; i < 5; ++i) g.push(row_of(1, 0.f), double(i));
    g.drain();
    CHECK(g.appended_since(r0) == 5);
    const auto r1 = g.revision();
    g.push(row_of(1, 0.f), 9.0);
    g.drain();
    CHECK(g.appended_since(r1) == 1);
    CHECK(g.appended_since(g.revision()) == 0);
    CHECK(g.appended_since(g.revision() + 10) == 0);
}

TEST_CASE("live grid: a consumer that falls behind loses the oldest pending rows, not the newest")
{
    LiveGrid g(1, 4, 1.0);
    for (int i = 0; i < 10; ++i) g.push(row_of(1, float(i)), double(i));
    CHECK(g.drain() == 4);
    CHECK(g.dropped() == 6);
    REQUIRE(g.rows() == 4);
    for (std::size_t r = 0; r < 4; ++r) CHECK(g.value(r, 0) == float(6 + r));
}

TEST_CASE("live grid with no bins, no history or a bad step is empty and safe")
{
    LiveGrid none(0, 4, 1.0);
    CHECK_FALSE(none.push(row_of(0, 1.f), 0.0));
    CHECK(none.rows() == 0);
    LiveGrid nohist(3, 0, 1.0);
    CHECK_FALSE(nohist.push(row_of(3, 1.f), 0.0));
    CHECK(nohist.drain() == 0);
    LiveGrid bad(3, 4, -1.0);
    bad.push(row_of(3, 1.f), 0.0);
    bad.drain();
    CHECK(bad.rows() == 0);
}

TEST_CASE("live grid is a grid source: the resampler reads it")
{
    LiveGrid g(1, 4, 1.0);
    for (int i = 0; i < 4; ++i) g.push(row_of(1, float(i)), double(i));
    g.drain();
    const auto out = run(g, mapping(0, 4, 0, 1), 4, 1);
    for (std::size_t px = 0; px < 4; ++px) CHECK(out[px] == float(px));
}

TEST_CASE("live grid: a producer thread pushing 10k rows while the UI drains loses none, in order")
{
    constexpr int n = 10000;
    LiveGrid g(2, n, 1.0, 0.0, 1.0, n);
    std::thread producer([&] {
        for (int i = 0; i < n; ++i) g.push(row_of(2, float(i)), double(i));
    });
    while (g.revision() < std::uint64_t(n) && g.dropped() == 0) g.drain();
    producer.join();
    g.drain();
    REQUIRE(g.rows() == std::size_t(n));
    CHECK(g.dropped() == 0);
    for (std::size_t r = 0; r < std::size_t(n); ++r) {
        REQUIRE(g.value(r, 1) == float(r));
        REQUIRE(g.row_extent(r).first == double(r));
    }
}

TEST_CASE("live grid: a slow consumer behind a fast producer keeps the newest rows in order")
{
    constexpr int n = 10000;
    LiveGrid g(1, 100, 1.0);
    std::thread producer([&] {
        for (int i = 0; i < n; ++i) g.push(row_of(1, float(i)), double(i));
    });
    for (int i = 0; i < 50; ++i) g.drain();
    producer.join();
    g.drain();
    REQUIRE(g.rows() == 100);
    CHECK(g.value(99, 0) == float(n - 1));
    for (std::size_t r = 1; r < 100; ++r) CHECK(g.value(r, 0) > g.value(r - 1, 0));
}

TEST_CASE("dB auto range ignores floored values: silence does not squash the signal")
{
    const ValueScale log{.kind = ValueScale::Log};
    const auto r = value_range(std::vector<float>{0.f, 1e-6f, 1.f, 0.f}, log);
    CHECK(r.first == doctest::Approx(-60.f));
    CHECK(r.second == doctest::Approx(0.f));
    const ValueScale db{.kind = ValueScale::Log, .already_db = true};
    const auto d = value_range(std::vector<float>{-inff_v, -60.f, -20.f}, db);
    CHECK(d.first == -60.f);
    CHECK(d.second == -20.f);
    CHECK(value_range(std::vector<float>{0.f, 0.f}, log) == std::pair<float, float>(0.f, 1.f));
}

TEST_CASE("-inf in dB data reads as the floor in both modes, in linear it is transparent")
{
    const ValueScale converted{.kind = ValueScale::Log};
    const ValueScale already{.kind = ValueScale::Log, .already_db = true};
    CHECK(scale_value(converted, -inff_v) == db_floor);
    CHECK(scale_value(already, -inff_v) == db_floor);
    std::vector<std::uint32_t> px(2);
    const std::vector<float> v{-inff_v, inff_v};
    colorize(v, already, {-100.f, 0.f}, ColorMap::Grey, px);
    CHECK(unpack(px[0]) == color_at(ColorMap::Grey, 0.f));
    CHECK(unpack(px[1]).a == 0);
    colorize(v, ValueScale{}, {-100.f, 0.f}, ColorMap::Grey, px);
    CHECK(unpack(px[0]).a == 0);
}

TEST_CASE("-inf cells reach the reducer; in dB they paint the map's low end, in linear they stay transparent")
{
    auto g = even(1, 1);
    g.values[0] = -inff_v;
    CHECK(run(g, mapping(0, 1, 0, 1), 1, 1, Reduce::Max)[0] == -inff_v);
    CHECK(run(g, mapping(0, 1, 0, 1), 1, 1, Reduce::Mean)[0] == -inff_v);
    auto m = even(1, 2);
    m.values = {-inff_v, 5.f};
    CHECK(run(m, mapping(0, 1, 0, 2), 1, 1, Reduce::Max)[0] == 5.f);
    CHECK(run(m, mapping(0, 1, 0, 2), 1, 1, Reduce::Mean)[0] == -inff_v);
    const float v = run(g, mapping(0, 1, 0, 1), 1, 1)[0];
    std::vector<std::uint32_t> px(1);
    colorize(std::vector<float>{v}, ValueScale{.kind = ValueScale::Log, .already_db = true}, {-100.f, 0.f},
             ColorMap::Grey, px);
    CHECK(unpack(px[0]) == color_at(ColorMap::Grey, 0.f));
    colorize(std::vector<float>{v}, ValueScale{}, {-100.f, 0.f}, ColorMap::Grey, px);
    CHECK(unpack(px[0]).a == 0);
}

TEST_CASE("a reversed fixed range is ordered where it is read")
{
    const std::vector<float> v{0.f, 50.f, 100.f};
    const ValueScale reversed{.range = std::pair<float, float>{0.f, -100.f}};
    CHECK(value_range(v, reversed) == std::pair<float, float>(-100.f, 0.f));
    std::vector<std::uint32_t> a(3), b(3);
    colorize(v, ValueScale{}, value_range(v, reversed), ColorMap::Grey, a);
    colorize(v, ValueScale{}, {-100.f, 0.f}, ColorMap::Grey, b);
    CHECK(a == b);
    CHECK(unpack(a[0]) == color_at(ColorMap::Grey, 1.f));
}

TEST_CASE("a fixed range with a non-finite end falls back to the data")
{
    const std::vector<float> v{2.f, 4.f};
    CHECK(value_range(v, ValueScale{.range = std::pair<float, float>{0.f, inff_v}}) == std::pair<float, float>(2.f, 4.f));
    CHECK(value_range(v, ValueScale{.range = std::pair<float, float>{nanf_v, 1.f}}) == std::pair<float, float>(2.f, 4.f));
    std::vector<std::uint32_t> px(1);
    colorize(std::vector<float>{5.f}, ValueScale{}, {0.f, inff_v}, ColorMap::Viridis, px);
    CHECK(unpack(px[0]) == color_at(ColorMap::Viridis, 0.5f));
}

TEST_CASE("live grid wraps across several drains and the last row is cut at the boundary")
{
    LiveGrid g(1, 4, 10.0);
    for (int i = 0; i < 11; ++i) {
        g.push(row_of(1, float(i)), double(i));
        if (i % 3 == 2) g.drain();
    }
    g.drain();
    REQUIRE(g.rows() == 4);
    for (std::size_t r = 0; r < 4; ++r) {
        CHECK(g.value(r, 0) == float(7 + r));
        CHECK(g.row_extent(r).first == double(7 + r));
    }
    CHECK(g.row_extent(0).second == 8.0);
    CHECK(g.row_extent(3).second == 20.0);
}

TEST_CASE("live grid staging has its own capacity, never more than history, and drops oldest first")
{
    CHECK(LiveGrid(2, 100000, 1.0).staging_capacity() == 256);
    CHECK(LiveGrid(2, 10, 1.0).staging_capacity() == 10);
    LiveGrid g(1, 1000, 1.0, 0.0, 1.0, 8);
    CHECK(g.staging_capacity() == 8);
    for (int i = 0; i < 20; ++i) g.push(row_of(1, float(i)), double(i));
    CHECK(g.drain() == 8);
    CHECK(g.dropped() == 12);
    for (std::size_t r = 0; r < 8; ++r) CHECK(g.value(r, 0) == float(12 + r));
}

namespace {

// Values from 0 to 9 in no order.
std::vector<float> noise(std::size_t n)
{
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = float((i * 7919 + i / 13) % 10);
    return out;
}

struct Reads {
    std::vector<float> values;
    std::size_t cells = 0;
};

Reads read(const GridSource auto& g, const PlotMapping& m, std::size_t w, std::size_t h, Reduce r, GridOrientation o,
           RowPyramid* pyramid)
{
    Reads out{std::vector<float>(w * h), 0};
    out.cells = resample(g, m, o, r, out.values, Width{float(w)}, Height{float(h)}, nullptr, {}, pyramid);
    return out;
}

bool same_values(const std::vector<float>& a, const std::vector<float>& b)
{
    return std::ranges::equal(a, b, [](float x, float y) { return x == y || (std::isnan(x) && std::isnan(y)); });
}

EvenGrid long_grid()
{
    EvenGrid g{.row_count = 50'003, .bin_count = 3, .values = noise(3 * 50'003)};
    for (std::size_t i = 0; i < g.values.size(); i += 97) g.values[i] = nanf_v;
    for (std::size_t r = 20'000; r < 24'000; ++r) g.values[3 * r + 1] = r % 2 ? nanf_v : inff_v;   // no data
    g.values[3 * 41'234 + 2] = 5000.f;
    return g;
}

}  // namespace

TEST_CASE("one hot pixel does not stretch the automatic range, unless exact")
{
    auto v = noise(100'000);
    v[54'321] = 1e6f;
    v[77] = -1e6f;
    const auto robust = value_range(v, ValueScale{});
    CHECK(robust.first < 0.f);
    CHECK(robust.first >= -5.f);
    CHECK(robust.second > 9.f);
    CHECK(robust.second <= 14.f);
    CHECK(value_range(v, ValueScale{.exact = true}) == std::pair<float, float>(-1e6f, 1e6f));
}

TEST_CASE("without outliers the automatic range is the exact one")
{
    const auto v = noise(100'000);
    CHECK(value_range(v, ValueScale{}) == std::pair<float, float>(0.f, 9.f));
}

TEST_CASE("one value nearly everywhere: the range takes what differs in")
{
    std::vector<float> v(100'000, 2.f);
    v[500] = 7.f;
    CHECK(value_range(v, ValueScale{}) == std::pair<float, float>(2.f, 7.f));
}

TEST_CASE("row blocks give every pixel the value its cells give, for far fewer reads")
{
    const EvenGrid g = long_grid();
    const auto time_x = mapping(0, 50'003, 0, 3), frequency_x = mapping(0, 3, 0, 50'003);
    const auto part = mapping(1'234.5, 47'000.25, 0, 3);
    for (Reduce reduce : {Reduce::Max, Reduce::Mean}) {
        RowPyramid pyramid;
        pyramid.worth_cells = 1000;
        const auto check = [&](const PlotMapping& m, std::size_t w, std::size_t h, GridOrientation o) {
            const Reads cells = read(g, m, w, h, reduce, o, nullptr), blocks = read(g, m, w, h, reduce, o, &pyramid);
            CHECK(same_values(cells.values, blocks.values));
            return double(cells.cells) / double(blocks.cells);
        };
        CHECK(check(time_x, 50, 3, GridOrientation::TimeX) == 1.0);   // the first time reads the cells
        CHECK(check(time_x, 50, 3, GridOrientation::TimeX) > 20.0);
        CHECK(check(part, 37, 2, GridOrientation::TimeX) > 20.0);
        CHECK(check(frequency_x, 3, 50, GridOrientation::FrequencyX) > 20.0);
        CHECK(check(mapping(100, 200, 0, 3), 50, 3, GridOrientation::TimeX) == 1.0);   // zoomed in: nothing to save
    }
}

TEST_CASE("row blocks follow a live grid while it fills, wraps and falls behind")
{
    LiveGrid g(2, 1000, 1.0, 0.0, 1.0, 600);
    RowPyramid pyramid;
    pyramid.worth_cells = 1;
    int pushed = 0;
    const auto push = [&](int rows) {
        for (int i = 0; i < rows; ++i, ++pushed)
            g.push(std::vector<float>{float((pushed * 31) % 101), float((pushed * 17) % 89)}, double(pushed));
        g.drain();
    };
    std::size_t cells = 0, reads = 0;
    for (int rows : {100, 1, 15, 200, 300, 7, 600, 600, 600, 3, 64, 500, 500, 500, 11}) {
        push(rows);
        const double end = double(pushed);
        const auto m = mapping(std::max(0.0, end - 1000.0), end, 0, 2);
        const Reads direct = read(g, m, 3, 2, Reduce::Mean, GridOrientation::TimeX, nullptr);
        const Reads blocks = read(g, m, 3, 2, Reduce::Mean, GridOrientation::TimeX, &pyramid);
        CHECK(same_values(direct.values, blocks.values));
        cells += direct.cells;
        reads += blocks.cells;
    }
    CHECK(reads < cells / 4);
}

TEST_CASE("row blocks of values that changed are not read")
{
    EvenGrid g{.row_count = 10'000, .bin_count = 1, .values = noise(10'000)};
    const auto m = mapping(0, 10'000, 0, 1);
    RowPyramid pyramid;
    pyramid.worth_cells = 1000;
    for (int i = 0; i < 3; ++i) read(g, m, 10, 1, Reduce::Max, GridOrientation::TimeX, &pyramid);
    g.values[5'500] = 77.f;
    ++g.version;
    CHECK(read(g, m, 10, 1, Reduce::Max, GridOrientation::TimeX, &pyramid).values[5] == 77.f);
    CHECK(read(g, m, 10, 1, Reduce::Max, GridOrientation::TimeX, &pyramid).values[5] == 77.f);
    CHECK(read(g, m, 10, 1, Reduce::Mean, GridOrientation::TimeX, &pyramid).values[5] < 10.f);
}
