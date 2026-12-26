#pragma once
#include <prism/render/draw_list.hpp>
#include <prism/ui/delegate.hpp>
#include <prism/ui/context.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace prism::plot {
using namespace prism::core;
using namespace prism::render;
using namespace prism::input;
using namespace prism::ui;

struct AxisRange {
    double min = 0.0;
    double max = 1.0;
    bool auto_fit = true;
    bool operator==(const AxisRange&) const = default;
};

// How a plot's lanes (graph kinds' rows) sit on its y axis: lane 0 at the top, the next ones
// below it (timelines, icicle graphs), or lane 0 at the bottom (flame graphs).
enum class LaneOrder { TopDown, BottomUp };

// A lane coordinate (lane L runs from L to L + 1) to data y, and back: top-down lanes sit on
// negative y, so lane 0 is at the top of a y axis pointing up. Its own inverse.
inline double lane_space(double y, LaneOrder order) { return order == LaneOrder::TopDown ? -y : y; }

struct PlotMapping {
    AxisRange x_range;
    AxisRange y_range;
    Rect plot_area;
    LaneOrder lane_order = LaneOrder::BottomUp;   // for graph kinds' lanes; see compute_mapping
    bool operator==(const PlotMapping&) const = default;

    Point to_pixel(double data_x, double data_y) const;

    // Double end to end: an epoch-seconds axis (1.7e9) keeps sub-millisecond resolution.
    std::pair<double, double> to_data(Point pixel) const
    {
        const double fx = (double(pixel.x.raw()) - double(plot_area.origin.x.raw())) / double(plot_area.extent.w.raw());
        const double fy = (double(pixel.y.raw()) - double(plot_area.origin.y.raw())) / double(plot_area.extent.h.raw());
        return {x_range.min + fx * (x_range.max - x_range.min),
                y_range.min + (1.0 - fy) * (y_range.max - y_range.min)};
    }

    X left() const { return plot_area.origin.x; }
    X right() const { return left() + DX{plot_area.extent.w.raw()}; }
    Y top() const { return plot_area.origin.y; }
    Y bottom() const { return top() + DY{plot_area.extent.h.raw()}; }

    static AxisRange apply_view(AxisRange base, double offset, double scale)
    {
        double center = (base.min + base.max) / 2.0 + offset;
        double half_range = (base.max - base.min) / (2.0 * scale);
        return {center - half_range, center + half_range, false};
    }
};

// A mapping's scales, computed once: mapping a point is then one double subtraction and one
// float multiply per axis. Built once per series, as on a board without hardware doubles
// (ESP32) the two divisions cost more than mapping the point itself.
struct PixelScale {
    double x_min, y_min;
    float sx, sy;
    X left;
    Y top;
    float height;

    explicit PixelScale(const PlotMapping& m)
        : x_min{m.x_range.min}, y_min{m.y_range.min},
          sx{float(m.plot_area.extent.w.raw() / (m.x_range.max - m.x_range.min))},
          sy{float(m.plot_area.extent.h.raw() / (m.y_range.max - m.y_range.min))},
          left{m.plot_area.origin.x}, top{m.plot_area.origin.y}, height{m.plot_area.extent.h.raw()}
    {}

    Point at(double data_x, double data_y) const
    {
        return Point{left + DX{float(data_x - x_min) * sx}, top + DY{height - float(data_y - y_min) * sy}};
    }
};

inline Point PlotMapping::to_pixel(double data_x, double data_y) const
{
    return PixelScale{*this}.at(data_x, data_y);
}

// Tick positions in a fixed array: a plot draws a handful per axis, so computing them each
// redraw allocates nothing (doc/design/allocation-free-frames.md). simplify: past `capacity`
// ticks are dropped, which only a target count far above any axis' needs can reach.
struct TickList {
    static constexpr std::size_t capacity = 64;

    TickList() = default;
    TickList(std::initializer_list<double> values) { for (double v : values) push_back(v); }

    void push_back(double v) { if (n_ < capacity) values_[n_++] = v; }
    std::size_t size() const { return n_; }
    bool empty() const { return n_ == 0; }
    double operator[](std::size_t i) const { return values_[i]; }
    double front() const { return values_[0]; }
    double back() const { return values_[n_ - 1]; }
    const double* begin() const { return values_.data(); }
    const double* end() const { return values_.data() + n_; }

private:
    std::array<double, capacity> values_{};
    std::size_t n_ = 0;
};

