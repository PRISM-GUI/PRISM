#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/widgets/plot_grid.hpp>
#include <cmath>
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
