#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <limits>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

// Grid data for the spectrogram graph kind: values on rows x bins cells, and the resampler that
// turns them into one value per screen pixel. A row is a time step (an extent along the time
// axis), a bin is a frequency (or any second axis) band. Pure logic, no window.
namespace prism::plot {

enum class Reduce { Max, Mean };

// Why a grid is empty: BadBinEdges (not finite and strictly increasing), BadRows (a non-finite row
// start or end, or an EvenGrid step not finite and positive), BadGap (max_gap not positive),
// BadSize (a value count that does not match).
enum class GridError { None, BadBinEdges, BadRows, BadGap, BadSize };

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
// finite and positive, or a wrong value count) it reads as empty and error() says why.
// `row_count`/`bin_count` and `version` are named so, not rows/bins/revision, because the
// GridSource concept wants those as methods. Bump `version` after changing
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

    GridError error() const;
    bool ok() const { return error() == GridError::None; }
    std::size_t rows() const { return ok() ? row_count : 0; }
    std::size_t bins() const { return ok() ? bin_count : 0; }
    std::pair<double, double> row_extent(std::size_t r) const { return {x0 + double(r) * dx, x0 + double(r + 1) * dx}; }
    std::pair<double, double> bin_extent(std::size_t b) const { return {y0 + double(b) * dy, y0 + double(b + 1) * dy}; }
    float value(std::size_t r, std::size_t b) const { return values[r * bin_count + b]; }
    std::uint64_t revision() const { return version; }
};


// How rows end. Default: a row ends where the next starts (the last one a typical step after its
// start). `max_gap`: a row more than that far from the next ends a typical step after its start
// instead, leaving a gap. `max_gap` must be positive (infinity is fine) or the grid is rejected
// (BadGap). A lone row, or one with no gap to measure, is max_gap wide, or 1 data unit when
// max_gap is infinite: pass `row_ends` when 1 is not a sensible width for the axis (epoch
// nanoseconds). `row_ends` (one per row, in the caller's row order) overrides both;
// an end is clamped between its row's start and the next start.
struct GridOptions {
    std::vector<double> row_ends;
    double max_gap = std::numeric_limits<double>::infinity();
};

// Rows at explicit, possibly uneven times over bins with explicit edges. Immutable: an app that
// shares one with a plot (add_grid(shared_ptr)) changes it by assigning a new Grid, then
// notify()s the plot. Each constructed Grid has its own revision, so caches notice.
// `values` is row-major in the caller's row order; rows are sorted by start together with their
// values. Bin edges must be finite and strictly increasing: they are rejected, not sorted,
// because sorting edges would detach the values from their bins. A rejected grid is empty and
// error() says why. Rows with equal starts are kept: the earlier one is zero wide, and the pixel
// holding that start still reads both.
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
    std::uint64_t revision() const { return revision_; }

  private:
    std::uint64_t revision_ = 0;
    GridError error_ = GridError::None;
    std::vector<double> starts_;
    std::vector<double> ends_;
    std::vector<double> edges_;
    std::vector<float> values_;
};

// A waterfall's data: the last `history` rows of `bins` values, rows pushed from any thread.
// Row i (0 is the oldest) spans [x, x + dx] from the x it was pushed with, cut short at the next
// row's x, so rows never overlap. Bin b spans [y0 + b*dy, y0 + (b+1)*dy]. x must not decrease:
// stamp rows with a steady clock. A smaller x is raised to the previous one, so after a clock
// that jumps back every row piles up at the old x (zero wide) until the clock catches up.
// A grid with no bins, no history or a step not finite and positive is empty and push() refuses.
//
// Threads. push() keeps rows in order and, unless the UI falls behind, loses none: it stages the
// row in a small ring (`staging` rows) under a mutex held for one row copy, and never waits for
// the UI. drain(), called on the UI thread, swaps the staging ring out (O(1) under the lock) and
// appends its rows to the ring that rows(), value() and the resampler read, so those need no lock
// and must run on the thread that drains. If more than `staging` rows arrive between two drains
// (a burst, or a stalled UI), the oldest staged rows are overwritten (dropped() counts them).
// Pick `staging` for the rows pushed in one frame, with margin; the default 256 is a second of
// a 100 Hz source at 2x margin. It never exceeds `history`: older rows would be overwritten
// by the ring anyway. Memory: history + 2 x staging rows of floats; no allocation per push.
// Stop or join producers before destroying the grid.
// simplify: a mutex, not a lock-free queue: mpsc_queue allocates per row and cannot drop its
// oldest. A producer that must never touch a lock upgrades to an SPSC ring of fixed rows.
class LiveGrid {
  public:
    LiveGrid(std::size_t bins, std::size_t history, double dx, double y0 = 0.0, double dy = 1.0,
             std::size_t staging = 256);

