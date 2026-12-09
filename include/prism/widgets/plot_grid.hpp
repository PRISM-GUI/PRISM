#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

// Grid data for the spectrogram graph kind: values on rows x bins cells, and the resampler that
// turns them into one value per screen pixel. A row is a time step (an extent along the time
// axis), a bin is a frequency (or any second axis) band. Pure logic, no window.
namespace prism::plot {

enum class Reduce { Max, Mean };

// TimeX: rows run along x, bins along y (a spectrogram). FrequencyX: bins along x, rows along y
// with the newest (largest) row on top (a waterfall).
enum class GridOrientation { TimeX, FrequencyX };

// What a plot reads from a grid. Row and bin extents are {start, end} in data units and must
// not decrease with the index (a row ends before the next starts); value(r, b) may be NaN for
// "no data". A source that is not valid reports 0 rows or 0 bins.
template <typename T>
concept GridSource = requires(const T& g, std::size_t i) {
    { g.rows() } -> std::convertible_to<std::size_t>;
    { g.bins() } -> std::convertible_to<std::size_t>;
    { g.row_extent(i) } -> std::convertible_to<std::pair<double, double>>;
    { g.bin_extent(i) } -> std::convertible_to<std::pair<double, double>>;
    { g.value(i, i) } -> std::convertible_to<float>;
    { g.revision() } -> std::convertible_to<std::uint64_t>;
};

// Rows and bins of equal size: row r spans [x0 + r*dx, x0 + (r+1)*dx], bin b spans
// [y0 + b*dy, ...]. `values` is row-major (row_count x bin_count). Not ok() (a step that is not
// finite and positive, or a wrong value count) it reads as empty. Bump `version` after changing
// `values` so caches notice.
struct EvenGrid {
    double x0 = 0.0;
    double dx = 1.0;
    double y0 = 0.0;
    double dy = 1.0;
    std::size_t row_count = 0;
    std::size_t bin_count = 0;
    std::vector<float> values;
    std::uint64_t version = 0;

    bool ok() const;
    std::size_t rows() const { return ok() ? row_count : 0; }
    std::size_t bins() const { return ok() ? bin_count : 0; }
    std::pair<double, double> row_extent(std::size_t r) const { return {x0 + double(r) * dx, x0 + double(r + 1) * dx}; }
    std::pair<double, double> bin_extent(std::size_t b) const { return {y0 + double(b) * dy, y0 + double(b + 1) * dy}; }
    float value(std::size_t r, std::size_t b) const { return values[r * bin_count + b]; }
    std::uint64_t revision() const { return version; }
};

enum class GridError { None, BadBinEdges, BadRows, BadSize };

// How rows end. Default: a row ends where the next starts (the last one a typical step after its
// start). `max_gap`: a row more than that far from the next ends a typical step after its start
// instead, leaving a gap. `row_ends` (one per row, in the caller's row order) overrides both;
// an end is clamped between its row's start and the next start.
struct GridOptions {
    std::vector<double> row_ends;
    double max_gap = std::numeric_limits<double>::infinity();
};

// Rows at explicit, possibly uneven times over bins with explicit edges. Immutable.
// `values` is row-major in the caller's row order; rows are sorted by start together with their
// values. Bin edges must be finite and strictly increasing: they are rejected, not sorted,
// because sorting edges would detach the values from their bins. A rejected grid is empty and
// error() says why (BadBinEdges, BadRows for a non-finite start or end, BadSize for a value
// count other than rows x bins).
class Grid {
  public:
    Grid() = default;
    Grid(std::vector<double> row_starts, std::vector<double> bin_edges, std::vector<float> values,
         GridOptions options = {});

    GridError error() const { return error_; }
    bool ok() const { return error_ == GridError::None; }
    std::size_t rows() const { return starts_.size(); }
    std::size_t bins() const { return edges_.empty() ? 0 : edges_.size() - 1; }
    std::pair<double, double> row_extent(std::size_t r) const { return {starts_[r], ends_[r]}; }
    std::pair<double, double> bin_extent(std::size_t b) const { return {edges_[b], edges_[b + 1]}; }
    float value(std::size_t r, std::size_t b) const { return values_[r * bins() + b]; }
    std::uint64_t revision() const { return 0; }

