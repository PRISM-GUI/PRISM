#pragma once
#include <prism/core/field.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/input/input_event.hpp>
#include <prism/ui/widget_node.hpp>
#include <prism/widgets/plot_render.hpp>
#include <prism/widgets/plot_spans.hpp>
#include <prism/profile/profile.hpp>
#include <prism/app/widget_tree.hpp>
#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <span>
#include <memory>
#include <cmath>

namespace prism::plot {
using namespace prism::core;
using namespace prism::render;
using namespace prism::input;
using namespace prism::ui;
using namespace prism::app;

template <typename T>
// A plot reads size() once per scan, then x(i) and y(i) for every index below that count. The
// three calls must agree for one scan: a source that shrinks in between is read past its end.
// A source a worker refills therefore holds a snapshot, or a ring buffer of fixed capacity that
// returns a default value past its end.
concept PlotSource = requires(const T& src, size_t i) {
    { src.size() } -> std::convertible_to<size_t>;
    { src.x(i) } -> std::convertible_to<double>;
    { src.y(i) } -> std::convertible_to<double>;
};

struct XYData {
    std::vector<double> xs;
    std::vector<double> ys;
    size_t size() const { return xs.size(); }
    double x(size_t i) const { return xs[i]; }
    double y(size_t i) const { return ys[i]; }
};

struct SeriesStyle {
    Color color = Color::rgba(0, 140, 200);
    float thickness = 2.f;
    bool fill = false;
    double baseline = 0.0;
};

class Series {
  public:
    // One erased pass over all samples: a single indirect call per scan instead
    // of two std::function dispatches per sample. The loop lives in the
    // constructor's lambda, so per-sample x()/y() on the concrete source inline
    // there; the visitor stays a plain function pointer (a std::function visitor
    // would just move the per-sample dispatch one level down).
    using SampleVisit = void(void*, double, double);

    Series() = default;

    template <PlotSource S>
    Series(S source, SeriesStyle s)
        : style_(s)
    {
        auto shared = std::make_shared<S>(std::move(source));
        size_fn_ = [shared]() { return shared->size(); };
        x_fn_ = [shared](size_t i) { return shared->x(i); };
        y_fn_ = [shared](size_t i) { return shared->y(i); };
        scan_fn_ = [shared](void* ctx, SampleVisit* visit) {
            const size_t n = shared->size();
            for (size_t i = 0; i < n; ++i) visit(ctx, shared->x(i), shared->y(i));
        };
    }

    size_t size() const { return size_fn_ ? size_fn_() : 0; }
    double x(size_t i) const { return x_fn_(i); }
    double y(size_t i) const { return y_fn_(i); }
    bool has_scan() const { return static_cast<bool>(scan_fn_); }
    void scan(void* ctx, SampleVisit* visit) const
    {
        if (scan_fn_) scan_fn_(ctx, visit);
    }
    const SeriesStyle& style() const { return style_; }

