#include <prism/widgets/plot_render.hpp>
#include <prism/widgets/plot_dates.hpp>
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

std::string lane_value_text(const LaneAxis& lanes, double tick)
{
    const double lane = lane_space(tick, lanes.order);
    if (!(lane >= 0.0 && lane < static_cast<double>(lanes.values.size()))) return {};
    return lanes.values[static_cast<std::size_t>(lane)];
}

bool lane_is_strong(const LaneAxis& lanes, double tick)
{
    const double lane = lane_space(tick, lanes.order);
    return lane >= 0.0 && lane < static_cast<double>(lanes.strong.size()) && lanes.strong[static_cast<std::size_t>(lane)] != 0;
}

TickList formatted_x_ticks(const PlotMapping& map, const TextMeasurer* m, const std::function<std::string(double)>& format)
{
    const float width = map.plot_area.extent.w.raw();
    TickList ticks;
    for (int target = 6; target >= 2; --target) {
        ticks = nice_ticks(map.x_range.min, map.x_range.max, target);
        float widest = 0.f;
        for (double x : ticks) widest = std::max(widest, text_width(m, format(x), tick_font_size));
        if (static_cast<float>(ticks.size()) * (widest + 2.f * tick_font_size) <= width) break;
    }
    return ticks;
}

void set_date_ticks(TickArrays& ticks, const PlotMapping& map, const TextMeasurer* m)
{
    const float width = map.plot_area.extent.w.raw();
    DateTicks dates;
    for (int most = 8; most >= 1; --most) {
        dates = date_ticks(map.x_range.min, map.x_range.max, most);
        float widest = 0.f;
        for (const std::string& label : dates.labels) widest = std::max(widest, text_width(m, label, tick_font_size));
        if (static_cast<float>(dates.at.size()) * (widest + 2.f * tick_font_size) <= width) break;
    }
    ticks.x = {};
    for (const double at : dates.at) ticks.x.push_back(at);
    ticks.x_labels = std::move(dates.labels);
    ticks.during = std::move(dates.during);
}