    // Any thread. False (nothing staged) when `row` is not `bins` long or `x` is not finite.
    bool push(std::span<const float> row, double x);

    // UI thread. Moves staged rows into the ring; returns how many arrived.
    std::size_t drain();

    // Rows pushed and applied by drain() so far (not counting dropped ones): scroll decisions
    // compare it with an earlier value.
    std::uint64_t revision() const { return applied_; }
    // Rows applied since `revision`; 0 for a revision from the future.
    std::size_t appended_since(std::uint64_t revision) const { return applied_ > revision ? std::size_t(applied_ - revision) : 0; }
    // Staged rows overwritten before drain() saw them.
    std::uint64_t dropped() const;

    bool ok() const { return valid_; }
    std::size_t staging_capacity() const { return staging_; }
    // The rows the ring keeps, and the step a row spans: a plot follows the newest history x dx.
    std::size_t history() const { return history_; }
    double dx() const { return dx_; }
    std::size_t rows() const { return valid_ ? std::size_t(std::min<std::uint64_t>(applied_, history_)) : 0; }
    std::size_t bins() const { return valid_ ? bins_ : 0; }
    std::pair<double, double> row_extent(std::size_t r) const;
    std::pair<double, double> bin_extent(std::size_t b) const { return {y0_ + double(b) * dy_, y0_ + double(b + 1) * dy_}; }
    float value(std::size_t r, std::size_t b) const { return ring_.values[slot(r) * bins_ + b]; }

  private:
    struct Ring {
        std::vector<float> values;
        std::vector<double> xs;
        std::size_t head = 0;
        std::size_t count = 0;
    };

    std::size_t slot(std::size_t r) const { return (applied_ > history_ ? applied_ % history_ + r : r) % history_; }
    void append(const Ring& staged);

    std::size_t bins_;
    std::size_t history_;
    std::size_t staging_;
    double dx_;
    double y0_;
    double dy_;
    bool valid_;
    Ring ring_;
    std::uint64_t applied_ = 0;

    mutable std::mutex mutex_;
    Ring staged_;
    Ring spare_;
    double staged_last_x_ = -std::numeric_limits<double>::infinity();
    std::uint64_t dropped_ = 0;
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
    double tol;
};

// `map` with its plot area replaced by the w x h output pixels at the origin: pixel edges are
// then exact integers, with no float error from the plot's on-screen position.
PlotMapping pixel_mapping(const PlotMapping& map, std::size_t w, std::size_t h);

// The data interval [lo, hi) pixel `i` covers along `axis` in a pixel_mapping, via PlotMapping,
// and the tolerance that keeps rounding from pulling a neighbouring cell in: a millionth of the
// pixel, at least 4 ulps of the coordinates. NaN bounds when the mapping is degenerate.
Interval pixel_interval(const PlotMapping& pixel_map, GridAxis axis, std::size_t i);

// Pixel count of `extent`, 0 when it is not a usable size.
std::size_t pixel_count(float extent);

// First index in [from, count) for which `pred` holds, given that it holds from there on.
template <typename Pred>
std::size_t first_where(std::size_t from, std::size_t count, const Pred& pred)
{
    while (from < count) {
        const std::size_t m = from + (count - from) / 2;
        if (pred(m)) count = m; else from = m + 1;
    }
    return from;
}

// The cells of [0, count) a pixel reads: those overlapping it by more than the tolerance, plus
// the ones whose centre lies in it (so a cell thinner than the tolerance, which no pixel
// overlaps enough, still lands in exactly one pixel). Four binary searches.
template <typename Extent>
IndexRange cells_overlapping(std::size_t count, const Extent& extent, Interval iv)
{
    const std::size_t first = first_where(0, count, [&](std::size_t m) { return extent(m).second > iv.lo + iv.tol; });
    const std::size_t last = first_where(first, count, [&](std::size_t m) { return extent(m).first >= iv.hi - iv.tol; });
    const auto centre = [&](std::size_t m) { return 0.5 * (extent(m).first + extent(m).second); };
    const std::size_t c_first = first_where(0, count, [&](std::size_t m) { return centre(m) >= iv.lo; });
    const std::size_t c_last = first_where(c_first, count, [&](std::size_t m) { return centre(m) >= iv.hi; });
    if (first >= last) return {c_first, c_last};
    if (c_first >= c_last) return {first, last};
    return {std::min(first, c_first), std::max(last, c_last)};
}