  private:
    std::function<size_t()> size_fn_;
    std::function<double(size_t)> x_fn_;
    std::function<double(size_t)> y_fn_;
    std::function<void(void*, SampleVisit*)> scan_fn_;
    SeriesStyle style_;
};

struct ViewTransform {
    double offset_x = 0.0;
    double offset_y = 0.0;
    double scale_x = 1.0;
    double scale_y = 1.0;
    bool operator==(const ViewTransform&) const = default;
};

enum class DragMode { None, Pan };

constexpr double zoom_base = 1.1;

// Refresh cadence for steady-size streaming data (e.g. a full ring buffer: every
// frame carries new samples but the fitted range barely moves). Growing data refits
// immediately (the size key changes); same-size data reuses the cached fit for this
// many renders between full rescans, so the per-frame fit cost drops to ~zero and a
// new extreme shows up at most this many frames late.
// simplify: fixed frame count, not time- or epsilon-based; upgrade when a use case
// needs fresher ranges (e.g. alarm thresholds that must appear instantly).
// -> skipped: per-axis refit; a miss scans both axes so a later auto_fit flip on one
//    axis reuses a true fit instead of a stale manual range. Add when asymmetric
//    auto/manual configs show up in profiles.
constexpr int auto_fit_throttle_frames = 30;

struct AutoFitCache {
    AxisRange x{};
    AxisRange y{};
    size_t data_key = 0;
    int frames_since_fit = 0;
    bool valid = false;
};

// Identity of the data a fit was computed from: series count plus total samples.
// Any fixed-size key can collide in theory (a same-size series swap reuses the old
// fit); a false hit only delays the correct range by at most the throttle window,
// since the frame counter still advances and forces a refit on expiry.
template <typename SeriesRange>
size_t auto_fit_data_key(const SeriesRange& series)
{
    size_t key = 0;
    for (auto& s : series) {
        key ^= s.size() + 0x9e3779b97f4a7c15ULL + (key << 6) + (key >> 2);
    }
    return key;
}

// The data ranges of a plot's line series and graph kinds together. Without kinds, exactly the
// series' fit (padded 5%); kinds fit exactly (a lane axis starts at lane 0, not 5% below).
template <typename SeriesRange>
BothAxisFit fit_plot_content(const SeriesRange& series, std::span<const GraphKind> kinds)
{
    if (kinds.empty()) return auto_fit_ranges(series);
    const bool any_samples = std::ranges::any_of(series, [](const auto& s) { return s.size() > 0; });
    return any_samples ? fit_union(fit_kinds(kinds), auto_fit_ranges(series)) : fit_kinds(kinds);
}

struct ResolvedRanges {
    AxisRange x;
    AxisRange y;
};

// The effective ranges for one render: stored ranges when not auto-fitting, the
// cached fit while the data is unchanged, or a fresh full rescan (updating the
// cache) when the data grew or the throttle expired. Returned ranges always have
// auto_fit == false, so compute_mapping applies the view without rescanning.
// A kind's data never changes once added (adding or removing one invalidates the cache), so the
// key needs only the series.
template <typename SeriesRange>
ResolvedRanges resolve_auto_fit_ranges(const Field<AxisRange>& xr, const Field<AxisRange>& yr,
                                       const SeriesRange& series, AutoFitCache& cache,
                                       std::span<const GraphKind> kinds = {})
{
    AxisRange ex = xr.get();
    AxisRange ey = yr.get();
    if (!ex.auto_fit && !ey.auto_fit) return {ex, ey};

    const size_t key = auto_fit_data_key(series);
    if (cache.valid && cache.data_key == key
        && cache.frames_since_fit < auto_fit_throttle_frames) {
        ++cache.frames_since_fit;
        return {ex.auto_fit ? cache.x : ex, ey.auto_fit ? cache.y : ey};
    }

    BothAxisFit fitted = fit_plot_content(series, kinds);
    cache.x = fitted.x;
    cache.y = fitted.y;
    cache.x.auto_fit = false;
    cache.y.auto_fit = false;
    cache.data_key = key;
    cache.frames_since_fit = 0;
    cache.valid = true;
    return {ex.auto_fit ? cache.x : ex, ey.auto_fit ? cache.y : ey};
}

// Plain values, not Fields: a caller with computed ranges passes them as they are, with no
// temporary Field (each one allocates its listener state). A Field still converts implicitly.
inline PlotMapping compute_mapping(Rect bounds,
                                   const AxisRange& xr,
                                   const AxisRange& yr,
                                   const ViewTransform& vt,
                                   std::span<const Series> series,
                                   bool draw_x_axis = true,
                                   const TextMeasurer* measurer = nullptr,
                                   AxisTitles titles = {},
                                   const LaneAxis* lanes = nullptr)
{
    AxisRange eff_x = xr;
    AxisRange eff_y = yr;

    if (eff_x.auto_fit || eff_y.auto_fit) {
        BothAxisFit fitted = auto_fit_ranges(series);
        if (eff_x.auto_fit) eff_x = fitted.x;
        if (eff_y.auto_fit) eff_y = fitted.y;
    }

    auto& v = vt;
    eff_x = PlotMapping::apply_view(eff_x, v.offset_x, v.scale_x);
    eff_y = PlotMapping::apply_view(eff_y, v.offset_y, v.scale_y);

    // With no x-axis to label (a stacked panel that isn't the group's bottom one),
    // the tick-label-sized bottom margin would otherwise sit empty -- collapse it
    // to match the top margin instead, so the plot's own box fills the canvas.
    const Height bottom = bottom_margin(measurer, titles, draw_x_axis);
    const Height plot_h = bounds.extent.h - margin_top - bottom;
    const Width left = lanes ? left_margin(lane_ticks(eff_y, plot_h, measurer), measurer, titles, lanes)
                             : left_margin(eff_y, measurer, titles);
    Rect plot_area{
        Point{bounds.origin.x + DX{left.raw()},
              bounds.origin.y + DY{margin_top.raw()}},
        Size{bounds.extent.w - left - margin_right, plot_h},
    };

    return PlotMapping{eff_x, eff_y, plot_area};
}

// Whether wheel zoom and drag pan move y too. Auto: not in a plot of spans and no line series,
// whose y axis is lanes.
enum class ZoomAxes { Auto, Both, XOnly };

// The graph kinds of a plot (a PlotModel, each PlotPanel) and the pointer's state over them: the
// hovered span gets a tooltip, a click selects a span (outlined) or clears the selection.
class KindLayer {
  public:
    Field<std::vector<std::string>> lane_labels{};   // y axis names by lane; empty: lane numbers
    Field<std::optional<SpanHit>> hovered{};
    Field<std::optional<SpanHit>> selected{};
    ZoomAxes zoom_axes = ZoomAxes::Auto;
    // Called on every click on a span, the selected one included (selected does not change then).
    std::function<void(const SpanHit&)> on_span_click;
    // Render-path memo: last auto-fit result (app-thread-local; canvas runs app-side).
    AutoFitCache autofit_cache{};

