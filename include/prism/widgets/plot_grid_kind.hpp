#pragma once
#include <prism/widgets/plot_colormap.hpp>
#include <prism/widgets/plot_grid.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <array>
#include <vector>

// The grid graph kind: a spectrogram or waterfall drawn as one image the size of the plot,
// resampled from the grid (plot_grid.hpp) and coloured (plot_colormap.hpp), with a colour bar in
// the plot's right margin. Added to a plot by KindLayer::add_grid.
namespace prism::plot {

// How a grid is drawn. The formatters print the hover tooltip ("x — y: value", x and y on the
// plot's axes) and the colour bar's labels; empty: x as the plot's x ticks (else plain), y plain,
// values "{:.3g}" (+ " dB" when scale is Log).
struct GridStyle {
    ColorMap map = ColorMap::Viridis;
    ValueScale scale{};
    Reduce reduce = Reduce::Max;
    GridOrientation orientation = GridOrientation::TimeX;
    bool color_bar = true;
    std::function<std::string(double)> x_format{}, y_format{}, value_format{};
};

// The texels of a grid's cached image, one per screen pixel: column i covers data x
// [x0 + i x_step, x0 + (i+1) x_step], row j covers data y [y_top - (j+1) y_step, y_top - j y_step].
// One texel larger than the plot each way, so it still covers the plot when drawn up to a pixel
// before its top-left corner: a live grid scrolls the lattice by whole texels and the image is
// drawn offset by the fraction left over, so new rows never need a full resample.
struct GridLattice {
    double x0 = 0.0;
    double x_step = 0.0;
    double y_top = 0.0;
    double y_step = 0.0;
    std::size_t cols = 0;
    std::size_t rows = 0;
    bool usable() const { return cols > 0 && rows > 0; }
    // The texels as a plot of cols x rows pixels at the origin: what resample() reads.
    PlotMapping mapping() const;
};

// What a grid kind keeps between frames.
struct GridDrawCache {
    GridLattice lattice;
    std::vector<float> values;            // per texel, row-major: what resample() wrote
    std::vector<std::uint32_t> rgba;      // per texel: values coloured
    GridScratch scratch;
    RowPyramid pyramid;                   // for a grid zoomed far out
    // Images take turns: the most recently written one nobody else holds is rewritten in place
    // (Image::rewrite). Earlier frames hold theirs: on the frame runtime up to three while the
    // grid draws (the one the render thread draws, the one shown, the old lists of the slot
    // being rebuilt), so four images make a steady state with no allocation. An image is made
    // only when all are held, or before the pool fills. `pending`: the rows changed since that
    // image was last written, which its next rewrite marks dirty.
    struct Buffer {
        std::shared_ptr<const Image> image;
        std::pair<int, int> pending{0, 0};
    };
    std::array<Buffer, 4> buffers;
    std::size_t shown = 0;                // the buffer drawn
    std::array<std::size_t, 4> written{0, 1, 2, 3};   // the buffers, most recent write first
    const std::shared_ptr<const Image>& image() const { return buffers[shown].image; }
    std::shared_ptr<const Image> gradient;   // the colour bar's map, 1 x 256
    std::pair<float, float> range{0.f, 1.f};  // in the displayed unit (dB for Log)
    std::uint64_t revision = 0;           // the source's when the texels were last brought up to date
    bool valid = false;
    Point image_at{};                     // texel (0, 0)'s top-left, plot-local pixels
    std::size_t images_made = 0;          // counters for tests and profiling
    std::size_t cells_read = 0;           // in the last draw
    bool scrolled = false;                // the last draw kept the texels (no full resample)
};

// What changed in a source since the cache last read it. `known`: only rows were appended (none
// when `appended` is 0), else everything is resampled.
struct GridChange {
    std::uint64_t revision = 0;
    bool known = false;
    std::size_t appended = 0;
    double lead_start = 0.0;     // start of the row before the new ones: its end may have moved
    double oldest_start = 0.0;   // start of the oldest row still held: older ones may be gone
};

// What a draw brings up to date along the scroll axis (x for TimeX, y for FrequencyX): all of
// it (`full`), nothing (`none`), or the texels [0, head) and [tail, n) after shifting the others
// by `shift` texels.
struct GridPlan {
    bool full = true;
    bool none = false;
    long shift = 0;
    std::size_t head = 0;
    std::size_t tail = 0;
};

namespace grid_detail {

// The lattice of a fresh image for `local_map` (plot area at the origin); not usable() when the
// plot or its ranges are degenerate.
GridLattice fresh_lattice(const PlotMapping& local_map);
// Decides what to resample, moves the cache's lattice and shifts its texels accordingly.
GridPlan plan_update(GridDrawCache& cache, const PlotMapping& local_map, GridOrientation o, const GridChange& change);
// The windows of `plan` (all texels when full) in resample() terms; an unused one is empty.
std::array<PixelWindow, 2> windows(const GridPlan& plan, const GridLattice& lattice, GridOrientation o);
// Colours the texels and makes the image.
void finish_image(GridDrawCache& cache, const GridPlan& plan, const GridStyle& style, GridOrientation o);
void draw_image(DrawList& dl, const GridDrawCache& cache);

std::shared_ptr<const Image> gradient_image(ColorMap map);
Width color_bar_width(const GridStyle& style, const TextMeasurer* m);
// `map` in canvas coordinates; the bar sits right of the plot area.
void draw_color_bar(DrawList& dl, const PlotMapping& map, const Theme& t, const GridStyle& style,
                    const GridDrawCache& cache);
std::string describe_cell(const CellHit& c, const GridStyle& style, const AxisFormat& x_axis_format,
                          const AxisFormat& y_axis_format = {});

// The index of the cell of [0, count) whose extent holds v.
template <typename Extent>
std::optional<std::size_t> cell_at(std::size_t count, const Extent& extent, double v)
{
    const std::size_t i = first_where(0, count, [&](std::size_t m) { return extent(m).second > v; });
    if (i >= count || !(extent(i).first <= v)) return std::nullopt;
    return i;
}

}  // namespace grid_detail

// The grid kind over a source the plot shares with the app (a LiveGrid it pushes into).
template <GridSource S>
struct GridKind {
    std::shared_ptr<const S> source;
    GridStyle style;

