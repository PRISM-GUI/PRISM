#include <prism/widgets/plot_render.hpp>
#include <prism/widgets/plot_spans.hpp>
#include <algorithm>
#include <cmath>

namespace prism::plot {

std::string lane_tick_text(const LaneAxis& lanes, double tick, const TextMeasurer* m)
{
    if (!(tick >= 0.0 && tick <= max_lane + 1.0)) return {};
    const auto lane = static_cast<std::size_t>(tick);
    if (lanes.names.empty()) return fmt::format("{}", lane);
    if (lane >= lanes.names.size()) return {};
    return fit_label(m, lanes.names[lane], lane_label_max_width, tick_font_size);
}

TickList lane_ticks(const AxisRange& y, Height plot_height, const TextMeasurer* m)
{
    const double first = std::floor(std::max(y.min, 0.0));
    const double last = std::ceil(std::min(y.max, max_lane + 1.0));
    const double lane_px = plot_height.raw() / (y.max - y.min);
    if (!std::isfinite(first) || !std::isfinite(last) || !(last > first) || !(lane_px > 0.0)) return {};
    const double apart = std::ceil(line_height(m, tick_font_size) / lane_px);
    const double step = std::max({1.0, apart, std::ceil((last - first) / TickList::capacity)});
    TickList out;
    for (double lane = std::ceil(first / step) * step; lane < last; lane += step)
        if (lane + 0.5 >= y.min && lane + 0.5 <= y.max) out.push_back(lane + 0.5);
    return out;
}

} // namespace prism::plot