inline TickList nice_ticks(double min, double max, int target_count)
{
    if (target_count < 1) target_count = 1;

    double range = max - min;
    if (range <= 0.0) { TickList one; one.push_back(min); return one; }

    double rough_step = range / target_count;
    double magnitude = std::pow(10.0, std::floor(std::log10(rough_step)));
    double residual = rough_step / magnitude;

    double nice_step;
    if (residual <= 1.5)
        nice_step = 1.0 * magnitude;
    else if (residual <= 3.5)
        nice_step = 2.0 * magnitude;
    else if (residual <= 7.5)
        nice_step = 5.0 * magnitude;
    else
        nice_step = 10.0 * magnitude;

    // Each tick is a whole multiple of the step, not a running sum: adding the step tick after
    // tick drifts, and the zero tick came out as 5.5e-17 on the axis.
    double first = std::ceil(min / nice_step) + 0.0;   // + 0.0: ceil(-0.05) is -0.0, labelled "-0"
    TickList ticks;
    for (double k = first; k * nice_step <= max + nice_step * 1e-9 && ticks.size() < TickList::capacity; k += 1.0)
        ticks.push_back(k * nice_step);

    return ticks;
}

enum class Axis { X, Y };

template <typename S>
concept ScannableSeries = requires(const S& s, void* ctx, void (*v)(void*, double, double)) {
    { s.has_scan() } -> std::convertible_to<bool>;
    { s.scan(ctx, v) } -> std::same_as<void>;
};

struct BothAxisFit {
    AxisRange x{};
    AxisRange y{};
};

// Both axes in a single pass: the previous per-axis scans visited every sample
// twice (two std::function dispatches per sample each). Per-axis updates keep
// their exact standalone order, so a combined scan returns bit-identical ranges.
template <typename Range>
BothAxisFit auto_fit_ranges(const Range& series)
{
    // A non-finite sample is skipped per axis: a series whose y is NaN at x = 3 still
    // fits x to 3. `any_x` / `any_y` keep the two axes independent for that reason.
    struct FitState {
        double x_lo = std::numeric_limits<double>::max();
        double x_hi = std::numeric_limits<double>::lowest();
        double y_lo = std::numeric_limits<double>::max();
        double y_hi = std::numeric_limits<double>::lowest();
        bool any_x = false;
        bool any_y = false;
    };
    FitState state;
    auto visit = [](void* ctx, double x, double y) {
        auto& st = *static_cast<FitState*>(ctx);
        if (std::isfinite(x)) {
            st.x_lo = std::min(st.x_lo, x);
            st.x_hi = std::max(st.x_hi, x);
            st.any_x = true;
        }
        if (std::isfinite(y)) {
            st.y_lo = std::min(st.y_lo, y);
            st.y_hi = std::max(st.y_hi, y);
            st.any_y = true;
        }
    };

    for (auto& s : series) {
        if constexpr (ScannableSeries<std::remove_cvref_t<decltype(s)>>) {
            if (s.has_scan()) {
                s.scan(&state, visit);
                continue;
            }
        }
        for (size_t i = 0; i < s.size(); ++i) {
            visit(&state, s.x(i), s.y(i));
        }
    }

    auto finish = [](double lo, double hi) {
        if (lo == hi) { lo -= 0.5; hi += 0.5; }
        // (hi - lo) overflows to inf when the data sits near +-DBL_MAX, and so would the
        // pad; take it from the larger endpoint so the range stays finite.
        const double span = hi - lo;
        const double pad = std::isfinite(span)
            ? span * 0.05
            : std::max(std::abs(lo), std::abs(hi)) * 0.05;
        constexpr double largest = std::numeric_limits<double>::max();
        return AxisRange{std::max(lo - pad, -largest), std::min(hi + pad, largest), true};
    };
    const AxisRange empty{0.0, 1.0, true};
    return {state.any_x ? finish(state.x_lo, state.x_hi) : empty,
            state.any_y ? finish(state.y_lo, state.y_hi) : empty};
}

template <typename Range>
AxisRange auto_fit_range(const Range& series, Axis axis)
{
    BothAxisFit fit = auto_fit_ranges(series);
    return (axis == Axis::X) ? fit.x : fit.y;
}

constexpr Height margin_top{10.f};
constexpr Width margin_right{10.f};
constexpr float margin_edge = 4.f; // between the canvas edge and the outermost axis text
constexpr float tick_len = 5.f; // axis-polymorphic: used as both a horizontal and vertical tick length
constexpr float short_tick_len = 3.f;   // of a mark without a label
constexpr float tick_gap = tick_len + 2.f; // from the plot's edge to its tick labels
constexpr float tick_font_size = 11.f;
constexpr float label_font_size = 12.f;
constexpr float title_gap = 3.f;   // between the y axis' title and its numbers

// Which axes have a title (x_label / y_label): each takes one line of the margin.
struct AxisTitles {
    bool x = false;
    bool y = false;
    bool y_log10 = false;   // the y are logarithms: their labels ("2.5×10⁴") are as wide as they need
};

inline std::string y_tick_text(double v) { return fmt::format("{:.6g}", v); }