    static constexpr bool lanes = false;
    using Cache = GridDrawCache;

    // x from the row extents, y from the bin extents (swapped for FrequencyX). A live grid
    // (history() and dx()) fits the newest history rows, so its view follows them.
    std::optional<BothAxisFit> fit() const
    {
        const S& g = *source;
        if (g.rows() == 0 || g.bins() == 0) return std::nullopt;
        AxisRange time{g.row_extent(0).first, g.row_extent(g.rows() - 1).second, true};
        if constexpr (requires { g.history(); g.dx(); }) time.min = time.max - double(g.history()) * g.dx();
        AxisRange bins{g.bin_extent(0).first, g.bin_extent(g.bins() - 1).second, true};
        for (AxisRange* r : {&time, &bins})
            if (!(r->max > r->min)) *r = AxisRange{r->min - 0.5, r->min + 0.5, true};
        return style.orientation == GridOrientation::TimeX ? BothAxisFit{time, bins} : BothAxisFit{bins, time};
    }

    std::uint64_t revision() const { return source->revision(); }

    void draw(DrawList& dl, const PlotMapping& map, const Theme&, Cache& cache) const
    {
        if (source->rows() == 0 || source->bins() == 0) {   // nothing yet (a live grid before its first row)
            cache.valid = false;
            return;
        }
        const GridPlan plan = grid_detail::plan_update(cache, map, style.orientation, change(cache));
        cache.scrolled = !plan.full;
        cache.cells_read = 0;
        if (!plan.none) {
            const PlotMapping texels = cache.lattice.mapping();
            for (const PixelWindow& w : grid_detail::windows(plan, cache.lattice, style.orientation))
                cache.cells_read += resample(*source, texels, style.orientation, style.reduce, cache.values,
                                             Width{float(cache.lattice.cols)}, Height{float(cache.lattice.rows)},
                                             &cache.scratch, w, &cache.pyramid);
            grid_detail::finish_image(cache, plan, style, style.orientation);
        }
        if (style.color_bar && !cache.gradient) cache.gradient = grid_detail::gradient_image(style.map);
        grid_detail::draw_image(dl, cache);
    }

    std::optional<CellHit> hit(const PlotMapping& map, Point p) const
    {
        const S& g = *source;
        const auto [px, py] = map.to_data(p);
        const bool time_x = style.orientation == GridOrientation::TimeX;
        const auto row_ext = [&](std::size_t r) { return std::pair<double, double>(g.row_extent(r)); };
        const auto bin_ext = [&](std::size_t b) { return std::pair<double, double>(g.bin_extent(b)); };
        const auto row = grid_detail::cell_at(g.rows(), row_ext, time_x ? px : py);
        const auto bin = grid_detail::cell_at(g.bins(), bin_ext, time_x ? py : px);
        if (!row || !bin) return std::nullopt;
        const float v = g.value(*row, *bin);
        if (!std::isfinite(v)) return std::nullopt;
        const auto [r0, r1] = row_ext(*row);
        const auto [b0, b1] = bin_ext(*bin);
        CellHit h{.row = *row, .bin = *bin, .value = v, .pointer_x = px, .pointer_y = py};
        std::tie(h.x0, h.x1, h.y0, h.y1) = time_x ? std::tuple{r0, r1, b0, b1} : std::tuple{b0, b1, r0, r1};
        return h;
    }

    std::string describe(const KindHit& h, const AxisFormat& x_axis_format = {}, const AxisFormat& y_axis_format = {}) const
    {
        const auto* c = std::get_if<CellHit>(&h);
        return c ? grid_detail::describe_cell(*c, style, x_axis_format, y_axis_format) : std::string{};
    }

    Width right_margin(const TextMeasurer* m) const
    {
        return style.color_bar ? grid_detail::color_bar_width(style, m) : Width{0.f};
    }

    void draw_margin(DrawList& dl, const PlotMapping& map, const Theme& t, const Cache& cache) const
    {
        if (style.color_bar && cache.valid) grid_detail::draw_color_bar(dl, map, t, style, cache);
    }

  private:
    GridChange change(const Cache& cache) const
    {
        const S& g = *source;
        GridChange c{.revision = g.revision()};
        if (!cache.valid) return c;
        if (c.revision == cache.revision) {
            c.known = true;
            return c;
        }
        if constexpr (requires { g.appended_since(cache.revision); }) {
            const std::size_t n = g.appended_since(cache.revision);
            const std::size_t rows = g.rows();
            if (n == 0 || n >= rows) return c;
            c.known = true;
            c.appended = n;
            c.lead_start = g.row_extent(rows - n - 1).first;
            c.oldest_start = g.row_extent(0).first;
        }
        return c;
    }
};

}  // namespace prism::plot