    // Each returns the spans' slot, the SpanHit::kind of their hits.
    std::size_t add_spans(SpanData data, SpanStyle style = {});
    std::size_t add_spans(std::vector<Span> spans, SpanStyle style = {})
    {
        return add_spans(SpanData{std::move(spans)}, std::move(style));
    }
    template <SpanSource S>
        requires(!std::same_as<std::remove_cvref_t<S>, SpanData>)
    std::size_t add_spans(const S& source, SpanStyle style = {})
    {
        return add_spans(SpanData{source}, std::move(style));
    }
    // Removing or clearing renumbers the slots, so it clears hovered and selected.
    void remove_spans(std::size_t index);
    void clear_spans();
    std::size_t spans_count() const { return kinds_.size(); }

    std::span<const GraphKind> kinds() const { return kinds_; }
    // The lane y axis; nullopt without kinds (the numeric y axis).
    std::optional<LaneAxis> lane_axis() const;
    bool locks_y(bool has_series) const;

    // Spans, drawn under the line series inside the plot's clip (local mapping).
    void draw_kinds(DrawList& dl, const PlotMapping& map, const Theme& t);
    // The selected span's outline and the hovered one's tooltip, over everything else.
    void draw_kind_overlay(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x,
                           const DurationFormat& x_format) const;
    // Hover and click, after the plot's own input (pan, zoom), with the mapping that input used.
    // `press_was_here`: the left button went down on this plot (at `press_at`).
    void route_kind_input(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at);

  private:
    std::optional<SpanHit> hit(const PlotMapping& map, Point p) const;
    void forget_pointer_state();

