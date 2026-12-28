#pragma once
#include <prism/core/field.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/input/input_event.hpp>
#include <prism/ui/widget_node.hpp>
#include <prism/widgets/plot_dates.hpp>
#include <prism/widgets/plot_powers.hpp>
#include <prism/widgets/plot_render.hpp>
#include <prism/widgets/plot_spans.hpp>
#include <prism/widgets/plot_bars.hpp>
#include <prism/widgets/plot_flame.hpp>
#include <prism/widgets/plot_grid_kind.hpp>
#include <prism/widgets/plot_timeline.hpp>
#include <prism/widgets/plot_waves.hpp>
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
    std::optional<Color> color{};   // none: the theme's for its place among the series, see default_series_colors
    float thickness = 2.f;
    bool fill = false;
    double baseline = 0.0;
    std::string name{};   // in the plot's legend; empty: not in it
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

// A plot's graph kinds, with the order its lanes sit in on y.
struct KindSet {
    std::span<const GraphKind> list;
    LaneOrder order = LaneOrder::TopDown;
    std::size_t min_lanes = 0;   // the lanes the plot names, even where no span is (a timeline's empty track)
};

// The data ranges of a plot's line series and graph kinds together. Without kinds, exactly the
// series' fit (padded 5%); kinds fit exactly (a lane axis starts at lane 0, not 5% below).
template <typename SeriesRange>
BothAxisFit fit_plot_content(const SeriesRange& series, KindSet kinds)
{
    if (kinds.list.empty()) return auto_fit_ranges(series);
    const auto kinds_fit = fit_kinds(kinds.list, kinds.order, kinds.min_lanes);
    if (!kinds_fit) return auto_fit_ranges(series);
    const bool any_samples = std::ranges::any_of(series, [](const auto& s) { return s.size() > 0; });
    if (!any_samples) return *kinds_fit;
    const BothAxisFit series_fit = auto_fit_ranges(series);
    if (std::ranges::any_of(kinds.list, [](const GraphKind& k) { return k.fit().has_value(); }))
        return fit_union(*kinds_fit, series_fit);
    return BothAxisFit{series_fit.x, fit_union(*kinds_fit, series_fit).y};   // named lanes only: no x of their own
}

struct ResolvedRanges {
    AxisRange x;
    AxisRange y;
};