// The cells of pixels [first, last) of `n` along `axis`.
template <typename Extent>
void fill_ranges(std::vector<IndexRange>& out, std::size_t n, std::size_t first, std::size_t last, std::size_t count,
                 const Extent& extent, const PlotMapping& pixel_map, GridAxis axis)
{
    out.resize(n);
    for (std::size_t i = first; i < last; ++i)
        out[i] = cells_overlapping(count, extent, pixel_interval(pixel_map, axis, i));
}

struct Accumulator {
    float max = -std::numeric_limits<float>::infinity();
    double sum = 0.0;
    std::size_t n = 0;

    void add(float v)
    {
        // -inf is data (silence in dB) and must reach the scale's floor; only NaN and +inf are gaps.
        if (std::isnan(v) || v == std::numeric_limits<float>::infinity()) return;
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

// The pixels [col0, col1) x [row0, row1) of an output, clamped to it; the default is all of it.
struct PixelWindow {
    std::size_t col0 = 0;
    std::size_t col1 = std::numeric_limits<std::size_t>::max();
    std::size_t row0 = 0;
    std::size_t row1 = std::numeric_limits<std::size_t>::max();
};

// One value per pixel of `out` (w x h, row-major, pixel row 0 at the top) covering the whole
// plot area of `map`. A pixel reduces the cells it overlaps (Max or Mean, counting -inf and
// ignoring NaN and +inf); NaN when it overlaps none or only gaps: outside the grid, an invalid
// grid. A pixel inside one cell takes that cell's value. Does nothing (returns 0) when `out`
// holds fewer than w x h values. Only the pixels in `window` are written (a strip of new rows);
// each gets exactly the value a full resample gives it. Returns how many cells it read, for
// tests and profiling.
// Cost: O(pixels) plus the cells covered, found by a binary search per pixel column and row, not
// per pixel. No allocation when `scratch` is reused.
// simplify: a pixel's Max or Mean walks all its cells, so a grid zoomed far out (1M rows in a
// pixel column) costs O(cells) per frame. Upgrade: a row-block pyramid per bin (the max over
// 2^k-row blocks for Max, the sum over them for Mean), built once per revision in the kind's cache
// and appended to for a LiveGrid, making a texel's reduction O(bins covered x log rows).
std::size_t resample(const GridSource auto& g, const PlotMapping& map, GridOrientation o, Reduce reduce,
                     std::span<float> out, Width w, Height h, GridScratch* scratch = nullptr, PixelWindow window = {})
{
    using namespace grid_detail;
    const std::size_t nw = pixel_count(w.raw());
    const std::size_t nh = pixel_count(h.raw());
    if (nw == 0 || nh == 0 || out.size() < nw * nh) return 0;
    const std::size_t c0 = std::min(window.col0, nw), c1 = std::min(window.col1, nw);
    const std::size_t r0 = std::min(window.row0, nh), r1 = std::min(window.row1, nh);
    GridScratch local;
    GridScratch& s = scratch ? *scratch : local;
    const PlotMapping pm = pixel_mapping(map, nw, nh);
    const std::size_t rows = g.rows();
    const std::size_t bins = g.bins();
    const auto row_ext = [&](std::size_t r) { return std::pair<double, double>(g.row_extent(r)); };
    const auto bin_ext = [&](std::size_t b) { return std::pair<double, double>(g.bin_extent(b)); };
    const bool time_x = o == GridOrientation::TimeX;
    if (time_x) {
        fill_ranges(s.columns, nw, c0, c1, rows, row_ext, pm, GridAxis::X);
        fill_ranges(s.pixel_rows, nh, r0, r1, bins, bin_ext, pm, GridAxis::Y);
    } else {
        fill_ranges(s.columns, nw, c0, c1, bins, bin_ext, pm, GridAxis::X);
        fill_ranges(s.pixel_rows, nh, r0, r1, rows, row_ext, pm, GridAxis::Y);
    }
    std::size_t visited = 0;
    for (std::size_t py = r0; py < r1; ++py) {
        const IndexRange ys = s.pixel_rows[py];
        for (std::size_t px = c0; px < c1; ++px) {
            const IndexRange xs = s.columns[px];
            Accumulator acc;
            if (time_x)
                for (std::size_t ix = xs.first; ix < xs.last; ++ix)
                    for (std::size_t iy = ys.first; iy < ys.last; ++iy) acc.add(g.value(ix, iy));
            else
                for (std::size_t iy = ys.first; iy < ys.last; ++iy)
                    for (std::size_t ix = xs.first; ix < xs.last; ++ix) acc.add(g.value(iy, ix));
            visited += xs.size() * ys.size();
            out[py * nw + px] = acc.result(reduce);
        }
    }
    return visited;
}

}  // namespace prism::plot