    std::vector<GraphKind> kinds_;
    std::vector<KindDrawCache> caches_;   // slot-aligned with kinds_
};

template <PlotCursor C>
void render_plot_panel(DrawList& dl, Rect bounds, const WidgetNode& node,
                       const AxisRange& x_range, const AxisRange& y_range,
                       const ViewTransform& view, const Field<C>& cursor,
                       std::span<const Series> series,
                       const std::string& x_label, const std::string& y_label,
                       bool draw_x_axis,
                       const std::function<std::string(double)>& x_tick_format = {},
                       uint32_t data_revision = 0,
                       std::span<SeriesDrawCache> draw_caches = {},
                       KindLayer* kinds = nullptr)
{
    PRISM_PROFILE_SCOPE("plot");
    auto& t = *node.theme;
    const std::optional<LaneAxis> lane_axis = kinds ? kinds->lane_axis() : std::nullopt;
    const LaneAxis* lanes = lane_axis ? &*lane_axis : nullptr;
    const auto [map, ticks] = [&] {
        PRISM_PROFILE_SCOPE("plot mapping and ticks");
        auto m = compute_mapping(bounds, x_range, y_range, view, series, draw_x_axis, t.measurer,
                                 AxisTitles{.x = !x_label.empty(), .y = !y_label.empty()}, lanes);
        auto tk = compute_ticks(m, t.measurer, lanes);
        return std::pair{m, tk};
    }();
    draw_background(dl, map.plot_area, t);

    // Inside clip_push, coordinates are local (origin = {0,0})
    PlotMapping local_map = map;
    local_map.plot_area.origin = Point{X{0}, Y{0}};

    dl.clip_push(map.plot_area.origin, map.plot_area.extent);
    draw_grid_lines(dl, local_map, ticks, t);
    if (lanes) {
        PRISM_PROFILE_SCOPE("plot kinds");
        kinds->draw_kinds(dl, local_map, t);
    }
    {
        PRISM_PROFILE_SCOPE("plot series");
        draw_series(dl, local_map, series, data_revision, draw_caches);
    }
    if constexpr (requires (C c) { c.data_y; }) {
        // A lane's y value means nothing to read: a plot with lanes shows the x line only.
        if (lanes) draw_vertical_cursor(dl, local_map, cursor.get().data_x, cursor.get().visible, t);
        else draw_cursor(dl, local_map, cursor.get(), t);
    } else {
        // A PlotGroup's cursor is shared and x-only -- a mouse-derived y-value from
        // whichever panel is hovered wouldn't mean anything in a sibling panel's own
        // y-scale. Instead, each panel independently looks up its own series' nearest
        // sample to the shared data_x and labels that value.
        auto c = cursor.get();
        draw_vertical_cursor(dl, local_map, c.data_x, c.visible, t);
        if (c.visible)
            draw_series_values_at_cursor(dl, local_map, series, c.data_x, t);
    }
    if (lanes) kinds->draw_kind_overlay(dl, local_map, t, cursor.get().data_x, x_tick_format);
    dl.clip_pop();
    PRISM_PROFILE_SCOPE("plot labels");
    draw_tick_labels(dl, map, ticks, t, draw_x_axis, x_tick_format);
    draw_axes_labels(dl, map, ticks, x_label, y_label, t, draw_x_axis);
}

// Returns the mapping the event was read with (before any pan or zoom it made).
template <PlotCursor C>
PlotMapping route_plot_input(const InputEvent& ev, WidgetNode& nd, Rect bounds,
                      Field<AxisRange>& x_range, Field<AxisRange>& y_range,
                      Field<ViewTransform>& view, Field<C>& cursor,
                      DragMode& drag_mode, Point& drag_start_pixel,
                      ViewTransform& drag_start_view,
                       std::span<const Series> series,
                       bool draw_x_axis = true,
                       const std::function<void()>& on_reset_view = {},
                       AutoFitCache* fit_cache = nullptr,
                       AxisTitles titles = {},
                       std::span<const GraphKind> kinds = {},
                       const LaneAxis* lanes = nullptr,
                       bool lock_y = false)
{
    // The same margins the plot was drawn with, so a pixel means the same data point.
    const TextMeasurer* measurer = nd.theme ? nd.theme->measurer : nullptr;
    const auto map = [&] {
        AutoFitCache one_off;
        auto resolved = resolve_auto_fit_ranges(x_range, y_range, series, fit_cache ? *fit_cache : one_off, kinds);
        return compute_mapping(bounds, resolved.x, resolved.y, view, series, draw_x_axis,
                               measurer, titles, lanes);
    }();

    // A PlotPanel needs to reset every sibling panel in its PlotGroup (shared x-axis,
    // per-panel y-axes), not just the fields this call was handed -- on_reset_view lets
    // the caller supply that wider reset; PlotModel (a single, ungrouped plot) has
    // nothing wider to reset, so it leaves on_reset_view unset and falls back here.
    auto reset_view = [&] {
        if (on_reset_view) { on_reset_view(); return; }
        view.set(ViewTransform{});
        x_range.set(AxisRange{});
        y_range.set(AxisRange{});
    };

    auto freeze_auto_fit = [&] {
        auto xr = x_range.get();
        auto yr = y_range.get();
        if (xr.auto_fit || (yr.auto_fit && !lock_y)) {
            BothAxisFit fitted = fit_plot_content(series, kinds);
            if (xr.auto_fit) {
                xr = fitted.x;
                xr.auto_fit = false;
                x_range.set(xr);
            }
            if (yr.auto_fit && !lock_y) {
                yr = fitted.y;
                yr.auto_fit = false;
                y_range.set(yr);
            }
        }
    };

    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        if (drag_mode == DragMode::Pan) {
            float dx_px = mm->position.x.raw() - drag_start_pixel.x.raw();
            float dy_px = mm->position.y.raw() - drag_start_pixel.y.raw();

            double data_dx = dx_px / map.plot_area.extent.w.raw()
                             * (map.x_range.max - map.x_range.min);
            double data_dy = lock_y ? 0.0
                                    : -(dy_px / map.plot_area.extent.h.raw()
                                        * (map.y_range.max - map.y_range.min));

            auto v = drag_start_view;
            v.offset_x -= data_dx;
            v.offset_y -= data_dy;
            view.set(v);
        }

        if (map.plot_area.contains(mm->position)) {
            auto [dx, dy] = map.to_data(mm->position);
            if constexpr (requires (C c) { c.data_y; })
                cursor.set(C{dx, dy, true});
            else
                cursor.set(C{dx, true});
        } else {
            auto c = cursor.get();
            if (c.visible) {
                // `cc` (not `c`) avoids shadowing the already-declared local `c` above.
                if constexpr (requires (C cc) { cc.data_y; })
                    cursor.set(C{c.data_x, c.data_y, false});
                else
                    cursor.set(C{c.data_x, false});
            }
        }

    } else if (auto* mb = std::get_if<MouseButton>(&ev)) {
        if (mb->button == buttons::left) {
            if (mb->pressed) {
                drag_mode = DragMode::Pan;
                drag_start_pixel = mb->position;
                drag_start_view = view.get();

                freeze_auto_fit();
            } else {
                drag_mode = DragMode::None;
            }
        } else if (mb->button == buttons::right && mb->pressed) {
            if (map.plot_area.contains(mb->position))
                reset_view();
        }

    } else if (auto* ms = std::get_if<MouseScroll>(&ev)) {
        X px = ms->position.x;
        Y py = ms->position.y;

        bool in_plot = map.plot_area.contains(ms->position);
        // No visible x-axis strip to hover over when it's suppressed -- no dedicated
        // x-only-zoom hotspot for a panel whose x-axis isn't drawn.
        bool in_x_axis = draw_x_axis
                          && (px >= map.left() && px <= map.right()
                          && py > map.bottom() && py <= bounds.origin.y + DY{bounds.extent.h.raw()});
        bool in_y_axis = (py >= map.top() && py <= map.bottom()
                          && px >= bounds.origin.x && px < map.left());

        if (!in_plot && !in_x_axis && !in_y_axis) return map;

        freeze_auto_fit();

        double factor = std::pow(zoom_base, ms->dy.raw());
        Point clamp_pt{std::clamp(px, map.left(), map.right()),
                       std::clamp(py, map.top(), map.bottom())};
        auto [data_x, data_y] = map.to_data(clamp_pt);

        auto zoom_axis = [factor](double& scale, double& offset,
                                  double data_anchor, AxisRange base) {
            double old = scale;
            scale *= factor;
            double center = (base.min + base.max) / 2.0;
            offset = data_anchor - center
                     + (center + offset - data_anchor) * old / scale;
        };

        auto v = view.get();
        if (in_plot || in_x_axis)
            zoom_axis(v.scale_x, v.offset_x, data_x, x_range.get());
        if ((in_plot || in_y_axis) && !lock_y)
            zoom_axis(v.scale_y, v.offset_y, data_y, y_range.get());

        view.set(v);

    } else if (auto* kp = std::get_if<KeyPress>(&ev)) {
        if (kp->key == keys::m) reset_view();
    }
    return map;
}