// The effective ranges for one render: stored ranges when not auto-fitting, the
// cached fit while the data is unchanged, or a fresh full rescan (updating the
// cache) when the data grew or the throttle expired. Returned ranges always have
// auto_fit == false, so compute_mapping applies the view without rescanning.
// A kind's data changes only through its revision (a live grid's rows; adding or removing a kind
// invalidates the cache), so the key is the series, the kinds' revisions, the lane order and the named lanes. `count_frame` false reads the cache without
// spending a frame of its throttle (a group reading its other panels' fits).
template <typename SeriesRange>
ResolvedRanges resolve_auto_fit_ranges(const Field<AxisRange>& xr, const Field<AxisRange>& yr,
                                       const SeriesRange& series, AutoFitCache& cache,
                                       KindSet kinds = {}, bool count_frame = true)
{
    AxisRange ex = xr.get();
    AxisRange ey = yr.get();
    if (!ex.auto_fit && !ey.auto_fit) return {ex, ey};

    const size_t key = auto_fit_data_key(series) ^ (kinds.order == LaneOrder::TopDown ? 0u : 0x5bd1e995u)
                       ^ (kinds.min_lanes * 0x9e3779b1u) ^ size_t(kinds_revision(kinds.list) * 0xff51afd7ed558ccdULL);
    if (cache.valid && cache.data_key == key
        && cache.frames_since_fit < auto_fit_throttle_frames) {
        if (count_frame) ++cache.frames_since_fit;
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

// Whether the lanes have a fixed row height: a lane axis with a row height and no line series
// (whose y values share the axis).
inline bool has_fixed_rows(const LaneAxis* lanes, std::span<const Series> series)
{
    return lanes && lanes->row_px > 0.f && series.empty();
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
                                   const LaneAxis* lanes = nullptr,
                                   Width min_left = Width{0.f},
                                   Width min_right = Width{0.f},
                                   const NameAxis* names = nullptr)
{
    AxisRange eff_x = xr;
    AxisRange eff_y = yr;

    if (eff_x.auto_fit || eff_y.auto_fit) {
        BothAxisFit fitted = auto_fit_ranges(series);
        if (eff_x.auto_fit) eff_x = fitted.x;
        if (eff_y.auto_fit) eff_y = fitted.y;
    }

    auto& v = vt;
    const AxisRange whole_x = eff_x;
    eff_x = PlotMapping::apply_view(eff_x, v.offset_x, v.scale_x);
    eff_y = PlotMapping::apply_view(eff_y, v.offset_y, v.scale_y);

    // With no x-axis to label (a stacked panel that isn't the group's bottom one),
    // the tick-label-sized bottom margin would otherwise sit empty -- collapse it
    // to match the top margin instead, so the plot's own box fills the canvas.
    const Width own_left = plot_left_margin(eff_y, measurer, titles, lanes);
    const Width left = own_left.raw() < min_left.raw() ? min_left : own_left;
    const Width right{std::max(margin_right.raw(), min_right.raw())};   // a colour bar's room
    const NameAxis placed = names ? placed_names(*names, whole_x, bounds.extent.w - left - right, measurer) : NameAxis{};
    const Height bottom = bottom_margin(measurer, titles, draw_x_axis, names ? &placed : nullptr);
    Rect plot_area{
        Point{bounds.origin.x + DX{left.raw()},
              bounds.origin.y + DY{margin_top.raw()}},
        Size{bounds.extent.w - left - right,
             bounds.extent.h - margin_top - bottom},
    };
    if (has_fixed_rows(lanes, series))
        eff_y = lane_window(yr.max - yr.min, plot_area.extent.h.raw(), lane_row_px(*lanes, vt.scale_y), lanes->order,
                            vt.offset_y);

    return PlotMapping{eff_x, eff_y, plot_area, lanes ? lanes->order : LaneOrder::BottomUp};
}

// How far ZoomAxes::Both zooms the rows of a fixed-row plot.
constexpr double min_row_zoom = 0.1;
constexpr double max_row_zoom = 20.0;

// Whether wheel zoom and drag pan move y too. Auto: not in a plot of spans and no line series,
// whose y axis is lanes. Both with fixed rows (lane_height > 0): the wheel makes the rows taller or
// shorter, the drag scrolls them.
enum class ZoomAxes { Auto, Both, XOnly };

// The x range a click on `h` zooms to: the span's extent. A merged block that covers most of the view
// (a dense lane drawn as one block) would barely zoom, so the click then zooms to a quarter of the
// view around itself. A real span, however wide, always zooms to its own extent.
inline AxisRange click_zoom_range(const SpanHit& h, const PlotMapping& map, double click_x)
{
    const double view = map.x_range.max - map.x_range.min;
    if (h.merged <= 1 || h.span.end - h.span.start <= 0.5 * view) return AxisRange{h.span.start, h.span.end, false};
    return AxisRange{click_x - 0.125 * view, click_x + 0.125 * view, false};
}

// What a plot says at its points: texts[i] stands for the point (or bar) at xs[i].
struct PointTips {
    std::vector<double> xs;
    std::vector<std::string> texts;
};

// The graph kinds of a plot (a PlotModel, each PlotPanel) and the pointer's state over them: the
// hovered span gets a tooltip, a click selects a span (outlined) or clears the selection.
class KindLayer {
  public:
    Field<std::vector<std::string>> lane_labels{};   // y axis names by lane; empty: lane numbers
    Field<std::optional<SpanHit>> hovered{};
    Field<std::optional<SpanHit>> selected{};
    // The grid cell under the pointer (a CellHit from a grid kind); hovered stays for spans.
    Field<std::optional<CellHit>> hovered_cell{};
    Field<std::optional<BarHit>> hovered_bar{};
    Field<std::optional<WaveHit>> hovered_wave{};
    // Two times marked by a line across the plot, whatever it shows. On waves a click puts the first one (on the
    // change next to it, if any), Shift and a click the second; the rows' values at the first are beside their names.
    Field<PlotCursors> cursors{};
    // The lane lit from side to side: on waves, the one clicked last, along which Left and Right move the first cursor.
    Field<std::optional<std::size_t>> picked_lane{};
    // On waves: the row before which the one whose name is dragged would go (the row count: last).
    Field<std::optional<std::size_t>> drop_row{};
    // Names on the x axis: x_names[i] from i to i + 1; empty: numbers. add_bars sets them.
    Field<std::vector<std::string>> x_names{};
    ZoomAxes zoom_axes = ZoomAxes::Auto;
    LaneOrder lane_order = LaneOrder::TopDown;
    // Rows of this many pixels, from the root side, empty space beyond; lanes past the plot's
    // height scroll with a y drag (y zoom stays locked). 0: the lanes stretch to the plot's height.
    float lane_height = 20.f;
    // The wheel over the plot and the drag scroll the rows, and x stays put (add_bar_rows sets it).
    bool wheel_scrolls_rows = false;
    // Lane numbers on the y axis when lane_labels names none (add_flame_graph turns them off).
    bool lane_numbers = true;
    // Called on every click on a span, the selected one included (selected does not change then),
    // and on a grid's cell. The last thing done with the click: they may replace the plot's data.
    std::function<void(const SpanHit&)> on_span_click;
    std::function<void(const CellHit&)> on_cell_click;
    std::function<void(const BarHit&)> on_bar_click;
    std::function<void(const WaveHit&)> on_wave_click;
    // On waves, by the signal's index: a click on its name; its name dragged from one place to another, which the app does.
    core::SenderHub<std::size_t> row_name_clicked;
    core::SenderHub<std::size_t, std::size_t> row_moved;
    // A right click on the plot shows it whole again; false where it opens a menu.
    bool right_click_resets = true;
    // The index in the point tips of the point a click was nearest to.
    core::SenderHub<std::size_t> point_clicked;
    // Render-path memo: last auto-fit result (app-thread-local; canvas runs app-side).
    AutoFitCache autofit_cache{};

    // The tip whose x is nearest the pointer's shows in place of the pointer's coordinates, with a
    // line at that x: thin bars need no aiming. Clearing the series clears them. Call notify() after.
    void set_point_tips(PointTips tips);
    void clear_point_tips() { point_tips_ = {}; }
    bool has_point_tips() const { return !point_tips_.xs.empty(); }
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
    // The spans of timeline::build, with the track names as lane_labels and the way back from a
    // hit (timeline_origin). A second call replaces lane_labels (build every track in one call).
    std::size_t add_timeline(timeline::TimelineData data, SpanStyle style = {})
    {
        lane_labels.set(std::move(data.lane_labels));
        lane_labels_from_builder_ = true;
        const std::size_t slot = add_spans(std::move(data.spans), std::move(style));
        extras_[slot].origins = std::move(data.origins);
        return slot;
    }
    // The (track, interval) a hit on a timeline slot came from; empty for any other slot.
    std::optional<timeline::Origin> timeline_origin(const SpanHit& h) const
    {
        if (h.kind >= extras_.size() || h.source_index >= extras_[h.kind].origins.size()) return std::nullopt;
        return extras_[h.kind].origins[h.source_index];
    }
    // Any graph kind; returns its slot. add_spans and add_flame_graph are this for their kinds.
    std::size_t add_kind(GraphKind kind);
    // A grid (spectrogram, waterfall; plot_grid_kind.hpp), drawn as one image under the line
    // series, with a colour bar in the right margin; returns its slot. The plot keeps a copy of
    // the source, or shares it (a LiveGrid the app pushes rows into: drain() it on the UI thread,
    // then notify() the plot). Its y axis is data, not lanes; its tooltip sets hovered_cell.
    // An app that changes a shared EvenGrid bumps its version; a Grid is replaced whole.
    // Mixed with lane kinds (spans, timelines, flame graphs) the lane axis wins: the grid's y is
    // read in lane units and y zoom locks. Put grids and lanes in separate panels of a group.
    template <GridSource S>
    std::size_t add_grid(S source, GridStyle style = {})
    {
        return add_grid(std::make_shared<const S>(std::move(source)), std::move(style));
    }
    template <GridSource S>
    std::size_t add_grid(std::shared_ptr<S> source, GridStyle style = {})
    {
        using Plain = std::remove_const_t<S>;
        auto make = [src = std::shared_ptr<const Plain>(std::move(source))](GridStyle s) {
            return GraphKind{GridKind<Plain>{src, std::move(s)}};
        };
        const std::size_t slot = add_kind(make(std::move(style)));
        extras_[slot].restyle = std::move(make);
        return slot;
    }
    // A grid's new style (colour map, scale, value range, orientation), in place: the slot, its
    // place in the draw order, hover and selection stay, and the next frame resamples it.
    // PlotModel's and PlotPanel's also repaint.
    // False, and nothing changed, when `slot` is not a grid.
    bool set_grid_style(std::size_t slot, GridStyle style);
    // A flame graph (flame::layout): the tooltip reads "name — total (p%), self weight", and a
    // click on one of its frames zooms x to it (the plot's reset, a right click or "m", brings the
    // view back). Weights print with style.duration_format, else as plain numbers; x ticks are
    // plain numbers unless the app sets x_tick_format. Lane 0 is the roots: on top by default (an
    // icicle graph), at the bottom with `lane_order = LaneOrder::BottomUp` (a classic flame
    // graph), which add_flame_graph leaves as the app set it. The y axis shows no lane numbers.
    std::size_t add_flame_graph(flame::FlameData data, SpanStyle style = {})
    {
        lane_numbers = false;
        numbers_off_by_flame_ = true;
        auto frames = data.frames;
        const std::size_t slot = add_kind(GraphKind{flame::make_kind(std::move(data), std::move(style))});
        extras_[slot].frames = std::move(frames);
        extras_[slot].click_zoom = true;
        return slot;
    }
    // The frame of a flame graph a hit is on: its weights and its parent among flame_frames(h).
    // nullptr for a hit on any other slot, or on a block of merged frames.
    const flame::FrameStat* flame_frame(const SpanHit& h) const
    {
        const auto frames = flame_frames(h);
        return h.merged == 1 && h.source_index < frames.size() ? &frames[h.source_index] : nullptr;
    }
    // Every frame of that flame graph, e.g. for flame::path_to(plot.flame_frames(h), h.source_index).
    std::span<const flame::FrameStat> flame_frames(const SpanHit& h) const
    {
        return h.kind < extras_.size() ? std::span<const flame::FrameStat>{extras_[h.kind].frames}
                                       : std::span<const flame::FrameStat>{};
    }
    // Whether a click on this hit's span zooms x to it (flame graph slots).
    bool zooms_on_click(const SpanHit& h) const { return h.kind < extras_.size() && extras_[h.kind].click_zoom; }
    // Bars standing on the x axis (named_bars, histogram), from 0 up or down. With names, these go on
    // the axis (x_names). The wheel zooms along the bars only, so that they keep standing on 0.
    std::size_t add_bars(BarData data, BarStyle style = {});
    // The same bars lying one a row, the first on top, their names on the left whatever their length
    // and their values at their ends: a list to read, which the wheel scrolls.
    std::size_t add_bar_rows(BarData data, BarStyle style = {});
    // Digital signals, one a row, the first on top (plot_waves.hpp). Give the plot x_tick_format =
    // wave_time_text(x, tick) to write the times under it as the tooltip does. One set of waves a plot.
    std::size_t add_waves(WaveData data, WaveStyle style = {});
    // Removing or clearing renumbers the slots, so it clears hovered and selected. Clearing (or
    // removing the last kind) also takes back the names add_timeline, the bars or the waves set and the lane numbers
    // add_flame_graph turned off; what the app set itself stays.
    void remove_spans(std::size_t index);
    void clear_spans();
    std::size_t spans_count() const { return kinds_.size(); }

    std::span<const GraphKind> kinds() const { return kinds_; }
    KindSet kind_set() const { return {kinds_, lane_order, lane_labels.get().size()}; }
    // The lane y axis (its names cut to fit, kept until lane_labels or the measurer change);
    // nullopt without kinds (the numeric y axis).
    std::optional<LaneAxis> lane_axis(const TextMeasurer* m);
    // The signal lit on waves, which may take several lanes; else the lane.
    std::optional<std::size_t> picked_row() const;
    void pick_row(std::optional<std::size_t> row);
    bool shows_waves() const { return waves_.has_value(); }
    // The lanes the row lit takes: the first, and one past the last.
    std::optional<std::pair<std::size_t, std::size_t>> picked_lanes() const;
    // The x axis of names, cut to fit and kept the same way; nullopt without x_names. compute_mapping
    // and placed_names() place it.
    std::optional<NameAxis> name_axis(const TextMeasurer* m);
    bool hovers_box() const
    {
        return hovered_cell.get().has_value() || hovered_bar.get().has_value() || hovered_wave.get().has_value();
    }
    bool locks_y(bool has_series) const;

    // Spans, drawn under the line series inside the plot's clip (local mapping).
    void draw_kinds(DrawList& dl, const PlotMapping& map, const Theme& t);
    // The room right of the plot the first kind with a colour bar needs; 0 without one.
    Width right_margin(const TextMeasurer* m) const;
    // That kind's colour bar, outside the plot's clip (canvas mapping).
    void draw_kind_margins(DrawList& dl, const PlotMapping& map, const Theme& t) const;
    // The selected span's outline and the hovered one's tooltip, over everything else.
    // The tooltip only while the pointer is on the plot (`pointer_here`).
    // A grid cell's tooltip prints x with `x_tick_format` and y with `y_format` unless its style names a format.
    void draw_kind_overlay(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x,
                           bool pointer_here, const AxisFormat& x_tick_format = {}, const AxisFormat& y_format = {}) const;
    // Hover and click, after the plot's own input (pan, zoom), with the mapping that input used.
    // `press_was_here`: the left button went down on this plot (at `press_at`).
    // Returns what a click landed on, for the caller to end with emit_kind_click.
    std::optional<KindHit> route_kind_input(const InputEvent& ev, const PlotMapping& map, bool press_was_here,
                                            Point press_at);
    // Calls on_span_click or on_cell_click: the last thing done with a click.
    void emit_kind_click(const KindHit& h) const;
    // The x range a click on `h` zooms to; nullopt when it does not zoom.
    std::optional<AxisRange> click_zoom(const KindHit& h, const PlotMapping& map, double click_x) const;
    void draw_point_tip(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x) const;
    // The cursors' lines, over the plot, then their times on the x axis (canvas mapping).
    void draw_cursor_lines(DrawList& dl, const PlotMapping& map, const Theme& t) const;
    // `apart` writes the distance between the two; without it, `x_tick_format` does.
    void draw_cursor_times(DrawList& dl, const PlotMapping& map, const Theme& t, const AxisFormat& x_tick_format = {},
                           const AxisFormat& apart = {}) const;
    // Emits point_clicked: the last thing done with an event, a listener may replace the plot's data.
    void route_point_click(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at);

  private:
    std::optional<KindHit> hit(const PlotMapping& map, Point p) const;
    std::optional<std::size_t> margin_kind() const;
    void put_cursor(const PlotMapping& map, Point p, bool second);
    void step_cursor(bool forward);
    void step_row(bool down);
    void route_row_names(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at);
    void drop_name(const PlotMapping& map, Point release, Point press_at);
    void update_wave_values(const TextMeasurer* m);
    std::optional<std::size_t> nearest_point_tip(const PlotMapping& map, double x) const;
    void forget_hover();
    void forget_pointer_state();
    void forget_builder_state();
    bool lane_labels_from_builder_ = false;
    bool x_names_from_bars_ = false;
    bool scroll_from_bars_ = false;
    bool numbers_off_by_flame_ = false;
    std::optional<WaveKind> waves_;                          // what add_waves added, for the cursors
    struct WaveValuesShown {
        std::vector<std::string> texts;                      // cut to the column's width
        Width widest{};
        std::optional<double> time{};
        const TextMeasurer* measurer = nullptr;
        bool valid = false;
    };
    WaveValuesShown wave_values_;
    std::vector<char> headings_;                             // by lane of the waves
    std::size_t kinds_lane_count() const;

    PointTips point_tips_;
    // What the plot keeps beside a kind.
    struct SlotExtras {
        KindCache cache{};
        std::vector<timeline::Origin> origins{};             // a timeline's
        std::vector<flame::FrameStat> frames{};              // a flame graph's
        bool click_zoom = false;                             // a click on its span zooms x to it
        bool stands_on_zero = false;                         // bars: y zoom would lift them off 0
        std::function<GraphKind(GridStyle)> restyle{};       // a grid with a new style
    };
    std::vector<GraphKind> kinds_;
    std::vector<SlotExtras> extras_;   // slot-aligned with kinds_
    // right_margin's answer: it depends only on the kinds' styles and the measurer, and a group
    // asks it of every panel on each panel's draw and event.
    struct RightMemo {
        const TextMeasurer* measurer = nullptr;
        Width width{0.f};
        bool valid = false;
    };
    mutable RightMemo right_memo_;
    // An axis' names cut to a width, kept until the names or the measurer change.
    struct CutNames {
        std::vector<std::string> from;
        std::vector<std::string> names;
        const TextMeasurer* measurer = nullptr;
        bool valid = false;
        Width widest{};
        void update(const std::vector<std::string>& now, const TextMeasurer* m, Width max_width);
    };
    CutNames lane_cut_;
    CutNames x_cut_;
};

// What the numbers of the axes are.
struct AxisKinds {
    bool x_dates = false;                    // seconds since 1970
    bool x_log10 = false, y_log10 = false;   // logarithms: the axis writes the powers of ten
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
                       KindLayer* kinds = nullptr,
                       Width min_left = Width{0.f},
                       bool cursor_set_by_app = false,
                       Width min_right = Width{0.f},
                       const AxisKinds& axes = {})
{
    PRISM_PROFILE_SCOPE("plot");
    auto& t = *node.theme;
    const std::optional<LaneAxis> lane_axis = kinds ? kinds->lane_axis(t.measurer) : std::nullopt;
    const LaneAxis* lanes = lane_axis ? &*lane_axis : nullptr;
    const std::optional<NameAxis> name_axis = kinds ? kinds->name_axis(t.measurer) : std::nullopt;
    const bool pointer_here = node_vs(node).hovered;
    const PlotMapping map = [&] {
        PRISM_PROFILE_SCOPE("plot mapping");
        const Width right{std::max(min_right.raw(), kinds ? kinds->right_margin(t.measurer).raw() : 0.f)};
        return compute_mapping(bounds, x_range, y_range, view, series, draw_x_axis, t.measurer,
                               AxisTitles{.x = !x_label.empty() || axes.x_dates, .y = !y_label.empty(), .y_log10 = axes.y_log10}, lanes, min_left, right,
                               name_axis ? &*name_axis : nullptr);
    }();
    const TickArrays ticks = [&] {   // 1 KB: made where it stays
        PRISM_PROFILE_SCOPE("plot ticks");
        TickArrays tk = compute_ticks(map, t.measurer, lanes, name_axis.has_value(), x_tick_format);
        if (axes.x_dates && !name_axis) set_date_ticks(tk, map, t.measurer);
        else if (axes.x_log10 && !name_axis) set_power_ticks_x(tk, map, t.measurer);
        if (axes.y_log10 && !lanes) set_power_ticks_y(tk, map);
        return tk;
    }();
    const double step = x_step(map);
    const AxisFormat x_text = axes.x_dates   ? AxisFormat{[step](double x) { return date_text(x, step); }}
                              : axes.x_log10 ? AxisFormat{power_text}
                                             : x_tick_format;
    const AxisFormat y_text = axes.y_log10 ? AxisFormat{power_text} : AxisFormat{};
    const AxisFormat apart = axes.x_dates ? AxisFormat{[step](double x) { return duration_text(x, step); }} : AxisFormat{};
    draw_background(dl, map.plot_area, t);

    // Inside clip_push, coordinates are local (origin = {0,0})
    PlotMapping local_map = map;
    local_map.plot_area.origin = Point{X{0}, Y{0}};

    dl.clip_push(map.plot_area.origin, map.plot_area.extent);
    draw_grid_lines(dl, local_map, ticks, t);
    if (kinds) {
        PRISM_PROFILE_SCOPE("plot kinds");
        kinds->draw_kinds(dl, local_map, t);
    }
    {
        PRISM_PROFILE_SCOPE("plot series");
        draw_series(dl, local_map, series, data_revision, draw_caches, t);
        draw_legend(dl, local_map, legend_of(series, t), t);
    }
    if constexpr (requires (C c) { c.data_y; }) {
        // The pointer's cursor is not cleared when the pointer leaves for another widget: draw it
        // only while the pointer is here. One the app set (linked plots) always draws. A lane's y
        // value means nothing to read: a plot with lanes shows the x line only.
        const bool show_cursor = pointer_here || cursor_set_by_app;
        const bool box_tooltip = pointer_here && kinds && kinds->hovers_box();
        if (show_cursor && lanes) draw_vertical_cursor(dl, local_map, cursor.get().data_x, cursor.get().visible, t);
        else if (show_cursor) draw_cursor(dl, local_map, cursor.get(), t, !box_tooltip && !(kinds && kinds->has_point_tips()),
                                          axes.x_dates || axes.x_log10 ? x_text : AxisFormat{}, y_text);
    } else {
        // A PlotGroup's cursor is shared and x-only -- a mouse-derived y-value from
        // whichever panel is hovered wouldn't mean anything in a sibling panel's own
        // y-scale. Instead, each panel independently looks up its own series' nearest
        // sample to the shared data_x and labels that value.
        auto c = cursor.get();
        draw_vertical_cursor(dl, local_map, c.data_x, c.visible, t);
        if (c.visible)
            draw_series_values_at_cursor(dl, local_map, series, c.data_x, t, y_text);
    }
    if (kinds) kinds->draw_cursor_lines(dl, local_map, t);
    if (kinds) kinds->draw_kind_overlay(dl, local_map, t, cursor.get().data_x, pointer_here, x_text, y_text);
    if (kinds && pointer_here && cursor.get().visible) kinds->draw_point_tip(dl, local_map, t, cursor.get().data_x);
    dl.clip_pop();
    PRISM_PROFILE_SCOPE("plot labels");
    draw_tick_labels(dl, map, ticks, t, draw_x_axis, x_tick_format);
    const NameAxis names = name_axis ? placed_names(*name_axis, x_range, map.plot_area.extent.w, t.measurer) : NameAxis{};
    if (name_axis && draw_x_axis) draw_names(dl, map, names, t);
    draw_axes_labels(dl, map, ticks, x_label, y_label, t, draw_x_axis, name_axis ? &names : nullptr);
    if (kinds) kinds->draw_kind_margins(dl, map, t);
    if (kinds && draw_x_axis) kinds->draw_cursor_times(dl, map, t, x_text, apart);
}

// A press that moves no further than this is a click (selects a span), not the start of a pan.
constexpr float click_slop = 3.f;

// The y offset after zooming the rows of a fixed-row plot to `scale_y` that keeps the lane at pixel
// row `pointer_y` (data y `anchor`) under it, clamped to the lanes like a drag.
inline double row_zoom_offset(const PlotMapping& map, Y pointer_y, double anchor, double lane_count,
                              const LaneAxis& lanes, double scale_y)
{
    const float h = map.plot_area.extent.h.raw();
    const double from_top = (pointer_y - map.top()).raw() / h;
    const double visible = h / lane_row_px(lanes, scale_y);
    const bool top_down = lanes.order == LaneOrder::TopDown;
    const double wanted = top_down ? anchor + from_top * visible : anchor - (1.0 - from_top) * visible;
    const AxisRange w = lane_window(lane_count, h, lane_row_px(lanes, scale_y), lanes.order, wanted);
    return top_down ? w.max : w.min;
}

// What a plot with graph kinds, or a panel of a group, adds to a plain plot's input routing.
struct PlotInputExtras {
    KindSet kinds{};
    const LaneAxis* lanes = nullptr;
    bool lock_y = false;                      // pan and zoom along x only
    std::optional<ResolvedRanges> ranges{};   // resolved by the caller (a group's shared x fit)
    Width min_left{};                         // a group's common left margin
    Width min_right{};                        // a colour bar's room (a group's widest)
    const NameAxis* names = nullptr;
    bool wheel_scrolls_rows = false;          // and x neither pans nor zooms
    bool names_are_dragged = false;           // what is pressed on a row's name does not pan
    bool right_click_resets = true;
};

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
                       const PlotInputExtras& extras = {})
{
    // The same margins the plot was drawn with, so a pixel means the same data point.
    const TextMeasurer* measurer = nd.theme ? nd.theme->measurer : nullptr;
    const bool scrolls_lanes = has_fixed_rows(extras.lanes, series);
    const bool lock_y = extras.lock_y || scrolls_lanes;   // the lane window is not an auto-fit y range
    const ResolvedRanges ranges = [&] {
        if (extras.ranges) return *extras.ranges;
        AutoFitCache one_off;
        return resolve_auto_fit_ranges(x_range, y_range, series, fit_cache ? *fit_cache : one_off, extras.kinds);
    }();
    const auto map = compute_mapping(bounds, ranges.x, ranges.y, view, series, draw_x_axis, measurer, titles,
                                     extras.lanes, extras.min_left, extras.min_right, extras.names);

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

    auto hide_cursor = [&] {
        const auto c = cursor.get();
        if (!c.visible) return;
        if constexpr (requires (C cc) { cc.data_y; })
            cursor.set(C{c.data_x, c.data_y, false});
        else
            cursor.set(C{c.data_x, false});
    };

    // Freezes what is shown: the ranges this event was read with.
    const bool lock_x = extras.wheel_scrolls_rows && scrolls_lanes;
    auto needs_freeze = [&] { return (x_range.get().auto_fit && !lock_x) || (y_range.get().auto_fit && !lock_y); };
    auto freeze_auto_fit = [&] {
        if (x_range.get().auto_fit && !lock_x) x_range.set(AxisRange{ranges.x.min, ranges.x.max, false});
        if (y_range.get().auto_fit && !lock_y) y_range.set(AxisRange{ranges.y.min, ranges.y.max, false});
    };

    // While a press has moved no further than a click, auto-fit stays on: a click that selects a
    // span must not stop spans added later from coming into view.
    auto still_a_click = [&](Point p) {
        return needs_freeze() && std::abs((p.x - drag_start_pixel.x).raw()) <= click_slop
               && std::abs((p.y - drag_start_pixel.y).raw()) <= click_slop;
    };

    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        const bool drags_name = extras.names_are_dragged && drag_start_pixel.x < map.left();
        if (drag_mode == DragMode::Pan && !drags_name && !still_a_click(mm->position)) {
            freeze_auto_fit();
            float dx_px = mm->position.x.raw() - drag_start_pixel.x.raw();
            float dy_px = mm->position.y.raw() - drag_start_pixel.y.raw();

            double data_dx = lock_x ? 0.0 : dx_px / map.plot_area.extent.w.raw()
                             * (map.x_range.max - map.x_range.min);
            double data_dy = extras.lock_y && !scrolls_lanes ? 0.0
                                    : -(dy_px / map.plot_area.extent.h.raw()
                                        * (map.y_range.max - map.y_range.min));

            auto v = drag_start_view;
            v.offset_x -= data_dx;
            v.offset_y -= data_dy;
            if (scrolls_lanes) {
                const AxisRange w = lane_window(ranges.y.max - ranges.y.min, map.plot_area.extent.h.raw(),
                                                lane_row_px(*extras.lanes, v.scale_y), extras.lanes->order, v.offset_y);
                v.offset_y = extras.lanes->order == LaneOrder::TopDown ? w.max : w.min;
            }
            view.set(v);
        }

        if (map.plot_area.contains(mm->position)) {
            auto [dx, dy] = map.to_data(mm->position);
            if constexpr (requires (C c) { c.data_y; })
                cursor.set(C{dx, dy, true});
            else
                cursor.set(C{dx, true});
        } else {
            hide_cursor();
        }

    } else if (std::holds_alternative<MouseLeave>(ev)) {
        hide_cursor();

    } else if (auto* mb = std::get_if<MouseButton>(&ev)) {
        if (mb->button == buttons::left) {
            if (mb->pressed) {
                drag_mode = DragMode::Pan;
                drag_start_pixel = mb->position;
                drag_start_view = view.get();
            } else {
                drag_mode = DragMode::None;
            }
        } else if (mb->button == buttons::right && mb->pressed) {
            if (extras.right_click_resets && map.plot_area.contains(mb->position))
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

        if (lock_x || (in_y_axis && scrolls_lanes && !extras.lanes->zoom_rows)) {
            constexpr double rows_per_notch = 3.0;
            auto v = view.get();
            const AxisRange w = lane_window(ranges.y.max - ranges.y.min, map.plot_area.extent.h.raw(),
                                            lane_row_px(*extras.lanes, v.scale_y), extras.lanes->order,
                                            v.offset_y + rows_per_notch * ms->dy.raw());
            v.offset_y = extras.lanes->order == LaneOrder::TopDown ? w.max : w.min;
            view.set(v);
            return map;
        }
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
        else if ((in_plot || in_y_axis) && scrolls_lanes && extras.lanes->zoom_rows) {
            v.scale_y = std::clamp(v.scale_y * factor, min_row_zoom, max_row_zoom);
            v.offset_y = row_zoom_offset(map, clamp_pt.y, data_y, ranges.y.max - ranges.y.min, *extras.lanes, v.scale_y);
        }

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
    bool x_dates = false;   // x is seconds since 1970 (UTC): round dates and times, before x_tick_format
    // The x, the y, are base 10 logarithms of what they stand for: the axis writes the powers of ten.
    bool x_log10 = false, y_log10 = false;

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

    void clear_series() { series_.clear(); draw_caches_.clear(); clear_point_tips(); }
    size_t series_count() const { return series_.size(); }
    size_t series_len(size_t index) const { return index < series_.size() ? series_[index].size() : 0; }

    // KindLayer::set_grid_style, then a repaint.
    bool set_grid_style(std::size_t slot, GridStyle style)
    {
        const bool changed = KindLayer::set_grid_style(slot, std::move(style));
        if (changed) notify();
        return changed;
    }

    void reset_view()
    {
        view.set(ViewTransform{});
        x_range.set(AxisRange{});
        y_range.set(AxisRange{});
    }

    // The x range on show, zoom and pan included.
    AxisRange visible_x()
    {
        const auto r = ranges(false);
        const ViewTransform v = view.get();
        return PlotMapping::apply_view(r.x, v.offset_x, v.scale_x);
    }
    // The whole width of the data again, followed as it grows; y stays.
    void fit_x()
    {
        x_range.set(AxisRange{});
        ViewTransform v = view.get();
        v.offset_x = 0.0;
        v.scale_x = 1.0;
        view.set(v);
    }
    // Shows x from `low` to `high`, whatever data comes; y stays. Nothing for an empty or a not finite range.
    void set_visible_x(double low, double high)
    {
        if (!std::isfinite(high - low) || !(high > low)) return;
        x_range.set(AxisRange{low, high, false});
        ViewTransform v = view.get();
        v.offset_x = 0.0;
        v.scale_x = 1.0;
        view.set(v);
    }
    // The same for y.
    AxisRange visible_y()
    {
        const auto r = ranges(false);
        const ViewTransform v = view.get();
        return PlotMapping::apply_view(r.y, v.offset_y, v.scale_y);
    }
    void fit_y() { show_y(AxisRange{}); }
    void set_visible_y(double low, double high)
    {
        if (std::isfinite(high - low) && high > low) show_y(AxisRange{low, high, false});
    }

    void notify()
    {
        revision.set(revision.get() + 1);
    }

    // Moves the view, as wide as it is, so that `x` is in its middle, unless `x` is already in `shown`.
    void bring_to_sight(double x, const AxisRange& shown)
    {
        if (x >= shown.min && x <= shown.max) return;
        const double half = (shown.max - shown.min) / 2.0;
        set_visible_x(x - half, x + half);
    }

    // Scrolls the rows so that the one lit is wholly among those `shown` (data y; lane 0 on top).
    void bring_picked_to_sight(const AxisRange& shown)
    {
        const auto lanes = picked_lanes();
        if (!lanes || lane_order != LaneOrder::TopDown || lane_height <= 0.f) return;
        const double top = -static_cast<double>(lanes->first), bottom = -static_cast<double>(lanes->second);
        const double by = top > shown.max ? top - shown.max : bottom < shown.min ? bottom - shown.min : 0.0;
        if (by == 0.0) return;
        ViewTransform v = view.get();
        v.offset_y = shown.max + by;
        view.set(v);
    }

    // Canvas interface
    // The fields vb.canvas(plot) repaints on, so placing a plot needs no depends_on.
    auto watched_fields()
    {
        return std::tie(x_range, y_range, x_label, y_label, view, cursor, revision, lane_labels, hovered, selected, hovered_cell,
                        hovered_bar, x_names, hovered_wave, cursors, picked_lane, drop_row);
    }

    void canvas(DrawList& dl, Rect bounds, const WidgetNode& node)
    {
        auto resolved = [&] {
            PRISM_PROFILE_SCOPE("plot auto-fit");
            return ranges(true);
        }();
        if (draw_caches_.size() != series_.size())
            draw_caches_.assign(series_.size(), SeriesDrawCache{});
        render_plot_panel(dl, bounds, node, resolved.x, resolved.y, view.get(), cursor,
                          std::span<const Series>(series_), x_label.get(), y_label.get(), true,
                          x_tick_format, revision.get(), std::span<SeriesDrawCache>(draw_caches_), this,
                          lined_up.left, cursor.get() != pointer_cursor_, lined_up.right, {x_dates, x_log10, y_log10});
    }

    void handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds);

    // The mapping the plot is drawn with in `bounds`: data to canvas pixels, e.g. to place a
    // synthetic event or read where a span is.
    PlotMapping mapping(Rect bounds, const TextMeasurer* m = nullptr)
    {
        const auto resolved = ranges(true);
        const auto lanes = lane_axis(m);
        const auto names = name_axis(m);
        return compute_mapping(bounds, resolved.x, resolved.y, view.get(), std::span<const Series>(series_), true, m,
                               titles(), lanes ? &*lanes : nullptr, lined_up.left, right_needed(m), names ? &*names : nullptr);
    }

    // For plots one below the other, placed by the app, that show the same x: what this one needs, and what all of
    // them agreed on (the widest margins, one x range while nobody zooms), which is drawn. A PlotGroup does it itself.
    struct LineUp {
        Width left{0.f}, right{0.f};
        std::optional<AxisRange> x{};
        bool operator==(const LineUp&) const = default;
    };
    LineUp lined_up{};
    LineUp needs(const TextMeasurer* m)
    {
        const auto own = resolve_auto_fit_ranges(x_range, y_range, std::span<const Series>(series_), autofit_cache, kind_set(), false);
        const ViewTransform v = view.get();
        const auto lanes = lane_axis(m);
        const bool has_x = x_range.get().auto_fit
                           && (!kinds().empty() || std::ranges::any_of(series_, [](const Series& s) { return s.size() > 0; }));
        return {plot_left_margin(PlotMapping::apply_view(own.y, v.offset_y, v.scale_y), m, titles(), lanes ? &*lanes : nullptr),
                right_margin(m), has_x ? std::optional{own.x} : std::nullopt};
    }

  private:
    void show_y(const AxisRange& range)
    {
        y_range.set(range);
        ViewTransform v = view.get();
        v.offset_y = 0.0;
        v.scale_y = 1.0;
        view.set(v);
    }

    ResolvedRanges ranges(bool count_frame)
    {
        auto r = resolve_auto_fit_ranges(x_range, y_range, std::span<const Series>(series_), autofit_cache, kind_set(), count_frame);
        if (x_range.get().auto_fit && lined_up.x) r.x = *lined_up.x;
        return r;
    }
    Width right_needed(const TextMeasurer* m) const { return Width{std::max(right_margin(m).raw(), lined_up.right.raw())}; }

    AxisTitles titles() const { return AxisTitles{.x = !x_label.get().empty() || x_dates, .y = !y_label.get().empty(), .y_log10 = y_log10}; }

    std::vector<Series> series_;
    // Per-series memoized polylines, slot-aligned with series_ (cleared on any
    // series add/remove; keyed on revision + map inside draw_series).
    std::vector<SeriesDrawCache> draw_caches_;
    CursorState pointer_cursor_{};   // the cursor as the pointer last left it: any other value is the app's
};

inline void PlotModel::handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds)
{
    const bool press_was_here = drag_mode == DragMode::Pan;
    const TextMeasurer* m = nd.theme ? nd.theme->measurer : nullptr;
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    const PlotMapping map = route_plot_input(ev, nd, bounds, x_range, y_range, view, cursor,
                                             drag_mode, drag_start_pixel, drag_start_view,
                                             std::span<const Series>(series_), true, {}, &autofit_cache, titles(),
                                             PlotInputExtras{.kinds = kind_set(),
                                                             .lanes = lanes ? &*lanes : nullptr,
                                                             .lock_y = locks_y(!series_.empty()),
                                                             .ranges = ranges(true),
                                                             .min_left = lined_up.left,
                                                             .min_right = right_needed(m),
                                                             .names = names ? &*names : nullptr,
                                                             .wheel_scrolls_rows = wheel_scrolls_rows,
                                                             .names_are_dragged = shows_waves(),
                                                             .right_click_resets = right_click_resets});
    if (std::holds_alternative<MouseMove>(ev)) pointer_cursor_ = cursor.get();
    const PlotCursors before = cursors.get();
    const auto clicked = route_kind_input(ev, map, press_was_here, drag_start_pixel);
    if (cursors.get() != before && cursors.get().first) bring_to_sight(*cursors.get().first, map.x_range);
    if (std::holds_alternative<KeyPress>(ev)) bring_picked_to_sight(map.y_range);
    if (!clicked) {
        route_point_click(ev, map, press_was_here, drag_start_pixel);
        return;
    }
    if (const auto range = click_zoom(*clicked, map, map.to_data(std::get<MouseButton>(ev).position).first)) {
        set_visible_x(range->min, range->max);
    }
    emit_kind_click(*clicked);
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
    bool y_log10 = false;   // y is a base 10 logarithm: the axis writes the powers of ten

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

    void clear_series() { series_.clear(); draw_caches_.clear(); clear_point_tips(); }
    void notify() { revision.set(revision.get() + 1); }
    // KindLayer::set_grid_style, then a repaint.
    bool set_grid_style(std::size_t slot, GridStyle style)
    {
        const bool changed = KindLayer::set_grid_style(slot, std::move(style));
        if (changed) notify();
        return changed;
    }

    // The fields vb.canvas(panel) repaints on: its own and its group's shared x-state.
    // Defined after PlotGroup (incomplete type here).
    std::tuple<Field<AxisRange>&, Field<ViewTransform>&, Field<PlotGroupCursor>&, Field<std::string>&,
               Field<AxisRange>&, Field<ViewTransform>&, Field<std::string>&, Field<uint32_t>&,
               Field<std::vector<std::string>>&, Field<std::optional<SpanHit>>&, Field<std::optional<SpanHit>>&,
               Field<std::optional<CellHit>>&, Field<std::optional<BarHit>>&, Field<std::vector<std::string>>&,
               Field<std::optional<WaveHit>>&, Field<PlotCursors>&, Field<std::optional<std::size_t>>&,
               Field<std::optional<std::size_t>>&>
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
    bool has_content() const;
    // This panel's own fit (the group's x_range when it is not auto-fitting).
    ResolvedRanges own_ranges(bool count_frame);
    // What the panel shows: its own y, the group's shared x fit.
    ResolvedRanges ranges();
    // The left margin this panel's y labels and title need. Measuring tick labels is the cost, and
    // every panel of a group asks every panel on every draw, so the last answer is kept.
    Width left_needed(const TextMeasurer* m);
    struct LeftMarginKey {
        double y_min = 0.0, y_max = 0.0;   // 0 when a lane axis sets the width
        float lane_widest = 0.f;
        bool lanes = false, x_title = false, y_title = false, y_log10 = false;
        const TextMeasurer* measurer = nullptr;
        bool operator==(const LeftMarginKey&) const = default;
    };
    std::optional<std::pair<LeftMarginKey, Width>> left_margin_memo_;
};

