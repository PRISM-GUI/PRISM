#include <prism/widgets/plot_grid.hpp>
#include <algorithm>
#include <atomic>
#include <numeric>

namespace prism::plot {

GridError EvenGrid::error() const
{
    const bool steps = std::isfinite(x0) && std::isfinite(y0) && std::isfinite(dx) && dx > 0.0
                       && std::isfinite(dy) && dy > 0.0;
    const bool sized = bin_count == 0 ? values.empty()
                                      : values.size() % bin_count == 0 && values.size() / bin_count == row_count;
    if (!steps) return GridError::BadRows;
    return sized ? GridError::None : GridError::BadSize;
}

namespace {

bool all_finite(const std::vector<double>& v) { return std::ranges::all_of(v, [](double d) { return std::isfinite(d); }); }

bool strictly_increasing(const std::vector<double>& v) { return std::ranges::adjacent_find(v, std::greater_equal<>{}) == v.end(); }

GridError check(const std::vector<double>& starts, const std::vector<double>& edges,
                const std::vector<float>& values, const GridOptions& o)
{
    if (edges.size() < 2 || !all_finite(edges) || !strictly_increasing(edges)) return GridError::BadBinEdges;
    if (!all_finite(starts) || !all_finite(o.row_ends)) return GridError::BadRows;
    if (!(o.max_gap > 0.0)) return GridError::BadGap;
    const bool ends_sized = o.row_ends.empty() || o.row_ends.size() == starts.size();
    if (!ends_sized || values.size() != starts.size() * (edges.size() - 1)) return GridError::BadSize;
    return GridError::None;
}

std::vector<std::size_t> order_by_start(const std::vector<double>& starts)
{
    std::vector<std::size_t> order(starts.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, {}, [&](std::size_t i) { return starts[i]; });
    return order;
}

template <typename T>
std::vector<T> permuted(const std::vector<T>& v, const std::vector<std::size_t>& order, std::size_t stride)
{
    std::vector<T> out;
    out.reserve(v.size());
    for (std::size_t i : order) out.insert(out.end(), v.begin() + i * stride, v.begin() + (i + 1) * stride);
    return out;
}

// The step typical rows have: the median of the gaps no larger than max_gap, 1 for a single row.
double typical_step(const std::vector<double>& starts, double max_gap)
{
    std::vector<double> steps;
    for (std::size_t i = 1; i < starts.size(); ++i)
        if (const double d = starts[i] - starts[i - 1]; d > 0.0 && d <= max_gap) steps.push_back(d);
    if (steps.empty()) return std::isfinite(max_gap) ? max_gap : 1.0;
    std::ranges::nth_element(steps, steps.begin() + steps.size() / 2);
    return steps[steps.size() / 2];
}

std::vector<double> ends_from_gaps(const std::vector<double>& starts, double max_gap)
{
    const double step = typical_step(starts, max_gap);
    std::vector<double> ends(starts.size());
    for (std::size_t i = 0; i < starts.size(); ++i) {
        const bool has_next = i + 1 < starts.size();
        ends[i] = has_next && starts[i + 1] - starts[i] <= max_gap ? starts[i + 1] : starts[i] + step;
    }
    return ends;
}

// The explicit ends are in the caller's order: permute them like the starts, then keep each
// between its start and the next start, so extents never decrease.
void clamp_ends(std::vector<double>& ends, const std::vector<double>& starts)
{
    for (std::size_t i = 0; i < ends.size(); ++i) {
        const double next = i + 1 < ends.size() ? starts[i + 1] : std::numeric_limits<double>::infinity();
        ends[i] = std::clamp(ends[i], starts[i], next);
    }
}

std::uint64_t next_revision()
{
    static std::atomic<std::uint64_t> last{0};
    return last.fetch_add(1, std::memory_order_relaxed) + 1;
}

}  // namespace

Grid::Grid(std::vector<double> row_starts, std::vector<double> bin_edges, std::vector<float> values,
           GridOptions options)
    : revision_(next_revision()), error_(check(row_starts, bin_edges, values, options))
{
    if (!ok()) return;
    const auto order = order_by_start(row_starts);
    const std::size_t stride = bin_edges.size() - 1;
    starts_ = permuted(row_starts, order, 1);
    values_ = permuted(values, order, stride);
    edges_ = std::move(bin_edges);
    if (options.row_ends.empty()) {
        ends_ = ends_from_gaps(starts_, options.max_gap);
    } else {
        ends_ = permuted(options.row_ends, order, 1);
        clamp_ends(ends_, starts_);
    }
}

LiveGrid::LiveGrid(std::size_t bins, std::size_t history, double dx, double y0, double dy, std::size_t staging)
    : bins_(bins), history_(history), staging_(std::min(history, std::max<std::size_t>(staging, 1))), dx_(dx),
      y0_(y0), dy_(dy),
      valid_(bins > 0 && history > 0 && std::isfinite(dx) && dx > 0.0 && std::isfinite(y0) && std::isfinite(dy) && dy > 0.0)
{
    if (!valid_) return;
    const auto size_ring = [&](Ring& r, std::size_t rows) {
        r.values.assign(rows * bins_, 0.f);
        r.xs.assign(rows, 0.0);
    };
    size_ring(ring_, history_);
    size_ring(staged_, staging_);
    size_ring(spare_, staging_);
}

bool LiveGrid::push(std::span<const float> row, double x)
{
    if (!valid_ || row.size() != bins_ || !std::isfinite(x)) return false;
    const std::lock_guard lock(mutex_);
    x = std::max(x, staged_last_x_);
    staged_last_x_ = x;
    const bool full = staged_.count == staging_;
    const std::size_t s = (staged_.head + staged_.count) % staging_;
    std::ranges::copy(row, staged_.values.begin() + std::ptrdiff_t(s * bins_));
    staged_.xs[s] = x;
    if (full) {
        staged_.head = (staged_.head + 1) % staging_;
        ++dropped_;
    } else {
        ++staged_.count;
    }
    return true;
}

void LiveGrid::append(const Ring& staged)
{
    for (std::size_t i = 0; i < staged.count; ++i) {
        const std::size_t from = (staged.head + i) % staging_;
        const std::size_t to = applied_ % history_;
        const auto first = staged.values.begin() + std::ptrdiff_t(from * bins_);
        std::copy(first, first + std::ptrdiff_t(bins_), ring_.values.begin() + std::ptrdiff_t(to * bins_));
        ring_.xs[to] = staged.xs[from];
        ++applied_;
    }
}

std::size_t LiveGrid::drain()
{
    if (!valid_) return 0;
    {
        const std::lock_guard lock(mutex_);
        std::swap(staged_, spare_);
    }
    const std::size_t n = spare_.count;
    append(spare_);
    spare_.head = 0;
    spare_.count = 0;
    return n;
}

std::uint64_t LiveGrid::dropped() const
{
    const std::lock_guard lock(mutex_);
    return dropped_;
}

std::pair<double, double> LiveGrid::row_extent(std::size_t r) const
{
    const double x = ring_.xs[slot(r)];
    const double next = r + 1 < rows() ? ring_.xs[slot(r + 1)] : std::numeric_limits<double>::infinity();
    return {x, std::min(x + dx_, next)};
}

void RowPyramid::start(std::size_t bins, std::size_t capacity, Reduce reduce, std::uint64_t first_row)
{
    bins_ = bins;
    capacity_ = capacity;
    reduce_ = reduce;
    end_ = first_row;
    seen_ = true;
    levels_.clear();
    for (std::size_t rows = first_block; rows <= capacity; rows *= 4)
        levels_.push_back({.rows = rows, .slots = capacity / rows + 1, .max = {}, .sum = {}, .count = {}});
}

void RowPyramid::load(const Level& l, std::uint64_t block, std::size_t bin, grid_detail::Accumulator& acc) const
{
    const std::size_t at = std::size_t(block % l.slots) * bins_ + bin;
    if (reduce_ == Reduce::Max) {
        if (std::isnan(l.max[at])) return;
        acc.max = std::fmax(acc.max, l.max[at]);
        ++acc.n;
    } else {
        acc.sum += l.sum[at];
        acc.n += l.count[at];
    }
}

void RowPyramid::store(Level& l, std::uint64_t block)
{
    const std::size_t first = std::size_t(block % l.slots) * bins_;
    if (reduce_ == Reduce::Max) {
        l.max.resize(l.slots * bins_);
        for (std::size_t b = 0; b < bins_; ++b) l.max[first + b] = line_[b].result(Reduce::Max);
        return;
    }
    l.sum.resize(l.slots * bins_);
    l.count.resize(l.slots * bins_);
    for (std::size_t b = 0; b < bins_; ++b) {
        l.sum[first + b] = line_[b].sum;
        l.count[first + b] = std::uint32_t(line_[b].n);
    }
}

namespace grid_detail {

std::size_t pixel_count(float extent)
{
    return std::isfinite(extent) && extent >= 1.f && extent < 1e6f ? std::size_t(extent) : 0;
}

PlotMapping pixel_mapping(const PlotMapping& map, std::size_t w, std::size_t h)
{
    PlotMapping m = map;
    m.plot_area = Rect{Point{X{0.f}, Y{0.f}}, Size{Width{float(w)}, Height{float(h)}}};
    return m;
}

Interval pixel_interval(const PlotMapping& pixel_map, GridAxis axis, std::size_t i)
{
    const auto edge = [&](std::size_t k) {
        const auto [dx, dy] = pixel_map.to_data(Point{X{float(k)}, Y{float(k)}});
        return axis == GridAxis::X ? dx : dy;
    };
    const double a = edge(i);
    const double b = edge(i + 1);
    const double lo = std::min(a, b);
    const double hi = std::max(a, b);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    if (!std::isfinite(lo) || !std::isfinite(hi)) return {nan, nan, nan};
    const double magnitude = std::max(std::abs(lo), std::abs(hi));
    const double ulp = std::nextafter(magnitude, std::numeric_limits<double>::infinity()) - magnitude;
    return {lo, hi, std::max(1e-6 * (hi - lo), 4.0 * ulp)};
}

}  // namespace grid_detail

}  // namespace prism::plot
