#include <prism/widgets/plot_grid_kind.hpp>
#include <prism/widgets/plot_powers.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace prism::plot {

PlotMapping GridLattice::mapping() const
{
    return PlotMapping{AxisRange{x0, x0 + double(cols) * x_step, false},
                       AxisRange{y_top - double(rows) * y_step, y_top, false},
                       Rect{Point{X{0.f}, Y{0.f}}, Size{Width{float(cols)}, Height{float(rows)}}}};
}

namespace grid_detail {

namespace {

constexpr double same_step = 1e-6;   // relative: texel steps this close keep the lattice
constexpr double whole = 1e-4;       // texels: a shift this close to a whole number counts as whole
constexpr float bar_gap = 8.f;       // from the plot's right edge to the colour bar
constexpr float bar_width = 12.f;

bool same(double a, double b) { return std::abs(a - b) <= same_step * std::abs(b); }

// One screen axis of the lattice: data at the plot's start edge (left, or top), the data at
// texel 0's start edge, the signed data step per texel along the screen direction, texel count.
struct ScreenAxis {
    double at;
    double origin;
    double step;
    std::size_t n;
};

ScreenAxis x_axis(const PlotMapping& map, const GridLattice& l) { return {map.x_range.min, l.x0, l.x_step, l.cols}; }
ScreenAxis y_axis(const PlotMapping& map, const GridLattice& l) { return {map.y_range.max, l.y_top, -l.y_step, l.rows}; }

double texels_to_plot(const ScreenAxis& a) { return (a.at - a.origin) / a.step; }

// The texel holding data v, clamped a little outside [0, n) so it stays a small integer.
long texel_of(const ScreenAxis& a, double v)
{
    const double t = std::floor((v - a.origin) / a.step);
    if (std::isnan(t)) return -2;
    return long(std::clamp(t, -2.0, double(a.n) + 2.0));
}

std::size_t clamped(long i, std::size_t n) { return std::size_t(std::clamp(i, 0L, long(n))); }

// Newer rows sit at higher texels when the step is positive (x), lower ones when negative (y).
// A texel of margin either way: the cells overlapping a texel edge by less than resample()'s
// tolerance land in the neighbour.
void mark_lead(GridPlan& p, const ScreenAxis& a, double v)
{
    const long i = texel_of(a, v);
    if (a.step > 0.0) p.tail = std::min(p.tail, clamped(i - 1, a.n));
    else p.head = std::max(p.head, clamped(i + 2, a.n));
}

void mark_far(GridPlan& p, const ScreenAxis& a, double v)
{
    const long i = texel_of(a, v);
    if (a.step > 0.0) p.head = std::max(p.head, clamped(i + 2, a.n));
    else p.tail = std::min(p.tail, clamped(i - 1, a.n));
}

// Texels to resample after moving the lattice `k` texels: the ones shifted in from outside, and
// when rows were appended, those of the rows that changed (the new ones and the one before) and
// of the rows the source dropped (its oldest).
GridPlan scroll_window(const ScreenAxis& moved, long k, const GridChange& ch)
{
    GridPlan p{.full = false, .shift = k, .head = 0, .tail = moved.n};
    if (k > 0) p.tail = moved.n - std::size_t(k);
    if (k < 0) p.head = std::size_t(-k);
    if (ch.appended > 0) {
        mark_lead(p, moved, ch.lead_start);
        mark_far(p, moved, ch.oldest_start);
    }
    if (p.head >= p.tail) p.tail = p.head = moved.n;
    return p;
}

// The plan when the cached texels can be kept (shifted along the scroll axis), else nullopt.
std::optional<GridPlan> keep_plan(GridDrawCache& c, const GridLattice& fresh, const PlotMapping& map, bool time_x,
                                  const GridChange& ch)
{
    if (!c.valid || !ch.known || fresh.cols != c.lattice.cols || fresh.rows != c.lattice.rows) return std::nullopt;
    if (!same(fresh.x_step, c.lattice.x_step) || !same(fresh.y_step, c.lattice.y_step)) return std::nullopt;
    const ScreenAxis cross = time_x ? y_axis(map, c.lattice) : x_axis(map, c.lattice);
    if (!(std::abs(texels_to_plot(cross)) <= whole)) return std::nullopt;
    ScreenAxis scroll = time_x ? x_axis(map, c.lattice) : y_axis(map, c.lattice);
    const double u = texels_to_plot(scroll);
    if (!(std::abs(u) < double(scroll.n))) return std::nullopt;
    const long k = long(std::floor(u + whole));
    if (k == 0 && ch.appended == 0) return GridPlan{.full = false, .none = true};
    scroll.origin += double(k) * scroll.step;
    (time_x ? c.lattice.x0 : c.lattice.y_top) = scroll.origin;
    return scroll_window(scroll, k, ch);
}

template <typename T>
void shift_columns(std::vector<T>& v, std::size_t cols, std::size_t rows, long k)
{
    for (std::size_t r = 0; r < rows; ++r) {
        const auto row = v.begin() + std::ptrdiff_t(r * cols);
        if (k > 0) std::copy(row + k, row + std::ptrdiff_t(cols), row);
        else std::copy_backward(row, row + std::ptrdiff_t(cols) + k, row + std::ptrdiff_t(cols));
    }
}

template <typename T>
void shift_rows(std::vector<T>& v, std::size_t cols, long k)
{
    const std::ptrdiff_t by = std::ptrdiff_t(k) * std::ptrdiff_t(cols);
    if (k > 0) std::copy(v.begin() + by, v.end(), v.begin());
    else std::copy_backward(v.begin(), v.end() + by, v.end());
}

// Texel i now shows what texel i + k showed.
void shift_texels(GridDrawCache& c, long k, bool time_x)
{
    if (k == 0) return;
    if (time_x) {
        shift_columns(c.values, c.lattice.cols, c.lattice.rows, k);
        shift_columns(c.rgba, c.lattice.cols, c.lattice.rows, k);
    } else {
        shift_rows(c.values, c.lattice.cols, k);
        shift_rows(c.rgba, c.lattice.cols, k);
    }
}

Point image_offset(const GridLattice& l, const PlotMapping& map)
{
    const double px_x = (map.x_range.max - map.x_range.min) / map.plot_area.extent.w.raw();
    const double px_y = (map.y_range.max - map.y_range.min) / map.plot_area.extent.h.raw();
    return Point{map.plot_area.origin.x + DX{float((l.x0 - map.x_range.min) / px_x)},
                 map.plot_area.origin.y + DY{float((map.y_range.max - l.y_top) / px_y)}};
}

void colorize_window(GridDrawCache& c, const PixelWindow& w, const GridStyle& s)
{
    const std::size_t cols = c.lattice.cols;
    const std::size_t c0 = std::min(w.col0, cols), c1 = std::min(w.col1, cols);
    const std::size_t r1 = std::min(w.row1, c.lattice.rows);
    if (c0 >= c1) return;
    for (std::size_t r = std::min(w.row0, r1); r < r1; ++r)
        colorize(std::span<const float>(c.values).subspan(r * cols + c0, c1 - c0), s.scale, c.range, s.map,
                 std::span<std::uint32_t>(c.rgba).subspan(r * cols + c0, c1 - c0));
}

// The image rows this frame changed: all of them, unless only strips of rows were recoloured in
// place (a waterfall whose view stayed put).
std::pair<int, int> changed_rows(const GridDrawCache& c, const GridPlan& plan, bool recoloured_all, GridOrientation o)
{
    const int rows = int(c.lattice.rows);
    if (recoloured_all || plan.full || plan.shift != 0 || o == GridOrientation::TimeX) return {0, rows};
    const int head = int(plan.head), tail = int(plan.tail);
    return {head > 0 ? 0 : tail, tail < rows ? rows : head};
}

std::pair<int, int> merged(std::pair<int, int> a, std::pair<int, int> b)
{
    if (a.first >= a.second) return b;
    if (b.first >= b.second) return a;
    return {std::min(a.first, b.first), std::max(a.second, b.second)};
}

bool fits(const std::shared_ptr<const Image>& img, const GridLattice& l)
{
    return img && img->width() == int(l.cols) && img->height() == int(l.rows) && img->format() == PixelFormat::rgba8888;
}

void copy_rows(std::span<std::uint8_t> px, const std::vector<std::uint32_t>& rgba, std::size_t cols,
               std::pair<int, int> rows)
{
    const std::size_t row_bytes = cols * sizeof(std::uint32_t);
    for (int r = rows.first; r < rows.second; ++r)
        std::memcpy(px.data() + std::size_t(r) * row_bytes, rgba.data() + std::size_t(r) * cols, row_bytes);
}

std::shared_ptr<const Image> new_image(GridDrawCache& c)
{
    std::vector<std::uint8_t> bytes(c.rgba.size() * sizeof(std::uint32_t));
    std::memcpy(bytes.data(), c.rgba.data(), bytes.size());
    auto img = Image::from_rgba(int(c.lattice.cols), int(c.lattice.rows), std::move(bytes));
    if (!img) return nullptr;
    ++c.images_made;
    return *img;
}

// `i` was just written: it becomes the most recent.
void to_front(std::array<std::size_t, 4>& w, std::size_t i)
{
    for (std::size_t k = 0; k < w.size(); ++k)
        if (w[k] == i) {
            for (std::size_t j = k; j-- > 0;) w[j + 1] = w[j];
            w[0] = i;
            return;
        }
}

// Shows the texels: rewrites in place the most recently written image nobody else holds (dirty:
// the rows changed since it was last written), else makes one (the first frames, a resize, every
// image held). The newest first keeps the rotation short: with one earlier frame held, two
// images alternate and are never idle two frames, so the backend's textures survive.
// simplify: the texels are logical pixels; at 2x they are upscaled (filtered) by the backend.
// One texel per device pixel needs the device scale in the canvas, which the widget tree does
// not pass down yet.
void show_texels(GridDrawCache& c, std::pair<int, int> changed)
{
    for (auto& b : c.buffers) b.pending = merged(b.pending, changed);
    for (std::size_t k = 0; k < c.written.size(); ++k) {
        const std::size_t i = c.written[k];
        GridDrawCache::Buffer& b = c.buffers[i];
        if (!fits(b.image, c.lattice)) continue;
        const bool wrote = Image::rewrite(b.image, b.pending.first, b.pending.second, [&](std::span<std::uint8_t> px) {
            copy_rows(px, c.rgba, c.lattice.cols, b.pending);
        });
        if (!wrote) continue;
        to_front(c.written, i);
        b.pending = {0, 0};
        c.shown = i;
        return;
    }
    const auto unfit = std::ranges::find_if(c.buffers, [&](const auto& b) { return !fits(b.image, c.lattice); });
    const std::size_t spare = unfit != c.buffers.end() ? std::size_t(unfit - c.buffers.begin()) : (c.shown + 1) % c.buffers.size();
    c.buffers[spare] = {new_image(c), {0, 0}};
    to_front(c.written, spare);
    c.shown = spare;
}

std::string value_text(const GridStyle& s, double v)
{
    if (s.scale.kind == ValueScale::Log10) return s.value_format ? s.value_format(std::pow(10.0, v)) : power_text(v);
    if (s.value_format) return s.value_format(v);
    return fmt::format("{:.3g}", v) + (s.scale.kind == ValueScale::Log ? " dB" : "");
}

TickList bar_ticks(const GridStyle& s, double lo, double hi, int most)
{
    return s.scale.kind == ValueScale::Log10 ? power_ticks(lo, hi, most).at : nice_ticks(lo, hi, most);
}

// The values the colour bar's labels are measured with: its ticks when the range is fixed,
// else wide values of the kind the auto range gives.
TickList probe_values(const GridStyle& s)
{
    if (const auto fixed = s.scale.fixed_range()) return bar_ticks(s, fixed->first, fixed->second, 6);
    if (s.scale.kind == ValueScale::Log10) return {std::log10(8.88e-12)};
    if (s.scale.kind == ValueScale::Log) return {-188.0, -0.888};
    return {-8.88e8, -0.000888};
}

// While a grid scrolls, the robust range moves a little with every row: following it each time
// would recolour the whole image, and make the colours shimmer.
bool close_enough(std::pair<float, float> a, std::pair<float, float> b)
{
    const float slack = 0.1f * (b.second - b.first);
    return std::abs(a.first - b.first) <= slack && std::abs(a.second - b.second) <= slack;
}

std::pair<float, float> next_range(const GridDrawCache& c, const GridPlan& plan, const ValueScale& scale)
{
    const auto range = value_range(c.values, scale);
    const bool keep = !plan.full && !scale.fixed() && !scale.exact && close_enough(range, c.range);
    return keep ? c.range : range;
}

}  // namespace

GridLattice fresh_lattice(const PlotMapping& map)
{
    const double w = map.plot_area.extent.w.raw();
    const double h = map.plot_area.extent.h.raw();
    if (!(w >= 1.0) || !(h >= 1.0)) return {};
    const std::size_t cols = pixel_count(float(std::ceil(w) + 1.0));
    const std::size_t rows = pixel_count(float(std::ceil(h) + 1.0));
    const double x_step = (map.x_range.max - map.x_range.min) / w;
    const double y_step = (map.y_range.max - map.y_range.min) / h;
    const bool steps = std::isfinite(x_step) && x_step > 0.0 && std::isfinite(y_step) && y_step > 0.0;
    if (!steps || !std::isfinite(map.x_range.min) || !std::isfinite(map.y_range.max)) return {};
    return GridLattice{map.x_range.min, x_step, map.y_range.max, y_step, cols, rows};
}

GridPlan plan_update(GridDrawCache& c, const PlotMapping& map, GridOrientation o, const GridChange& ch)
{
    const GridLattice fresh = fresh_lattice(map);
    if (!fresh.usable()) {
        c.valid = false;
        return GridPlan{.full = false, .none = true};
    }
    const bool time_x = o == GridOrientation::TimeX;
    std::optional<GridPlan> plan = keep_plan(c, fresh, map, time_x, ch);
    if (plan) {
        shift_texels(c, plan->shift, time_x);
    } else {
        plan = GridPlan{};
        c.lattice = fresh;
        c.values.resize(fresh.cols * fresh.rows);
        c.rgba.resize(fresh.cols * fresh.rows);
    }
    c.revision = ch.revision;
    c.valid = true;
    c.image_at = image_offset(c.lattice, map);
    return *plan;
}

std::array<PixelWindow, 2> windows(const GridPlan& p, const GridLattice& l, GridOrientation o)
{
    const PixelWindow empty{0, 0, 0, 0};
    if (p.none) return {empty, empty};
    if (p.full) return {PixelWindow{}, empty};
    if (o == GridOrientation::TimeX) return {PixelWindow{0, p.head, 0, l.rows}, PixelWindow{p.tail, l.cols, 0, l.rows}};
    return {PixelWindow{0, l.cols, 0, p.head}, PixelWindow{0, l.cols, p.tail, l.rows}};
}

void finish_image(GridDrawCache& c, const GridPlan& plan, const GridStyle& s, GridOrientation o)
{
    const auto range = next_range(c, plan, s.scale);
    const bool recolour_all = plan.full || range != c.range;
    c.range = range;
    if (recolour_all) colorize(c.values, s.scale, range, s.map, c.rgba);
    else
        for (const PixelWindow& w : windows(plan, c.lattice, o)) colorize_window(c, w, s);
    show_texels(c, changed_rows(c, plan, recolour_all, o));
}

void draw_image(DrawList& dl, const GridDrawCache& c)
{
    if (!c.valid || !c.image()) return;
    dl.image(c.image(), Rect{c.image_at, Size{Width{float(c.lattice.cols)}, Height{float(c.lattice.rows)}}});
}

std::shared_ptr<const Image> gradient_image(ColorMap map)
{
    constexpr int n = 256;
    std::vector<std::uint8_t> bytes;
    bytes.reserve(n * 4);
    for (int j = 0; j < n; ++j) {
        const Color c = color_at(map, float(n - 1 - j) / float(n - 1));   // top: the high end
        bytes.insert(bytes.end(), {c.r, c.g, c.b, std::uint8_t(255)});
    }
    auto img = Image::from_rgba(1, n, std::move(bytes));
    return img ? *img : nullptr;
}

Width color_bar_width(const GridStyle& s, const TextMeasurer* m)
{
    float widest = 0.f;
    for (double v : probe_values(s)) widest = std::max(widest, text_width(m, value_text(s, v), tick_font_size));
    return Width{bar_gap + bar_width + tick_gap + widest + margin_edge};
}

// simplify: labels are measured with probe values (color_bar_width), not the range shown, so a
// custom value_format much wider than its probes runs past the canvas edge. Upgrade: measure the
// shown labels and widen the margin a frame later.
void draw_color_bar(DrawList& dl, const PlotMapping& map, const Theme& t, const GridStyle& s, const GridDrawCache& c)
{
    const Rect bar{Point{map.right() + DX{bar_gap}, map.top()}, Size{Width{bar_width}, map.plot_area.extent.h}};
    if (c.gradient) dl.image(c.gradient, bar);
    dl.rect_outline(bar, t.border);
    const auto [lo, hi] = c.range;
    const float h = bar.extent.h.raw();
    const X right = bar.origin.x + DX{bar_width};
    for (double v : bar_ticks(s, lo, hi, std::clamp(int(h / 40.f), 2, 6))) {
        const double f = hi > lo ? (v - double(lo)) / (double(hi) - double(lo)) : 0.5;
        if (!(f >= -1e-9 && f <= 1.0 + 1e-9)) continue;
        const Y y = map.bottom() - DY{float(f) * h};
        dl.line(Point{right, y}, Point{right + DX{tick_len}, y}, t.border, 1.f);
        dl.text(value_text(s, v), Point{right + DX{tick_gap}, y - DY{6.f}}, tick_font_size, t.text_muted);
    }
}

std::string describe_cell(const CellHit& c, const GridStyle& s, const AxisFormat& x_axis_format, const AxisFormat& y_axis_format)
{
    const double x = 0.5 * (c.x0 + c.x1);
    const double y = 0.5 * (c.y0 + c.y1);
    const std::string xs = s.x_format ? s.x_format(x) : x_axis_format ? x_axis_format(x) : fmt::format("{:.6g}", x);
    const std::string ys = s.y_format ? s.y_format(y) : y_axis_format ? y_axis_format(y) : fmt::format("{:.6g}", y);
    return xs + " — " + ys + ": " + value_text(s, scale_value(s.scale, float(c.value)));
}

}  // namespace grid_detail

}  // namespace prism::plot