class PlotGroup {
  public:
    Field<AxisRange> x_range{};
    Field<ViewTransform> x_view{};
    Field<PlotGroupCursor> cursor{};
    Field<std::string> x_label{""};
    std::function<std::string(double)> x_tick_format;  // empty => plain numeric ticks
    bool x_dates = false;   // x is seconds since 1970 (UTC): round dates and times, before x_tick_format
    bool x_log10 = false;   // x is a base 10 logarithm: the axis writes the powers of ten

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
    friend class PlotPanel;
    // While x auto-fits, the panels line up on one x range: the union of their own fits.
    // simplify: each panel recomputes it (from the panels' cached fits) on every draw and event:
    // O(panels²) cache reads per frame, no text measuring (left_needed keeps its answer). Keep the
    // union in the group, once per frame, if groups of many panels show up.
    AxisRange fitted_x();
    // The panels share one left edge: the widest margin any of them needs.
    Width common_left(const TextMeasurer* m);
    // And one right edge: the widest colour bar any of them has (none: the plain margin).
    Width common_right(const TextMeasurer* m) const;

    std::vector<std::unique_ptr<PlotPanel>> panels_;
};

inline AxisRange PlotGroup::fitted_x()
{
    std::optional<AxisRange> x;
    for (auto& p : panels_) {
        if (!p->has_content()) continue;
        const AxisRange own = p->own_ranges(false).x;
        x = x ? AxisRange{std::min(x->min, own.min), std::max(x->max, own.max), false} : own;
    }
    return x.value_or(AxisRange{0.0, 1.0, false});
}