TickList y_ticks_for(const AxisRange& y, Height plot_height, const TextMeasurer* m)
{
    TickList ticks;
    for (int target = most_y_ticks; target >= 1; --target) {
        const TickList fewer = nice_ticks(y.min, y.max, target);
        if (fewer.empty()) break;   // no round number in so short a range: those before
        ticks = fewer;
        const double apart = ticks.size() < 2 ? y.max - y.min : ticks[1] - ticks[0];
        if (apart / (y.max - y.min) * plot_height.raw() >= line_height(m, tick_font_size)) return ticks;
    }
    return ticks.size() < 2 ? ticks : TickList{ticks.back()};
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

namespace {

constexpr float name_gap = 6.f;   // between two names side by side

// Every n-th name, so that two drawn ones are at least `room` pixels apart.
std::size_t name_step(double px_per_name, float room)
{
    return static_cast<std::size_t>(std::clamp(std::ceil(room / px_per_name), 1.0, 1e9));
}

void draw_name(DrawList& dl, const PlotMapping& map, const NameAxis& axis, const std::string& name, X x, const Theme& t)
{
    const float width = text_width(t.measurer, name, tick_font_size);
    const Y top = map.bottom() + DY{tick_gap};
    dl.line(Point{x, map.bottom()}, Point{x, map.bottom() + DY{tick_len}}, t.border, 1.f);
    if (axis.turned)
        dl.text(name, Point{x, top + DY{width / 2.f}}, tick_font_size, t.text_muted, 90.f, TextAnchor::Center);
    else
        dl.text(name, Point{x - DX{width / 2.f}, top}, tick_font_size, t.text_muted);
}

} // namespace

NameAxis placed_names(NameAxis axis, const AxisRange& whole, Width plot_width, const TextMeasurer* m)
{
    const double px_per_name = plot_width.raw() / (whole.max - whole.min);
    axis.turned = axis.widest.raw() + name_gap > px_per_name;
    axis.room = Height{axis.turned ? axis.widest.raw() : line_height(m, tick_font_size)};
    return axis;
}

void draw_names(DrawList& dl, const PlotMapping& map, const NameAxis& axis, const Theme& t)
{
    const double px_per_name = map.plot_area.extent.w.raw() / (map.x_range.max - map.x_range.min);
    if (!std::isfinite(px_per_name) || !(px_per_name > 0.0)) return;
    const std::size_t step = name_step(px_per_name, axis.turned ? line_height(t.measurer, tick_font_size) : axis.widest.raw() + name_gap);
    const double count = static_cast<double>(axis.names.size());
    const auto first = static_cast<std::size_t>(std::clamp(std::floor(map.x_range.min), 0.0, count));
    const auto last = static_cast<std::size_t>(std::clamp(std::ceil(map.x_range.max), 0.0, count));
    for (std::size_t i = (first + step - 1) / step * step; i < last; i += step) {
        const X x = map.to_pixel(static_cast<double>(i) + 0.5, 0.0).x;
        if (x >= map.left() && x <= map.right()) draw_name(dl, map, axis, axis.names[i], x, t);
    }
}

namespace {

// The start and the end of `text` around an ellipsis, `kept` characters in all, a third of them first.
std::string without_middle(std::string_view text, std::size_t count, std::size_t kept)
{
    const std::size_t head = kept / 3;
    const std::size_t tail = count - (kept - head);
    return std::string(text.substr(0, core::utf8::offset(text, head))) + "…"
           + std::string(text.substr(core::utf8::offset(text, tail)));
}

} // namespace

std::string fit_middle(const TextMeasurer* m, std::string_view text, Width max_width, float font_size)
{
    if (text_width(m, text, font_size) <= max_width.raw()) return std::string(text);
    const std::size_t count = core::utf8::count(text);
    std::size_t lo = 0, hi = count - 1;
    while (lo < hi) {   // the most characters that fit
        const std::size_t kept = (lo + hi + 1) / 2;
        if (text_width(m, without_middle(text, count, kept), font_size) <= max_width.raw()) lo = kept;
        else hi = kept - 1;
    }
    return lo < 2 ? std::string{} : without_middle(text, count, lo);
}

void draw_legend(DrawList& dl, const PlotMapping& map, std::vector<LegendEntry> entries, const Theme& t)
{
    constexpr float margin = 8.f, pad = 6.f, dash = 14.f, most_of_plot = 0.6f;
    const float row = line_height(t.measurer, label_font_size) + 2.f;
    const float width = map.plot_area.extent.w.raw(), height = map.plot_area.extent.h.raw();
    const auto rows = static_cast<std::size_t>(std::max(0.f, (most_of_plot * height - 2.f * pad) / row));
    if (entries.empty() || rows == 0) return;
    const std::size_t more = entries.size() > rows ? entries.size() - rows + 1 : 0;
    if (more > 0) {
        entries.resize(rows);
        entries.back() = {fmt::format("+ {} more", more), Color::rgba(0, 0, 0, 0)};
    }
    float widest = 0.f;
    for (LegendEntry& e : entries) {
        e.name = fit_middle(t.measurer, e.name, Width{most_of_plot * width - dash - 3.f * pad}, label_font_size);
        widest = std::max(widest, text_width(t.measurer, e.name, label_font_size));
    }
    const Size box{Width{widest + dash + 3.f * pad}, Height{static_cast<float>(entries.size()) * row + 2.f * pad}};
    const Point at{map.right() - DX{box.w.raw() + margin}, map.top() + DY{margin}};
    dl.rounded_rect(Rect{at, box}, Color::rgba(t.surface.r, t.surface.g, t.surface.b, 215), 4.f);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Y top = at.y + DY{pad + static_cast<float>(i) * row};
        const Y middle = top + DY{row / 2.f};
        dl.line(Point{at.x + DX{pad}, middle}, Point{at.x + DX{pad + dash}, middle}, entries[i].color, 2.f);
        dl.text(std::move(entries[i].name), Point{at.x + DX{2.f * pad + dash}, top + DY{1.f}}, label_font_size, t.text);
    }
}

} // namespace prism::plot
