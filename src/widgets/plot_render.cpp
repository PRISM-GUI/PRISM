#include <prism/widgets/plot_render.hpp>
#include <prism/widgets/plot_spans.hpp>
#include <algorithm>
#include <cmath>

namespace prism::plot {

std::string lane_tick_text(const LaneAxis& lanes, double tick)
{
    const double lane_at = lane_space(tick, lanes.order);
    if (!(lane_at >= 0.0 && lane_at <= max_lane + 1.0)) return {};
    const auto lane = static_cast<std::size_t>(lane_at);
    if (lanes.names.empty()) return lanes.numbers && lane < lanes.count ? fmt::format("{}", lane) : std::string{};
    return lane < lanes.names.size() ? lanes.names[lane] : std::string{};
}

TickList lane_ticks(const AxisRange& y, Height plot_height, const TextMeasurer* m, LaneOrder order)
{
    const double lo = std::min(lane_space(y.min, order), lane_space(y.max, order));
    const double hi = std::max(lane_space(y.min, order), lane_space(y.max, order));
    const double first = std::floor(std::max(lo, 0.0));
    const double last = std::ceil(std::min(hi, max_lane + 1.0));
    const double lane_px = plot_height.raw() / (hi - lo);
    if (!std::isfinite(first) || !std::isfinite(last) || !(last > first) || !(lane_px > 0.0)) return {};
    const double apart = std::ceil(line_height(m, tick_font_size) / lane_px);
    const double step = std::max({1.0, apart, std::ceil((last - first) / TickList::capacity)});
    TickList out;
    for (double lane = std::ceil(first / step) * step; lane < last; lane += step)
        if (lane + 0.5 >= lo && lane + 0.5 <= hi) out.push_back(lane_space(lane + 0.5, order));
    return out;
}

} // namespace prism::plot