inline Width PlotGroup::common_left(const TextMeasurer* m)
{
    float widest = 0.f;
    for (auto& p : panels_) widest = std::max(widest, p->left_needed(m).raw());
    return Width{widest};
}

inline Width PlotGroup::common_right(const TextMeasurer* m) const
{
    float widest = 0.f;
    for (auto& p : panels_) widest = std::max(widest, p->right_margin(m).raw());
    return Width{widest};
}

inline std::tuple<Field<AxisRange>&, Field<ViewTransform>&, Field<PlotGroupCursor>&, Field<std::string>&,
                  Field<AxisRange>&, Field<ViewTransform>&, Field<std::string>&, Field<uint32_t>&,
                  Field<std::vector<std::string>>&, Field<std::optional<SpanHit>>&, Field<std::optional<SpanHit>>&,
                  Field<std::optional<CellHit>>&, Field<std::optional<BarHit>>&, Field<std::vector<std::string>>&,
                  Field<std::optional<WaveHit>>&, Field<PlotCursors>&, Field<std::optional<std::size_t>>&,
               Field<std::optional<std::size_t>>&>
PlotPanel::watched_fields()
{
    return std::tie(group_->x_range, group_->x_view, group_->cursor, group_->x_label, y_range, y_view, y_label,
                    revision, lane_labels, hovered, selected, hovered_cell, hovered_bar, x_names, hovered_wave, cursors,
                    picked_lane, drop_row);
}