// A plot of line series (add_series) and spans (add_spans, see KindLayer).
struct PlotModel : KindLayer {
    // Reactive state
    Field<AxisRange> x_range{};
    Field<AxisRange> y_range{};
    Field<std::string> x_label{""};
    Field<std::string> y_label{""};
    Field<ViewTransform> view{};
    Field<CursorState> cursor{};
    Field<uint32_t> revision{0};
    std::function<std::string(double)> x_tick_format;  // empty => plain numeric ticks

    // Transient interaction state
    DragMode drag_mode = DragMode::None;
    Point drag_start_pixel{};
    ViewTransform drag_start_view{};

    // Series management
    template <PlotSource S>
    void add_series(S source, SeriesStyle style)
    {
        series_.emplace_back(std::move(source), style);
        draw_caches_.clear();
    }

    void add_series(std::vector<double> xs, std::vector<double> ys, SeriesStyle style)
    {
        add_series(XYData{std::move(xs), std::move(ys)}, style);
    }

    void remove_series(size_t index)
    {
        if (index < series_.size()) {
            series_.erase(series_.begin() + static_cast<ptrdiff_t>(index));
            draw_caches_.clear();
        }
    }

    void clear_series() { series_.clear(); draw_caches_.clear(); }
    size_t series_count() const { return series_.size(); }
    size_t series_len(size_t index) const { return index < series_.size() ? series_[index].size() : 0; }