constexpr int most_y_ticks = 5;
inline TickList y_ticks_for(const AxisRange& y) { return nice_ticks(y.min, y.max, most_y_ticks); }
// As many as have a line of text each, and one at least.
TickList y_ticks_for(const AxisRange& y, Height plot_height, const TextMeasurer* m);

// The y axis of a plot holding graph kinds: one label in the middle of each lane, its name, or
// the lane number when there are no names. Lanes past the names get no label.
struct LaneAxis {
    std::span<const std::string> names;   // already cut to lane_label_max_width
    LaneOrder order = LaneOrder::TopDown;
    Width widest{};                         // the widest label of any lane: the axis' width
    bool numbers = true;                    // lane numbers when there are no names
    std::size_t count = 0;                  // lanes there are: numbers stop there (the window can show more)
    float row_px = 0.f;                     // fixed lane height in px; 0: lanes stretch to the plot's height
    bool zoom_rows = false;                 // the y zoom (ViewTransform::scale_y) scales row_px
    std::span<const std::string> values{};  // a second column beside the names, one a lane
    Width values_width{};                   // its room, counted in `widest`; 0: no such column
    bool names_left = false;                // names that start on one line, not end on one
    std::span<const char> strong{};         // by lane, != 0: a name in the text's full colour (a heading)
};
// The height of a lane row at the view's y zoom.
inline float lane_row_px(const LaneAxis& lanes, double scale_y)
{
    return lanes.zoom_rows ? static_cast<float>(lanes.row_px * scale_y) : lanes.row_px;
}
// Whether lane axis `lanes` labels anything.
inline bool lanes_unlabelled(const LaneAxis& lanes) { return !lanes.numbers && lanes.names.empty(); }

// The y range of a plot of `lane_count` lanes, each `row_px` tall in a plot `plot_h` tall: lane 0
// at the root side (top for TopDown, bottom for BottomUp), blank beyond the last lane. `offset`
// (data y, the drag) scrolls when the lanes overflow the plot and is clamped to them.
inline AxisRange lane_window(double lane_count, float plot_h, float row_px, LaneOrder order, double offset)
{
    const double visible = static_cast<double>(plot_h) / row_px;
    const double room = std::max(lane_count - visible, 0.0);
    const double o = order == LaneOrder::TopDown ? std::clamp(offset, -room, 0.0) : std::clamp(offset, 0.0, room);
    return order == LaneOrder::TopDown ? AxisRange{-visible + o, o, false} : AxisRange{o, visible + o, false};
}
constexpr Width lane_label_max_width{160.f};

// The text of the y tick at `tick` (a lane's middle, in data y).
std::string lane_tick_text(const LaneAxis& lanes, double tick);
// The value beside it; empty when the lane has none.
std::string lane_value_text(const LaneAxis& lanes, double tick);
bool lane_is_strong(const LaneAxis& lanes, double tick);
constexpr float lane_value_gap = 8.f;      // between a lane's name and its value
constexpr Width lane_value_max_width{100.f};
// The middles of the lanes `y` shows (data y), every n-th lane when lanes are thinner than a label.
TickList lane_ticks(const AxisRange& y, Height plot_height, const TextMeasurer* m, LaneOrder order);

inline std::string y_tick_label(double v, const LaneAxis* lanes)
{
    return lanes ? lane_tick_text(*lanes, v) : y_tick_text(v);
}

inline Width widest_y_tick_label(const TickList& y_ticks, const TextMeasurer* m)
{
    float widest = 0.f;
    for (double v : y_ticks)
        widest = std::max(widest, text_width(m, y_tick_text(v), tick_font_size));
    return Width{widest};
}

// Room left of and under the plot: what its tick labels and titles need, so a small plot
// (a 240 px panel on a microcontroller's screen) is not mostly margin.
inline Width left_margin(Width widest_label, const TextMeasurer* m, AxisTitles titles)
{
    const float title = titles.y ? line_height(m, label_font_size) + title_gap : 0.f;
    return Width{margin_edge + title + widest_label.raw() + tick_gap};
}

// The widest label of an axis of powers of ten (plot_powers.hpp).
Width widest_power_label(const AxisRange& range, const TextMeasurer* m);

inline Width left_margin(const AxisRange& y, const TextMeasurer* m, AxisTitles titles)
{
    if (titles.y_log10) return left_margin(widest_power_label(y, m), m, titles);
    return left_margin(widest_y_tick_label(y_ticks_for(y), m), m, titles);
}

// The left margin of a plot showing `y` (after its view), with a lane axis or numbers.
inline Width plot_left_margin(const AxisRange& y, const TextMeasurer* m, AxisTitles titles, const LaneAxis* lanes)
{
    return lanes ? left_margin(lanes->widest, m, titles) : left_margin(y, m, titles);
}