inline AxisTitles PlotPanel::titles() const
{
    return AxisTitles{.x = !group_->x_label.get().empty() || group_->x_dates, .y = !y_label.get().empty(), .y_log10 = y_log10};
}

inline bool PlotPanel::has_content() const
{
    return std::ranges::any_of(kinds(), [](const GraphKind& k) { return k.fit().has_value(); })
           || std::ranges::any_of(series_, [](const Series& s) { return s.size() > 0; });
}

inline ResolvedRanges PlotPanel::own_ranges(bool count_frame)
{
    return resolve_auto_fit_ranges(group_->x_range, y_range, std::span<const Series>(series_), autofit_cache,
                                   kind_set(), count_frame);
}

inline ResolvedRanges PlotPanel::ranges()
{
    ResolvedRanges r = own_ranges(true);
    if (group_->x_range.get().auto_fit) r.x = group_->fitted_x();
    return r;
}

inline Width PlotPanel::left_needed(const TextMeasurer* m)
{
    const ViewTransform v = merged_transform();
    const AxisRange y = PlotMapping::apply_view(own_ranges(false).y, v.offset_y, v.scale_y);
    const auto lanes = lane_axis(m);
    const AxisTitles t = titles();
    const LeftMarginKey key{lanes ? 0.0 : y.min, lanes ? 0.0 : y.max, lanes ? lanes->widest.raw() : 0.f,
                            lanes.has_value(), t.x, t.y, t.y_log10, m};
    if (left_margin_memo_ && left_margin_memo_->first == key) return left_margin_memo_->second;
    const Width margin = plot_left_margin(y, m, t, lanes ? &*lanes : nullptr);
    left_margin_memo_ = {key, margin};
    return margin;
}