    void reset_view()
    {
        view.set(ViewTransform{});
        x_range.set(AxisRange{});
        y_range.set(AxisRange{});
    }

    void notify()
    {
        revision.set(revision.get() + 1);
    }

    // Canvas interface
    // The fields vb.canvas(plot) repaints on, so placing a plot needs no depends_on.
    auto watched_fields()
    {
        return std::tie(x_range, y_range, x_label, y_label, view, cursor, revision, lane_labels, hovered, selected);
    }

    void canvas(DrawList& dl, Rect bounds, const WidgetNode& node)
    {
        auto resolved = [&] {
            PRISM_PROFILE_SCOPE("plot auto-fit");
            return resolve_auto_fit_ranges(x_range, y_range, std::span<const Series>(series_),
                                           autofit_cache, kinds());
        }();
        if (draw_caches_.size() != series_.size())
            draw_caches_.assign(series_.size(), SeriesDrawCache{});
        render_plot_panel(dl, bounds, node, resolved.x, resolved.y, view.get(), cursor,
                          std::span<const Series>(series_), x_label.get(), y_label.get(), true,
                          x_tick_format, revision.get(), std::span<SeriesDrawCache>(draw_caches_), this);
    }

    void handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds);

    // The mapping the plot is drawn with in `bounds`: data to canvas pixels, e.g. to place a
    // synthetic event or read where a span is.
    PlotMapping mapping(Rect bounds, const TextMeasurer* m = nullptr)
    {
        auto resolved = resolve_auto_fit_ranges(x_range, y_range, std::span<const Series>(series_),
                                                autofit_cache, kinds());
        const auto lanes = lane_axis();
        return compute_mapping(bounds, resolved.x, resolved.y, view.get(), std::span<const Series>(series_), true, m,
                               titles(), lanes ? &*lanes : nullptr);
    }

  private:
    AxisTitles titles() const { return AxisTitles{.x = !x_label.get().empty(), .y = !y_label.get().empty()}; }

    std::vector<Series> series_;
    // Per-series memoized polylines, slot-aligned with series_ (cleared on any
    // series add/remove; keyed on revision + map inside draw_series).
    std::vector<SeriesDrawCache> draw_caches_;
};

inline void PlotModel::handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds)
{
    const bool press_was_here = drag_mode == DragMode::Pan;
    const auto lanes = lane_axis();
    const PlotMapping map = route_plot_input(ev, nd, bounds, x_range, y_range, view, cursor,
                                             drag_mode, drag_start_pixel, drag_start_view,
                                             std::span<const Series>(series_), true, {}, &autofit_cache, titles(),
                                             kinds(), lanes ? &*lanes : nullptr, locks_y(!series_.empty()));
    route_kind_input(ev, map, press_was_here, drag_start_pixel);
}

class PlotGroup;

// One panel of a PlotGroup: line series and spans (see KindLayer) over the group's shared x axis.
class PlotPanel : public KindLayer {
  public:
    Field<AxisRange> y_range{};
    Field<ViewTransform> y_view{};   // this panel's own y pan/zoom (offset_y/scale_y only --
                                     // x pan/zoom is shared via PlotGroup::x_view instead)
    Field<std::string> y_label{""};
    Field<uint32_t> revision{0};