// The x axis of a plot of named bars: names[i] in the middle of i .. i + 1. Side by side while the
// whole axis has room for the widest, else turned to read upwards, one above the other's side.
struct NameAxis {
    std::span<const std::string> names;   // already cut to name_max_width
    Width widest{};
    bool turned = false;
    Height room{};                        // under the plot, between the tick gap and the axis' title
};
constexpr Width name_max_width{130.f};
// `whole`: the axis before the user's zoom, so that zooming does not turn the names.
NameAxis placed_names(NameAxis axis, const AxisRange& whole, Width plot_width, const TextMeasurer* m);
// Every n-th name when they are thinner than a line of text.
void draw_names(DrawList& dl, const PlotMapping& map, const NameAxis& axis, const Theme& t);
// `text`, or its start and its end around an ellipsis when it is wider than `max_width`: of a path,
// the end is what tells it from the others.
std::string fit_middle(const TextMeasurer* m, std::string_view text, Width max_width, float font_size);

inline Height x_label_room(const NameAxis* names, const TextMeasurer* m)
{
    return names ? names->room : Height{line_height(m, tick_font_size)};
}

inline Height bottom_margin(const TextMeasurer* m, AxisTitles titles, bool draw_x_axis, const NameAxis* names = nullptr)
{
    if (!draw_x_axis) return margin_top;
    const float title = titles.x ? line_height(m, label_font_size) : 0.f;
    return Height{tick_gap + x_label_room(names, m).raw() + title + margin_edge};
}

struct CursorState {
    double data_x = 0.0;
    double data_y = 0.0;
    bool visible = false;
    bool operator==(const CursorState&) const = default;
};

template <typename C>
concept PlotCursor = requires(C c) {
    { c.data_x } -> std::convertible_to<double>;
    { c.visible } -> std::convertible_to<bool>;
};

struct PlotGroupCursor {
    double data_x = 0.0;
    bool visible = false;
    bool operator==(const PlotGroupCursor&) const = default;
};

inline void draw_background(DrawList& dl, Rect plot_area, const Theme& t)
{
    dl.filled_rect(plot_area, t.canvas_bg);
    dl.rect_outline(plot_area, t.border);
}

struct TickArrays {
    TickList x;
    TickList y;
    const LaneAxis* lanes = nullptr;   // y ticks are lane middles, labelled by lane, no y grid lines
    std::vector<std::string> x_labels{};   // of an axis of dates or of powers, one for each x; else empty
    std::string during{};                  // what the dates share: "2025-01-03"
    std::vector<std::string> y_labels{};   // of an axis of powers, one for each y; else empty
    TickList x_between{}, y_between{};     // marks without a label: the 2, 3 ... 9 of each power
};

// Up to 6 x ticks, fewer when the plot is too narrow for their labels side by side (the
// range's ends stand in for the widest label, with about two characters between labels).
inline int x_tick_target(const PlotMapping& map, const TextMeasurer* m)
{
    const float widest = std::max(text_width(m, y_tick_text(map.x_range.min), tick_font_size),
                                  text_width(m, y_tick_text(map.x_range.max), tick_font_size));
    const float per_label = widest + 2.f * tick_font_size;
    return std::clamp(static_cast<int>(map.plot_area.extent.w.raw() / per_label), 2, 6);
}

// The same for labels an app's format writes: as many ticks, from 6 down, as have room for them all.
TickList formatted_x_ticks(const PlotMapping& map, const TextMeasurer* m, const std::function<std::string(double)>& format);

// Puts the round dates of an x axis in seconds since 1970 in `ticks`, as many as have room side by side.
void set_date_ticks(TickArrays& ticks, const PlotMapping& map, const TextMeasurer* m);

// Puts the powers of ten of an axis of logarithms in `ticks`, as many as have room.
void set_power_ticks_x(TickArrays& ticks, const PlotMapping& map, const TextMeasurer* m);
void set_power_ticks_y(TickArrays& ticks, const PlotMapping& map, const TextMeasurer* m = nullptr);

// The x between two pixels: how precise a text about one is worth being.
inline double x_step(const PlotMapping& map) { return (map.x_range.max - map.x_range.min) / std::max(1.f, map.plot_area.extent.w.raw()); }

// The lane ticks of a lane axis, without those past its last lane (a fixed-row window shows blank beyond).
inline TickList lane_ticks_below(const AxisRange& y, Height plot_height, const TextMeasurer* m, const LaneAxis& lanes)
{
    TickList out;
    for (double t : lane_ticks(y, plot_height, m, lanes.order))
        if (lane_space(t, lanes.order) < static_cast<double>(lanes.count)) out.push_back(t);
    return out;
}