inline PlotMapping PlotPanel::mapping(Rect bounds, const TextMeasurer* m)
{
    const ResolvedRanges r = ranges();
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    return compute_mapping(bounds, r.x, r.y, merged_transform(), std::span<const Series>(series_), draw_x_axis_, m,
                           titles(), lanes ? &*lanes : nullptr, group_->common_left(m), group_->common_right(m),
                           names ? &*names : nullptr);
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

    const ResolvedRanges resolved = ranges();
    if (draw_caches_.size() != series_.size())
        draw_caches_.assign(series_.size(), SeriesDrawCache{});
    render_plot_panel(dl, bounds, node, resolved.x, resolved.y, merged_view,
                      group_->cursor, std::span<const Series>(series_),
                      group_->x_label.get(), y_label.get(), draw_x_axis_,
                      group_->x_tick_format, revision.get(),
                      std::span<SeriesDrawCache>(draw_caches_), this, group_->common_left(node.theme->measurer), false,
                      group_->common_right(node.theme->measurer), {group_->x_dates, group_->x_log10, y_log10});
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
    const TextMeasurer* m = nd.theme ? nd.theme->measurer : nullptr;
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    const PlotMapping map = route_plot_input(ev, nd, bounds, group_->x_range, y_range, merged_view,
                                             group_->cursor, drag_mode, drag_start_pixel, drag_start_view,
                                             std::span<const Series>(series_), draw_x_axis_, reset_whole_group,
                                             &autofit_cache, titles(),
                                             PlotInputExtras{.kinds = kind_set(),
                                                             .lanes = lanes ? &*lanes : nullptr,
                                                             .lock_y = locks_y(!series_.empty()),
                                                             .ranges = ranges(),
                                                             .min_left = group_->common_left(m),
                                                             .min_right = group_->common_right(m),
                                                             .names = names ? &*names : nullptr,
                                                             .wheel_scrolls_rows = wheel_scrolls_rows,
                                                             .names_are_dragged = shows_waves(),
                                                             .right_click_resets = right_click_resets});

    auto result = merged_view.get();

    auto xr = group_->x_view.get();
    xr.offset_x = result.offset_x;
    xr.scale_x = result.scale_x;
    group_->x_view.set(xr);

    auto yr = y_view.get();
    yr.offset_y = result.offset_y;
    yr.scale_y = result.scale_y;
    y_view.set(yr);

    // After the copy-back above, so a click hook that zooms the group keeps its zoom.
    const auto clicked = route_kind_input(ev, map, press_was_here, drag_start_pixel);
    if (!clicked) {
        route_point_click(ev, map, press_was_here, drag_start_pixel);
        return;
    }
    if (const auto range = click_zoom(*clicked, map, map.to_data(std::get<MouseButton>(ev).position).first)) {
        group_->x_range.set(*range);
        group_->x_view.set(ViewTransform{});
    }
    emit_kind_click(*clicked);
}

} // namespace prism::plot