  private:
    GridError error_ = GridError::None;
    std::vector<double> starts_;
    std::vector<double> ends_;
    std::vector<double> edges_;
    std::vector<float> values_;
};

// Reusable index ranges per pixel column and row, so resampling every frame does not allocate.
struct GridScratch {
    std::vector<IndexRange> columns;
    std::vector<IndexRange> pixel_rows;
};

namespace grid_detail {

enum class GridAxis { X, Y };
struct Interval {
    double lo;
    double hi;
};

// `map` with its plot area replaced by the w x h output pixels at the origin: pixel edges are
// then exact integers, with no float error from the plot's on-screen position.
PlotMapping pixel_mapping(const PlotMapping& map, std::size_t w, std::size_t h);

// The data interval pixel `i` covers along `axis` in a pixel_mapping, via PlotMapping, shrunk at
// both ends by what PlotMapping's float arithmetic can be off by (2e-7 of the axis range, plus
// a trillionth of the magnitude), so rounding cannot pull a neighbouring cell in. A cell that
// overlaps a pixel by less than that is not counted. NaN bounds when the mapping is degenerate.
Interval pixel_interval(const PlotMapping& pixel_map, GridAxis axis, std::size_t i);

// Pixel count of `extent`, 0 when it is not a usable size.
std::size_t pixel_count(float extent);

// The cells of [0, count) whose extent overlaps `iv`: two binary searches.
template <typename Extent>
IndexRange cells_overlapping(std::size_t count, const Extent& extent, Interval iv)
{
    std::size_t a = 0;
    std::size_t b = count;
    while (a < b) {
        const std::size_t m = a + (b - a) / 2;
        if (extent(m).second > iv.lo) b = m; else a = m + 1;
    }
    const std::size_t first = a;
    b = count;
    while (a < b) {
        const std::size_t m = a + (b - a) / 2;
        if (extent(m).first >= iv.hi) b = m; else a = m + 1;
    }
    return {first, a};
}

template <typename Extent>
void fill_ranges(std::vector<IndexRange>& out, std::size_t n, std::size_t count, const Extent& extent,
                 const PlotMapping& pixel_map, GridAxis axis)
{
    out.resize(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = cells_overlapping(count, extent, pixel_interval(pixel_map, axis, i));
}

struct Accumulator {
    float max = -std::numeric_limits<float>::infinity();
    double sum = 0.0;
    std::size_t n = 0;

    void add(float v)
    {
        if (!std::isfinite(v)) return;
        max = std::fmax(max, v);
        sum += v;
        ++n;
    }
    float result(Reduce r) const
    {
        if (n == 0) return std::numeric_limits<float>::quiet_NaN();
        return r == Reduce::Max ? max : float(sum / double(n));
    }
};

}  // namespace grid_detail

// One value per pixel of `out` (w x h, row-major, pixel row 0 at the top) covering the whole
// plot area of `map`. A pixel reduces the cells it overlaps (Max or Mean of the finite ones);
// NaN when it overlaps none or only NaN: gaps, outside the grid, an invalid grid. A pixel inside
// one cell takes that cell's value. Does nothing (returns 0) when `out` holds fewer than w x h
// values. Returns how many cells it read, for tests and profiling.
// Cost: O(pixels) plus the cells covered, found by a binary search per pixel column and row, not
// per pixel. No allocation when `scratch` is reused.
// simplify: a pixel's Max or Mean walks all its cells, so a grid zoomed far out (1M rows in a
// pixel column) costs O(cells) per frame. Upgrade: a prefix max (Max) or prefix sum (Mean) per
// bin over rows, built with the grid, making a pixel's reduction O(bins covered).
std::size_t resample(const GridSource auto& g, const PlotMapping& map, GridOrientation o, Reduce reduce,
                     std::span<float> out, Width w, Height h, GridScratch* scratch = nullptr)
{
    using namespace grid_detail;
    const std::size_t nw = pixel_count(w.raw());
    const std::size_t nh = pixel_count(h.raw());
    if (nw == 0 || nh == 0 || out.size() < nw * nh) return 0;
    GridScratch local;
    GridScratch& s = scratch ? *scratch : local;
    const PlotMapping pm = pixel_mapping(map, nw, nh);
    const std::size_t rows = g.rows();
    const std::size_t bins = g.bins();
    const auto row_ext = [&](std::size_t r) { return std::pair<double, double>(g.row_extent(r)); };
    const auto bin_ext = [&](std::size_t b) { return std::pair<double, double>(g.bin_extent(b)); };
    const bool time_x = o == GridOrientation::TimeX;
    if (time_x) {
        fill_ranges(s.columns, nw, rows, row_ext, pm, GridAxis::X);
        fill_ranges(s.pixel_rows, nh, bins, bin_ext, pm, GridAxis::Y);
    } else {
        fill_ranges(s.columns, nw, bins, bin_ext, pm, GridAxis::X);
        fill_ranges(s.pixel_rows, nh, rows, row_ext, pm, GridAxis::Y);
    }
    const auto cell = [&](std::size_t ix, std::size_t iy) { return time_x ? g.value(ix, iy) : g.value(iy, ix); };
    std::size_t visited = 0;
    for (std::size_t py = 0; py < nh; ++py) {
        const IndexRange ys = s.pixel_rows[py];
        for (std::size_t px = 0; px < nw; ++px) {
            const IndexRange xs = s.columns[px];
            Accumulator acc;
            for (std::size_t iy = ys.first; iy < ys.last; ++iy)
                for (std::size_t ix = xs.first; ix < xs.last; ++ix) acc.add(cell(ix, iy));
            visited += xs.size() * ys.size();
            out[py * nw + px] = acc.result(reduce);
        }
    }
    return visited;
}

}  // namespace prism::plot