inline TickArrays compute_ticks(const PlotMapping& map, const TextMeasurer* m = nullptr,
                                const LaneAxis* lanes = nullptr, bool names_on_x = false,
                                const std::function<std::string(double)>& x_format = {})
{
    TickList x = names_on_x ? TickList{}
                 : x_format ? formatted_x_ticks(map, m, x_format)
                            : nice_ticks(map.x_range.min, map.x_range.max, x_tick_target(map, m));
    if (lanes && lanes_unlabelled(*lanes)) return {x, {}, lanes};
    if (lanes) return {x, lane_ticks_below(map.y_range, map.plot_area.extent.h, m, *lanes), lanes};
    return {x, y_ticks_for(map.y_range, map.plot_area.extent.h, m)};
}

inline void draw_grid_lines(DrawList& dl, const PlotMapping& map,
                            const TickArrays& ticks, const Theme& t)
{
    for (double tx : ticks.x) {
        X x = map.to_pixel(tx, 0.0).x;
        if (x < map.left() || x > map.right()) continue;
        dl.line(Point{x, map.top()}, Point{x, map.bottom()}, t.track, 1.f);
    }

    for (double ty : ticks.y) {
        Y y = map.to_pixel(0.0, ty).y;
        if (ticks.lanes || y < map.top() || y > map.bottom()) continue;
        dl.line(Point{map.left(), y}, Point{map.right(), y}, t.track, 1.f);
    }

    dl.line(Point{map.left(), map.top()}, Point{map.left(), map.bottom()}, t.border, 1.f);
    dl.line(Point{map.left(), map.bottom()}, Point{map.right(), map.bottom()}, t.border, 1.f);
}

inline void draw_tick_labels(DrawList& dl, const PlotMapping& map,
                             const TickArrays& ticks, const Theme& t,
                             bool draw_x_axis = true,
                             const std::function<std::string(double)>& x_tick_format = {})
{
    auto label_width = [&](const std::string& s) { return Width{text_width(t.measurer, s, tick_font_size)}; };

    for (const double ty : ticks.y_between)
        if (const Y y = map.to_pixel(0.0, ty).y; y >= map.top() && y <= map.bottom())
            dl.line(Point{map.left() - DX{short_tick_len}, y}, Point{map.left(), y}, t.border, 1.f);

    if (draw_x_axis) {
        for (const double tx : ticks.x_between)
            if (const X x = map.to_pixel(tx, 0.0).x; x >= map.left() && x <= map.right())
                dl.line(Point{x, map.bottom()}, Point{x, map.bottom() + DY{short_tick_len}}, t.border, 1.f);
        for (std::size_t i = 0; i < ticks.x.size(); ++i) {
            const double tx = ticks.x[i];
            X x = map.to_pixel(tx, 0.0).x;
            if (x < map.left() || x > map.right()) continue;
            dl.line(Point{x, map.bottom()},
                    Point{x, map.bottom() + DY{tick_len}}, t.border, 1.f);
            auto label = i < ticks.x_labels.size() ? ticks.x_labels[i] : x_tick_format ? x_tick_format(tx) : fmt::format("{:.6g}", tx);
            Width label_w = label_width(label);
            dl.text(std::move(label),
                    Point{x - DX{label_w.raw() / 2.f}, map.bottom() + DY{tick_len + 2.f}},
                    tick_font_size, t.text_muted);
        }
    }

    for (std::size_t i = 0; i < ticks.y.size(); ++i) {
        const double ty = ticks.y[i];
        Y y = map.to_pixel(0.0, ty).y;
        if (y < map.top() || y > map.bottom()) continue;
        dl.line(Point{map.left() - DX{tick_len}, y},
                Point{map.left(), y}, t.border, 1.f);
        auto label = i < ticks.y_labels.size() ? ticks.y_labels[i] : y_tick_label(ty, ticks.lanes);
        Width label_w = label_width(label);
        const float values_w = ticks.lanes ? ticks.lanes->values_width.raw() : 0.f;
        const bool from_left = ticks.lanes && ticks.lanes->names_left;
        dl.text(std::move(label),
                Point{map.left() - DX{tick_gap + (from_left ? ticks.lanes->widest.raw() : values_w + label_w.raw())}, y - DY{6.f}},
                tick_font_size, ticks.lanes && lane_is_strong(*ticks.lanes, ty) ? t.text : t.text_muted);
        if (values_w > 0.f)
            dl.text(lane_value_text(*ticks.lanes, ty), Point{map.left() - DX{tick_gap + values_w - lane_value_gap}, y - DY{6.f}},
                    tick_font_size, t.text);
    }
}