    DragMode drag_mode = DragMode::None;
    Point drag_start_pixel{};
    ViewTransform drag_start_view{};

    explicit PlotPanel(std::string label) : y_label(std::move(label)) {}

    template <PlotSource S>
    void add_series(S source, SeriesStyle style)
    {
        series_.emplace_back(std::move(source), style);
        draw_caches_.clear();
    }

    void add_series(std::vector<double> xs, std::vector<double> ys, SeriesStyle style)
    {
        add_series(XYData{std::move(xs), std::move(ys)}, style);
    }

    void clear_series() { series_.clear(); draw_caches_.clear(); }
    void notify() { revision.set(revision.get() + 1); }

    // The fields vb.canvas(panel) repaints on: its own and its group's shared x-state.
    // Defined after PlotGroup (incomplete type here).
    std::tuple<Field<AxisRange>&, Field<ViewTransform>&, Field<PlotGroupCursor>&, Field<std::string>&,
               Field<AxisRange>&, Field<ViewTransform>&, Field<std::string>&, Field<uint32_t>&,
               Field<std::vector<std::string>>&, Field<std::optional<SpanHit>>&, Field<std::optional<SpanHit>>&>
    watched_fields();

    // Fixed 3-arg signatures -- vb.canvas(panel) requires exactly `canvas(dl, r, n)` /
    // `handle_canvas_input(ev, nd, r)` (see widget_node.hpp's node_canvas()), so the group's
    // shared x-state can't be passed as a call parameter. PlotPanel reaches it through the
    // `group_` back-pointer set by PlotGroup::add_plot() instead.
    void canvas(DrawList& dl, Rect bounds, const WidgetNode& node);
    void handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds);
    // The mapping the panel is drawn with in `bounds` (see PlotModel::mapping).
    PlotMapping mapping(Rect bounds, const TextMeasurer* m = nullptr);

  private:
    friend class PlotGroup;
    PlotGroup* group_ = nullptr;   // set by PlotGroup::add_plot(); never null once added
    bool draw_x_axis_ = false;     // true only for the group's current last panel
    std::vector<Series> series_;
    // Per-series memoized polylines, slot-aligned with series_ (see PlotModel).
    std::vector<SeriesDrawCache> draw_caches_;

    // The group's shared x pan/zoom with this panel's own y pan/zoom merged in.
    // Defined after PlotGroup (incomplete type here).
    ViewTransform merged_transform() const;
    AxisTitles titles() const;
};

class PlotGroup {
  public:
    Field<AxisRange> x_range{};
    Field<ViewTransform> x_view{};
    Field<PlotGroupCursor> cursor{};
    Field<std::string> x_label{""};
    std::function<std::string(double)> x_tick_format;  // empty => plain numeric ticks

    PlotGroup() = default;
    PlotGroup(PlotGroup&&) = delete;
    PlotGroup& operator=(PlotGroup&&) = delete;

    // node_canvas() captures &panel by reference into the widget tree for the panel's
    // lifetime, so panels must never move once added -- panels_ stores unique_ptr so the
    // owning vector can grow (on later add_plot() calls) without invalidating references
    // returned by earlier add_plot() calls or the &panel captures inside the widget tree.
    PlotPanel& add_plot(std::string y_label = "")
    {
        if (!panels_.empty())
            panels_.back()->draw_x_axis_ = false;
        panels_.push_back(std::make_unique<PlotPanel>(std::move(y_label)));
        panels_.back()->group_ = this;
        panels_.back()->draw_x_axis_ = true;
        return *panels_.back();
    }

    void reset_view()
    {
        x_view.set(ViewTransform{});
        x_range.set(AxisRange{});
        for (auto& p : panels_) {
            p->y_range.set(AxisRange{});
            p->y_view.set(ViewTransform{});
        }
    }

