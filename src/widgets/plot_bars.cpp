#include <prism/widgets/plot_bars.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace prism::plot {

namespace {

constexpr double value_room = 0.05;     // of the values' extent, past the longest bar
constexpr std::size_t most_bins = 200;

bool good_interval(const Bar& b) { return std::isfinite(b.start) && std::isfinite(b.end) && b.start <= b.end; }

std::vector<std::size_t> good_bars_in_order(const std::vector<Bar>& bars)
{
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < bars.size(); ++i)
        if (good_interval(bars[i])) order.push_back(i);
    std::ranges::stable_sort(order, {}, [&](std::size_t i) { return bars[i].start; });
    return order;
}

std::pair<double, double> range_of_values(const std::vector<Bar>& bars)
{
    double lo = 0.0, hi = 0.0;
    for (const Bar& b : bars) {
        if (!std::isfinite(b.value)) continue;
        lo = std::min(lo, b.value);
        hi = std::max(hi, b.value);
    }
    if (lo == hi) return {0.0, 1.0};
    const double room = value_room * (hi - lo);
    const std::pair padded{lo < 0.0 ? lo - room : 0.0, hi > 0.0 ? hi + room : 0.0};
    return std::isfinite(padded.second - padded.first) ? padded : std::pair{lo, hi};
}

std::string number_text(const NumberFormat& format, double v)
{
    return format ? format(v) : fmt::format("{:.6g}", v);
}

std::string describe_bar(const BarStyle& style, const KindHit& h)
{
    const auto* b = std::get_if<BarHit>(&h);
    return b ? b->name + "\n" + number_text(style.value_format, b->value) : std::string{};
}

Color fill_of(const Bar& bar, const BarStyle& style, const Theme& t)
{
    return bar.color ? *bar.color : style.color.value_or(t.accent);
}

// Of the space of a bar `size` pixels wide, what stays empty at each side.
float side_gap(float size, bool named)
{
    if (named) return std::min(0.1f * size, 12.f);
    return size > 3.f ? 0.5f : 0.f;
}

BarHit hit_of(const BarData& data, const BarStyle& style, std::size_t i, int lane, std::pair<double, double> pointer)
{
    const Bar& b = data.bar(i);
    return BarHit{0, data.source_index(i), bar_name(b, style.edge_format), b.value, b.start, b.end, lane, pointer.first, pointer.second};
}

double pixels(double v, double from, double per_unit, double extent)
{
    return std::clamp((v - from) * per_unit, -1.0, extent + 1.0);   // near the plot, so finite in float
}

// A bar from one value to another along `extent` pixels: at least a pixel long unless they are equal.
std::pair<float, float> bar_ends(double a, double b, double extent)
{
    if (b - a < 1.0) {
        if (a >= extent) a = b - 1.0;
        else b = a + 1.0;
    }
    return {static_cast<float>(a), static_cast<float>(b)};
}

void draw_row_value(DrawList& dl, const PlotMapping& map, const Theme& t, std::string text, Rect bar, Color fill)
{
    const float line = line_height(t.measurer, tick_font_size);
    if (bar.extent.h.raw() < line) return;
    const float width = text_width(t.measurer, text, tick_font_size);
    const Y y = bar.origin.y + DY{(bar.extent.h.raw() - line) / 2.f};
    const X end = bar.origin.x + DX{bar.extent.w.raw()};
    if (end + DX{width + 2.f * tick_gap} <= map.right())
        dl.text(std::move(text), Point{end + DX{tick_gap}, y}, tick_font_size, t.text_muted);
    else if (bar.extent.w.raw() >= width + 2.f * tick_gap)
        dl.text(std::move(text), Point{end - DX{width + tick_gap}, y}, tick_font_size, text_color_on(fill));
}

double interquartile_range(std::vector<double> v)
{
    const auto at = [&](double share) {
        const auto k = v.begin() + static_cast<std::ptrdiff_t>(share * static_cast<double>(v.size() - 1));
        std::ranges::nth_element(v, k);
        return *k;
    };
    const double low = at(0.25);
    return at(0.75) - low;
}

// Freedman and Diaconis' bin width, at least Sturges' count: a few samples still get some bins.
std::size_t bins_for(const std::vector<double>& samples, double extent)
{
    const double n = static_cast<double>(samples.size());
    const double sturges = std::ceil(std::log2(n)) + 1.0;
    const double width = 2.0 * interquartile_range(samples) / std::cbrt(n);
    const double wanted = width > 0.0 ? std::ceil(extent / width) : sturges;
    return static_cast<std::size_t>(std::clamp(wanted, sturges, std::max(sturges, double(most_bins))));
}

std::vector<double> samples_in(std::span<const double> samples, const std::optional<std::pair<double, double>>& range)
{
    std::vector<double> out;
    for (double v : samples)
        if (std::isfinite(v) && (!range || (v >= range->first && v <= range->second))) out.push_back(v);
    return out;
}