// Gate for min-max decimation: per-column bucketing would turn a non-monotonic
// series' back-and-forth lines into an envelope — a silent visual change, so dense
// decimation is only allowed for non-decreasing x.
template <typename S>
bool series_is_monotonic_x(const S& s)
{
    struct MonoState {
        double prev = 0.0;
        bool first = true;
        bool ok = true;
    };
    if constexpr (ScannableSeries<S>) {
        if (s.has_scan()) {
            MonoState state;
            auto visit = [](void* ctx, double x, double) {
                auto& st = *static_cast<MonoState*>(ctx);
                if (!st.first && x < st.prev) st.ok = false;
                st.prev = x;
                st.first = false;
            };
            s.scan(&state, visit);
            return state.ok;
        }
    }
    for (size_t i = 1; i < s.size(); ++i)
        if (s.x(i) < s.x(i - 1)) return false;
    return true;
}

// Min-max decimation: the min-y and max-y pixel point of each pixel column, in column
// order — the exact visual envelope of the full polyline at this density, at
// <= 2 points per column. Only meaningful for monotonic-x series (see the gate above).
// NaN samples are skipped, so a NaN-only column vanishes (a gap) instead of drawing
// a garbage point.
template <typename S>
std::vector<Point> decimated_series_points(const S& s, const PlotMapping& map)
{
    const float left = map.left().raw();
    const int columns = std::max(1, static_cast<int>(map.right().raw() - left));

    struct Bucket {
        Point min_pt{}, max_pt{};
        size_t min_i = 0, max_i = 0;
        bool any = false;
    };
    std::vector<Bucket> buckets(static_cast<size_t>(columns));

    struct DecimState {
        PixelScale scale;
        std::vector<Bucket>* buckets;
        float left;
        int columns;
        size_t i = 0;
    };
    DecimState state{PixelScale{map}, &buckets, left, columns};
    auto visit = [](void* ctx, double x, double y) {
        auto& st = *static_cast<DecimState*>(ctx);
        const Point p = st.scale.at(x, y);
        const size_t i = st.i++;
        if (std::isnan(p.x.raw()) || std::isnan(p.y.raw())) return;
        // Points outside the visible x-range fold into the edge columns, keeping the
        // polyline continuous instead of opening a gap at the boundary.
        const int col = std::clamp(static_cast<int>(p.x.raw() - st.left), 0, st.columns - 1);
        auto& b = (*st.buckets)[static_cast<size_t>(col)];
        if (!b.any || p.y.raw() < b.min_pt.y.raw()) { b.min_pt = p; b.min_i = i; }
        if (!b.any || p.y.raw() > b.max_pt.y.raw()) { b.max_pt = p; b.max_i = i; }
        b.any = true;
    };
    if constexpr (ScannableSeries<S>) {
        if (s.has_scan()) {
            s.scan(&state, visit);
        } else {
            for (size_t i = 0; i < s.size(); ++i) visit(&state, s.x(i), s.y(i));
        }
    } else {
        for (size_t i = 0; i < s.size(); ++i) visit(&state, s.x(i), s.y(i));
    }

    std::vector<Point> out;
    out.reserve(static_cast<size_t>(columns) * 2);
    for (const auto& b : buckets) {
        if (!b.any) continue;
        if (b.min_i == b.max_i) {
            out.push_back(b.min_pt);
        } else if (b.min_i < b.max_i) {
            out.push_back(b.min_pt);
            out.push_back(b.max_pt);
        } else {
            out.push_back(b.max_pt);
            out.push_back(b.min_pt);
        }
    }
    return out;
}

// Memoized per-series polyline points for one (data revision, mapping) pair. A hit
// skips the monotonicity gate and the full transform pass -- the wins show up on
// re-renders with unchanged data (cursor moves, hover, expose), not on streaming
// ingest, where the revision bump correctly invalidates every frame.
struct SeriesDrawCache {
    std::vector<Point> pts;
    PlotMapping map{};
    uint32_t revision = 0;
    size_t data_size = 0;
    bool decimated = false;
    bool valid = false;
};

inline std::array<Color, 8> default_series_colors(const Theme& t)
{
    return {{
        t.accent,                              // cyan-ish
        t.primary,                             // blue
        Color::rgba(220, 80, 60),              // red
        Color::rgba(80, 180, 80),              // green
        Color::rgba(200, 160, 40),             // yellow
        Color::rgba(160, 80, 200),             // purple
        Color::rgba(240, 130, 40),             // orange
        Color::rgba(100, 200, 200),            // teal
    }};
}

// Of the series at `place` in its plot.
inline Color series_color(const std::optional<Color>& own, std::size_t place, const Theme& t)
{
    const auto palette = default_series_colors(t);
    return own.value_or(palette[place % palette.size()]);
}