    // Nested in its own vstack so the whole group is exactly one pane to
    // whatever outer container places it -- otherwise each panel would be an
    // independent sibling pane, and an outer split handle would only ever
    // drag the one panel physically adjacent to it (see wire_split_handles's
    // per-non-Handle-child pane counting in widget_tree.hpp). Panels have no
    // min_size, so they expand to fill the group's own allocated height
    // (whatever that is -- the vstack's default share of remaining space, or
    // whatever an outer handle drag sets it to), splitting it evenly.
    void view(WidgetTree::ViewBuilder& vb)
    {
        vb.vstack([&] {
            for (auto& p : panels_) {
                vb.canvas(*p);
            }
        });
    }

  private:
    std::vector<std::unique_ptr<PlotPanel>> panels_;
};

inline std::tuple<Field<AxisRange>&, Field<ViewTransform>&, Field<PlotGroupCursor>&, Field<std::string>&,
                  Field<AxisRange>&, Field<ViewTransform>&, Field<std::string>&, Field<uint32_t>&,
                  Field<std::vector<std::string>>&, Field<std::optional<SpanHit>>&, Field<std::optional<SpanHit>>&>
PlotPanel::watched_fields()
{
    return std::tie(group_->x_range, group_->x_view, group_->cursor, group_->x_label, y_range, y_view, y_label,
                    revision, lane_labels, hovered, selected);
}

inline AxisTitles PlotPanel::titles() const
{
    return AxisTitles{.x = !group_->x_label.get().empty(), .y = !y_label.get().empty()};
}

inline PlotMapping PlotPanel::mapping(Rect bounds, const TextMeasurer* m)
{
    auto resolved = resolve_auto_fit_ranges(group_->x_range, y_range, std::span<const Series>(series_),
                                            autofit_cache, kinds());
    const auto lanes = lane_axis();
    return compute_mapping(bounds, resolved.x, resolved.y, merged_transform(), std::span<const Series>(series_),
                           draw_x_axis_, m, titles(), lanes ? &*lanes : nullptr);
}

inline ViewTransform PlotPanel::merged_transform() const
{
    ViewTransform merged = group_->x_view.get();
    auto yv = y_view.get();
    merged.offset_y = yv.offset_y;
    merged.scale_y = yv.scale_y;
    return merged;
}

inline void PlotPanel::canvas(DrawList& dl, Rect bounds, const WidgetNode& node)
{
    const ViewTransform merged_view = merged_transform();

    auto resolved = resolve_auto_fit_ranges(group_->x_range, y_range,
                                            std::span<const Series>(series_), autofit_cache, kinds());
    if (draw_caches_.size() != series_.size())
        draw_caches_.assign(series_.size(), SeriesDrawCache{});
    render_plot_panel(dl, bounds, node, resolved.x, resolved.y, merged_view,
                      group_->cursor, std::span<const Series>(series_),
                      group_->x_label.get(), y_label.get(), draw_x_axis_,
                      group_->x_tick_format, revision.get(),
                      std::span<SeriesDrawCache>(draw_caches_), this);
}

inline void PlotPanel::handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds)
{
    Field<ViewTransform> merged_view{merged_transform()};

    // Resets the whole group (shared x-axis + every panel's own y-axis), not just this
    // panel's fields -- merged_view is reset to identity too so the split-back below
    // (which runs unconditionally after route_plot_input returns) re-writes the same
    // already-reset values instead of clobbering them with merged_view's stale pre-reset
    // state.
    auto reset_whole_group = [this, &merged_view] {
        group_->reset_view();
        merged_view.set(ViewTransform{});
    };

    const bool press_was_here = drag_mode == DragMode::Pan;
    const auto lanes = lane_axis();
    const PlotMapping map = route_plot_input(ev, nd, bounds, group_->x_range, y_range, merged_view,
                                             group_->cursor, drag_mode, drag_start_pixel, drag_start_view,
                                             std::span<const Series>(series_), draw_x_axis_, reset_whole_group,
                                             &autofit_cache, titles(), kinds(), lanes ? &*lanes : nullptr,
                                             locks_y(!series_.empty()));
    route_kind_input(ev, map, press_was_here, drag_start_pixel);

    auto result = merged_view.get();

    auto xr = group_->x_view.get();
    xr.offset_x = result.offset_x;
    xr.scale_x = result.scale_x;
    group_->x_view.set(xr);

    auto yr = y_view.get();
    yr.offset_y = result.offset_y;
    yr.scale_y = result.scale_y;
    y_view.set(yr);
}

} // namespace prism::plot