std::pair<double, double> widened(std::pair<double, double> r)
{
    return r.second > r.first ? r : std::pair{r.first - 0.5, r.first + 0.5};
}

}   // namespace

BarData::BarData(std::vector<Bar> bars, std::vector<std::string> axis_names)
    : source_index_{good_bars_in_order(bars)}, axis_names_{std::move(axis_names)}
{
    bars_.reserve(source_index_.size());
    for (std::size_t i : source_index_) bars_.push_back(std::move(bars[i]));
    value_range_ = range_of_values(bars_);
    if (!axis_names_.empty()) extent_ = {0.0, static_cast<double>(axis_names_.size())};
    else if (!bars_.empty()) extent_ = widened({bars_.front().start, std::ranges::max(bars_, {}, &Bar::end).end});
}

IndexRange BarData::touching(double from, double to) const
{
    const auto first = std::ranges::partition_point(bars_, [&](const Bar& b) { return b.end < from; });
    const auto last = std::partition_point(first, bars_.end(), [&](const Bar& b) { return b.start <= to; });
    return {static_cast<std::size_t>(first - bars_.begin()), static_cast<std::size_t>(last - bars_.begin())};
}

BarData named_bars(std::vector<std::string> names, std::span<const double> values)
{
    names.resize(std::min(names.size(), values.size()));
    std::vector<Bar> bars;
    bars.reserve(names.size());
    for (std::size_t i = 0; i < names.size(); ++i)
        bars.push_back({.start = double(i), .end = double(i + 1), .value = values[i], .name = names[i]});
    return BarData{std::move(bars), std::move(names)};
}

BarData histogram(std::span<const double> samples, HistogramOptions options)
{
    const auto kept = samples_in(samples, options.range);
    if (kept.empty()) return {};
    const auto [smallest, largest] = std::ranges::minmax(kept);
    const auto [lo, hi] = widened(options.range.value_or(std::pair{smallest, largest}));
    const std::size_t bins = options.bins > 0 ? options.bins : bins_for(kept, hi - lo);
    const double width = (hi - lo) / static_cast<double>(bins);
    if (!std::isfinite(width) || !(width > 0.0)) return {};
    std::vector<Bar> bars(bins);
    for (std::size_t i = 0; i < bins; ++i) {
        bars[i].start = lo + static_cast<double>(i) * width;
        bars[i].end = i + 1 == bins ? hi : lo + static_cast<double>(i + 1) * width;
    }
    for (double v : kept) bars[std::min(static_cast<std::size_t>((v - lo) / width), bins - 1)].value += 1.0;
    return BarData{std::move(bars)};
}

std::string bar_name(const Bar& bar, const NumberFormat& edge_format)
{
    return bar.name.empty() ? number_text(edge_format, bar.start) + " – " + number_text(edge_format, bar.end) : bar.name;
}

void merge_bars(const BarData& data, IndexRange visible, double px_per_unit, std::vector<BarBlock>& out)
{
    if (!std::isfinite(px_per_unit) || !(px_per_unit > 0.0)) return;
    const auto thin = [&](double from, double to) { return (to - from) * px_per_unit < 1.0; };
    bool open = false;   // the last block is still thinner than a pixel
    for (std::size_t i = visible.first; i < visible.last; ++i) {
        const Bar& b = data.bar(i);
        const double value = std::isfinite(b.value) ? b.value : 0.0;
        const BarBlock own{b.start, b.end, std::min(value, 0.0), std::max(value, 0.0), i, 1};
        const bool joins = open && thin(b.start, b.end) && thin(out.back().start, b.start);
        if (!joins) out.push_back(own);
        else {
            BarBlock& block = out.back();
            if (std::max(own.high, -own.low) > std::max(block.high, -block.low)) block.tallest = i;
            block.end = std::max(block.end, b.end);
            block.low = std::min(block.low, own.low);
            block.high = std::max(block.high, own.high);
            ++block.count;
        }
        open = thin(out.back().start, out.back().end);
    }
}

std::optional<BothAxisFit> BarKind::fit() const
{
    if (data.size() == 0) return std::nullopt;
    const auto [x0, x1] = data.extent();
    const auto [y0, y1] = data.value_range();
    return BothAxisFit{AxisRange{x0, x1, true}, AxisRange{y0, y1, true}};
}

void BarKind::draw(DrawList& dl, const PlotMapping& map, const Theme& t, BarCache& blocks) const
{
    const double w = map.plot_area.extent.w.raw(), h = map.plot_area.extent.h.raw();
    const double per_x = w / (map.x_range.max - map.x_range.min), per_y = h / (map.y_range.max - map.y_range.min);
    if (!std::isfinite(per_y) || !(per_y > 0.0)) return;
    blocks.clear();
    merge_bars(data, data.touching(map.x_range.min, map.x_range.max), per_x, blocks);
    for (const BarBlock& b : blocks) {
        if (b.low == b.high) continue;
        const double left = pixels(b.start, map.x_range.min, per_x, w), right = pixels(b.end, map.x_range.min, per_x, w);
        const float gap = side_gap(static_cast<float>((b.end - b.start) * per_x), !data.axis_names().empty());
        const float x0 = static_cast<float>(left) + gap;
        const float width = std::max(static_cast<float>(right) - gap - x0, 1.f);
        const auto [low, high] = bar_ends(pixels(b.low, map.y_range.min, per_y, h), pixels(b.high, map.y_range.min, per_y, h), h);
        dl.filled_rect(Rect{Point{map.left() + DX{x0}, map.bottom() - DY{high}}, Size{Width{width}, Height{high - low}}},
                       fill_of(data.bar(b.tallest), style, t));
    }
}