template <typename SeriesRange>
void draw_series(DrawList& dl, const PlotMapping& map, const SeriesRange& series,
                 uint32_t data_revision = 0,
                 std::span<SeriesDrawCache> caches = {},
                 const Theme& t = ui::default_theme())
{
    const bool caching = caches.size() == series.size();
    size_t index = 0;
    for (auto& s : series) {
        SeriesDrawCache* slot = caching ? &caches[index] : nullptr;
        const Color color = series_color(s.style().color, index++, t);
        if (s.size() < 2) continue;

        std::vector<Point> pts;
        if (slot && slot->valid && slot->revision == data_revision
            && slot->data_size == s.size() && slot->map == map) {
            pts = slot->pts;
        } else {
            // A series much denser than the plot is wide pays O(N) transform + allocation
            // here and O(N) per-segment rendering in the backend, for output no pixel can
            // show (measured by the perf lab: ~260 ms/publish at 1M points). Min-max
            // decimation is the exact visual envelope at <= 2 points per pixel column;
            // non-monotonic-x series keep the full-fidelity path — their back-and-forth
            // line shape IS the data.
            const float plot_w = map.right().raw() - map.left().raw();
            const bool decimate = plot_w > 0.f
                && s.size() > static_cast<size_t>(plot_w) * 4
                && series_is_monotonic_x(s);

            if (decimate) {
                pts = decimated_series_points(s, map);
            } else {
                pts.reserve(s.size());
                struct PushState {
                    PixelScale scale;
                    std::vector<Point>* pts;
                };
                PushState state{PixelScale{map}, &pts};
                auto visit = [](void* ctx, double x, double y) {
                    auto& st = *static_cast<PushState*>(ctx);
                    st.pts->push_back(st.scale.at(x, y));
                };
                using Elem = std::remove_cvref_t<decltype(s)>;
                if constexpr (ScannableSeries<Elem>) {
                    if (s.has_scan()) {
                        s.scan(&state, visit);
                    } else {
                        for (size_t i = 0; i < s.size(); ++i)
                            visit(&state, s.x(i), s.y(i));
                    }
                } else {
                    for (size_t i = 0; i < s.size(); ++i)
                        visit(&state, s.x(i), s.y(i));
                }
            }

            if (slot)
                *slot = SeriesDrawCache{pts, map, data_revision, s.size(), decimate, true};
        }

        if (s.style().fill) {
            std::vector<Point> strip;
            strip.reserve(pts.size() * 2);
            const Y baseline_y = map.to_pixel(0.0, s.style().baseline).y;
            for (const auto& p : pts) {
                strip.push_back(p);
                strip.push_back(Point{p.x, baseline_y});
            }
            dl.filled_polygon(std::move(strip), Color::rgba(color.r, color.g, color.b, 40));
        }

        dl.polyline(std::move(pts), color, s.style().thickness);
    }
}

struct LegendEntry {
    std::string name;
    Color color;
};

// The series that have a name, in order.
template <typename SeriesRange>
std::vector<LegendEntry> legend_of(const SeriesRange& series, const Theme& t)
{
    std::vector<LegendEntry> out;
    std::size_t place = 0;
    for (const auto& s : series) {
        const Color color = series_color(s.style().color, place++, t);
        if (!s.style().name.empty()) out.push_back({s.style().name, color});
    }
    return out;
}

// At the top right of the plot, over the series: as many as fit in most of its height, then how many more there are.
void draw_legend(DrawList& dl, const PlotMapping& map, std::vector<LegendEntry> entries, const Theme& t);

// `label`: the "(x, y)" box by the crosshair; off while another tooltip (a grid cell's) is shown.
inline void draw_cursor(DrawList& dl, const PlotMapping& map,
                        const CursorState& cursor, const Theme& t, bool label = true,
                        const std::function<std::string(double)>& x_format = {},
                        const std::function<std::string(double)>& y_format = {})
{
    if (!cursor.visible) return;

    auto px = map.to_pixel(cursor.data_x, cursor.data_y);
    Color crosshair_color = Color::rgba(t.text_muted.r, t.text_muted.g, t.text_muted.b, 80);

    dl.line(Point{px.x, map.top()},
            Point{px.x, map.bottom()}, crosshair_color, 1.f);
    dl.line(Point{map.left(), px.y},
            Point{map.right(), px.y}, crosshair_color, 1.f);
    if (!label) return;

    const auto said = [](const auto& format, double v) { return format ? format(v) : fmt::format("{:.4g}", v); };
    auto text = fmt::format("({}, {})", said(x_format, cursor.data_x), said(y_format, cursor.data_y));
    const float width = text_width(t.measurer, text, label_font_size) + 4.f;
    X tx = px.x + DX{10.f};
    Y ty = px.y - DY{20.f};
    if (tx + DX{width} > map.right()) tx = std::max(map.left() + DX{2.f}, px.x - DX{10.f + width});
    if (ty < map.top()) ty = px.y + DY{10.f};

    dl.filled_rect(Rect{Point{tx - DX{2.f}, ty - DY{2.f}}, Size{Width{width}, Height{18.f}}}, t.surface);
    dl.text(std::move(text), Point{tx, ty}, label_font_size, t.text);
}