std::optional<BarHit> BarKind::hit(const PlotMapping& map, Point p) const
{
    const auto pointer = map.to_data(p);
    const double half_pixel = 0.5 * (map.x_range.max - map.x_range.min) / map.plot_area.extent.w.raw();
    if (!std::isfinite(pointer.first) || !std::isfinite(half_pixel)) return std::nullopt;
    const auto holds = [&](std::size_t i) { return data.bar(i).start <= pointer.first && pointer.first < data.bar(i).end; };
    const auto wide = [&](std::size_t i) { return data.bar(i).end - data.bar(i).start >= 2.0 * half_pixel; };
    const IndexRange near = data.touching(pointer.first - half_pixel, pointer.first + half_pixel);
    std::optional<std::size_t> best;
    for (std::size_t i = near.first; i < near.last; ++i) {
        if (!std::isfinite(data.bar(i).value)) continue;
        if (wide(i) && holds(i)) return hit_of(data, style, i, -1, pointer);
        if (!wide(i) && (!best || std::abs(data.bar(i).value) > std::abs(data.bar(*best).value))) best = i;
    }
    return best ? std::optional{hit_of(data, style, *best, -1, pointer)} : std::nullopt;
}

std::string BarKind::describe(const KindHit& h) const { return describe_bar(style, h); }

std::optional<BothAxisFit> BarRowKind::fit() const
{
    if (data.size() == 0) return std::nullopt;
    const auto [x0, x1] = data.value_range();
    return BothAxisFit{AxisRange{x0, x1, true}, AxisRange{0.0, static_cast<double>(data.size()), true}};
}

// simplify: with row_height 0 and more bars than pixels, every bar is still drawn, a pixel tall, over
// its neighbours. Upgrade: merge_bars on the lanes, if such a plot is ever wanted (rows scroll).
void BarRowKind::draw(DrawList& dl, const PlotMapping& map, const Theme& t, BarCache&) const
{
    const double w = map.plot_area.extent.w.raw(), per_x = w / (map.x_range.max - map.x_range.min);
    if (!std::isfinite(per_x) || !(per_x > 0.0)) return;
    const auto [first, last] = visible_lanes(map, static_cast<int>(data.size()));
    for (int lane = first; lane < last; ++lane) {
        const Bar& bar = data.bar(static_cast<std::size_t>(lane));
        if (!std::isfinite(bar.value)) continue;
        const LaneRows rows = lane_rows(map, lane);
        const auto [low, high] = bar_ends(pixels(std::min(bar.value, 0.0), map.x_range.min, per_x, w),
                                          pixels(std::max(bar.value, 0.0), map.x_range.min, per_x, w), w);
        const Rect rect{Point{map.left() + DX{low}, rows.top},
                        Size{Width{high - low}, Height{std::max(rows.height().raw(), 1.f)}}};
        const Color fill = fill_of(bar, style, t);
        if (bar.value != 0.0) dl.filled_rect(rect, fill);
        draw_row_value(dl, map, t, number_text(style.value_format, bar.value), rect, fill);
    }
}

std::optional<BarHit> BarRowKind::hit(const PlotMapping& map, Point p) const
{
    const auto pointer = map.to_data(p);
    const double lane = std::floor(lane_space(pointer.second, map.lane_order));
    if (!(lane >= 0.0 && lane < static_cast<double>(data.size()))) return std::nullopt;
    const auto i = static_cast<std::size_t>(lane);
    if (!std::isfinite(data.bar(i).value)) return std::nullopt;
    return hit_of(data, style, i, static_cast<int>(lane), pointer);
}

std::string BarRowKind::describe(const KindHit& h) const { return describe_bar(style, h); }

Rect bar_strip(const PlotMapping& map, const BarHit& h)
{
    if (h.lane >= 0) {
        const LaneRows rows = lane_rows(map, h.lane);
        return Rect{Point{map.left(), rows.top}, Size{map.plot_area.extent.w, rows.height()}};
    }
    const double w = map.plot_area.extent.w.raw(), per_x = w / (map.x_range.max - map.x_range.min);
    const auto [left, right] = bar_ends(pixels(h.start, map.x_range.min, per_x, w), pixels(h.end, map.x_range.min, per_x, w), w);
    return Rect{Point{map.left() + DX{left}, map.top()}, Size{Width{right - left}, map.plot_area.extent.h}};
}

}   // namespace prism::plot