inline void draw_vertical_cursor(DrawList& dl, const PlotMapping& map,
                                 double data_x, bool visible, const Theme& t)
{
    if (!visible) return;
    auto px = map.to_pixel(data_x, 0.0);
    Color crosshair_color = Color::rgba(t.text_muted.r, t.text_muted.g, t.text_muted.b, 80);
    dl.line(Point{px.x, map.top()}, Point{px.x, map.bottom()}, crosshair_color, 1.f);
}

// Marks each series' nearest sample to `data_x` with a small dot and its value --
// used for a shared (x-only) cursor across a PlotGroup, where each panel has its own
// y-scale and no single mouse-derived y-value would be meaningful across panels.
template <typename SeriesRange>
void draw_series_values_at_cursor(DrawList& dl, const PlotMapping& map,
                                  const SeriesRange& series, double data_x, const Theme& t,
                                  const std::function<std::string(double)>& y_format = {})
{
    std::size_t place = 0;
    for (auto& s : series) {
        const Color color = series_color(s.style().color, place++, t);
        if (s.size() == 0) continue;

        struct NearestState {
            double data_x;
            double best_dist = 0.0;
            double nearest_x = 0.0;
            double nearest_y = 0.0;
            bool first = true;
        };
        NearestState state{data_x};
        auto visit = [](void* ctx, double x, double y) {
            auto& st = *static_cast<NearestState*>(ctx);
            double dist = std::abs(x - st.data_x);
            if (st.first || dist < st.best_dist) {
                st.best_dist = dist;
                st.nearest_x = x;
                st.nearest_y = y;
                st.first = false;
            }
        };
        using Elem = std::remove_cvref_t<decltype(s)>;
        if constexpr (ScannableSeries<Elem>) {
            if (s.has_scan()) {
                s.scan(&state, visit);
            } else {
                for (size_t i = 0; i < s.size(); ++i) visit(&state, s.x(i), s.y(i));
            }
        } else {
            for (size_t i = 0; i < s.size(); ++i) visit(&state, s.x(i), s.y(i));
        }

        double value = state.nearest_y;
        auto px = map.to_pixel(state.nearest_x, value);
        if (px.y < map.top() || px.y > map.bottom()) continue;

        dl.circle(px, 3.f, color, 0.f);

        auto label = y_format ? y_format(value) : fmt::format("{:.4g}", value);
        Width label_w{text_width(t.measurer, label, label_font_size)};
        X tx = px.x + DX{8.f};
        Y ty = px.y - DY{16.f};
        if (tx + DX{label_w.raw()} + DX{4.f} > map.right())
            tx = px.x - DX{8.f} - DX{label_w.raw()};
        if (ty < map.top()) ty = px.y + DY{4.f};

        dl.filled_rect(Rect{Point{tx - DX{2.f}, ty - DY{2.f}}, Size{label_w + Width{4.f}, Height{16.f}}}, t.surface);
        dl.text(std::move(label), Point{tx, ty}, label_font_size, color);
    }
}

inline Width widest_label(const TickArrays& ticks, const TextMeasurer* m)
{
    if (ticks.y_labels.empty()) return widest_y_tick_label(ticks.y, m);
    float widest = 0.f;
    for (const std::string& label : ticks.y_labels) widest = std::max(widest, text_width(m, label, tick_font_size));
    return Width{widest};
}

inline void draw_axes_labels(DrawList& dl, const PlotMapping& map, const TickArrays& ticks,
                             const std::string& x_label, const std::string& y_label,
                             const Theme& t, bool draw_x_axis = true, const NameAxis* names = nullptr)
{
    // X+X has no defined result (adding two absolute positions is meaningless),
    // so the midpoint is computed via the algebraically valid a + (b-a)/2 form.
    X cx = map.left() + (map.right() - map.left()) / 2.f;

    const std::string x_title = x_label.empty() || ticks.during.empty() ? x_label + ticks.during : x_label + ", " + ticks.during;
    if (draw_x_axis && !x_title.empty()) {
        const float w = text_width(t.measurer, x_title, label_font_size);
        const float under_ticks = tick_gap + x_label_room(names, t.measurer).raw();
        dl.text(x_title, Point{cx - DX{w / 2.f}, map.bottom() + DY{under_ticks}}, label_font_size, t.text);
    }

    if (!y_label.empty()) {
        const float title_h = line_height(t.measurer, label_font_size);
        X lx = map.left() - DX{tick_gap + (ticks.lanes ? ticks.lanes->widest : widest_label(ticks, t.measurer)).raw() + title_gap + title_h / 2.f};
        Y cy = map.top() + (map.bottom() - map.top()) / 2.f;
        dl.text(y_label, Point{lx, cy}, label_font_size, t.text, 90.f, TextAnchor::Center);
    }
}

} // namespace prism::plot
