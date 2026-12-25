#pragma once
// PyPlot: the plot behind a Python plot handle. It shows line series and at most one graph (spans, a
// timeline, a flame graph, a grid, bars), and says what the pointer is on in the terms the graph was given
// in: "row 3 of the list", not "slot 0, sorted index 7".

#include "common.hpp"
#include "runtime.hpp"
#include <nanobind/stl/variant.h>
#include <variant>

namespace prism_py {

struct SpanHit {
    std::size_t index = 0;
    double start = 0.0, end = 0.0;
    int lane = 0;
    std::string label;
    bool operator==(const SpanHit&) const = default;
};

struct IntervalHit {
    std::string track;
    std::size_t track_index = 0, index = 0;
    double start = 0.0, end = 0.0;
    std::string label;
    bool operator==(const IntervalHit&) const = default;
};

struct FrameHit {
    std::vector<std::string> path;
    double total = 0.0, own = 0.0, share = 0.0;
    bool operator==(const FrameHit&) const = default;
};

struct CellHit {
    std::size_t row = 0, column = 0;
    double value = 0.0;
    std::pair<double, double> x, y;
    bool operator==(const CellHit&) const = default;
};

struct BarHit {
    std::size_t index = 0;
    std::string name;
    double value = 0.0;
    double start = 0.0, end = 0.0;
    bool operator==(const BarHit&) const = default;
};

struct WaveHit {
    std::size_t index = 0;
    std::string name, value;
    double time = 0.0;
    double start = 0.0, end = 0.0;
    bool operator==(const WaveHit&) const = default;
};

using PlotHit = std::variant<SpanHit, IntervalHit, FrameHit, CellHit, BarHit, WaveHit>;

struct PyPlot;

// Plots that show the same x with the same margins (plot.link).
struct PlotLink {
    std::vector<PyPlot*> plots;
    bool copying = false;
};

struct PyPlot : prism::plot::PlotModel {
    enum class Graph { None, Spans, Timeline, Flame, Grid, Bars, BarRows, Histogram, Waves };

    SenderHub<PlotHit> clicked;
    SenderHub<std::optional<PlotHit>> hovering;
    SenderHub<double, double> x_shown;

    PyPlot() {
        on_span_click = [this](const prism::plot::SpanHit& h) { emit_click(translated(h)); };
        on_cell_click = [this](const prism::plot::CellHit& h) { emit_click(translated(h)); };
        on_bar_click = [this](const prism::plot::BarHit& h) { emit_click(translated(h)); };
        on_wave_click = [this](const prism::plot::WaveHit& h) { emit_click(translated(h)); };
        watching_.push_back(hovered.on_change().connect([this](const auto&) { emit_hover(); }));
        watching_.push_back(hovered_cell.on_change().connect([this](const auto&) { emit_hover(); }));
        watching_.push_back(hovered_bar.on_change().connect([this](const auto&) { emit_hover(); }));
        watching_.push_back(hovered_wave.on_change().connect([this](const auto&) { emit_hover(); }));
        watching_.push_back(x_range.on_change().connect([this](const auto&) { emit_x_shown(); }));
        watching_.push_back(view.on_change().connect([this](const auto&) { emit_x_shown(); }));
    }

    ~PyPlot() { leave_link(); }
    PyPlot(const PyPlot&) = delete;
    PyPlot& operator=(const PyPlot&) = delete;

    void join_link(const std::shared_ptr<PlotLink>& link) {
        leave_link();
        link_ = link;
        link->plots.push_back(this);
        if (link->plots.front() != this) take_x_of(*link->plots.front());
        notify();
    }
    void leave_link() {
        if (!link_) return;
        std::erase(link_->plots, this);
        link_.reset();
        lined_up = {};
    }

    void canvas(DrawList& dl, Rect bounds, const WidgetNode& node) {
        if (link_) line_up(node.theme->measurer);
        PlotModel::canvas(dl, bounds, node);
    }

    // Takes the graph shown away and lets `add` put its own. The user's zoom stays when the same
    // kind of graph is shown again (data coming in), except where `add` lays x out anew.
    void show(Graph graph, bool keep_zoom, const std::function<void(PyPlot&)>& add) {
        const bool same = graph == shows_;
        clear_spans();
        lane_labels.set({});
        lane_order = prism::plot::LaneOrder::TopDown;
        lane_numbers = true;
        x_tick_format = {};
        track_names_.clear();
        shows_ = graph;
        add(*this);
        if (!same || !keep_zoom) reset_view();
        notify();
    }

    void show_timeline(prism::plot::timeline::TimelineData data, std::vector<std::string> names, prism::plot::SpanStyle style) {
        track_names_ = std::move(names);
        add_timeline(std::move(data), std::move(style));
    }

    void show_flame(prism::plot::flame::FlameData data, prism::plot::SpanStyle style) {
        flame_total_ = data.total;
        add_flame_graph(std::move(data), std::move(style));
    }

    void show_waves(prism::plot::WaveData data, prism::plot::WaveStyle style) {
        const auto picked = picked_lane.get();
        const std::size_t rows = data.size();
        add_waves(std::move(data), style);
        if (picked && *picked < rows) picked_lane.set(picked);
        x_tick_format = [tick = style.tick](double time) { return prism::plot::wave_time_text(time, tick); };
    }

  private:
    // Nothing for a block of spans too small to tell apart: no single one was meant.
    std::optional<PlotHit> translated(const prism::plot::SpanHit& h) const {
        if (h.merged > 1) return std::nullopt;
        if (const auto origin = timeline_origin(h))
            return IntervalHit{origin->track < track_names_.size() ? track_names_[origin->track] : std::string{},
                               origin->track, origin->interval, h.span.start, h.span.end, h.span.label};
        if (const auto* frame = flame_frame(h))
            return FrameHit{prism::plot::flame::path_to(flame_frames(h), h.source_index), frame->total, frame->self,
                            flame_total_ > 0.0 ? frame->total / flame_total_ : 0.0};
        return SpanHit{h.source_index, h.span.start, h.span.end, h.span.lane, h.span.label};
    }
    std::optional<PlotHit> translated(const prism::plot::CellHit& h) const {
        return CellHit{h.row, h.bin, h.value, {h.x0, h.x1}, {h.y0, h.y1}};
    }
    std::optional<PlotHit> translated(const prism::plot::BarHit& h) const {
        return BarHit{h.index, h.name, h.value, h.start, h.end};
    }
    std::optional<PlotHit> translated(const prism::plot::WaveHit& h) const {
        return WaveHit{h.index, h.name, h.value, h.time, h.start, h.end};
    }
    std::optional<PlotHit> under_pointer() const {
        if (const auto& h = hovered.get()) return translated(*h);
        if (const auto& h = hovered_cell.get()) return translated(*h);
        if (const auto& h = hovered_bar.get()) return translated(*h);
        if (const auto& h = hovered_wave.get()) return translated(*h);
        return std::nullopt;
    }
    void emit_click(const std::optional<PlotHit>& hit) {
        if (hit) clicked.emit(*hit);
    }
    // Once per span, cell or bar, not once per pointer move over it.
    void emit_hover() {
        auto now = under_pointer();
        if (now == told_) return;
        told_ = now;
        hovering.emit(std::move(now));
    }

    void line_up(const TextMeasurer* m) {
        LineUp all;
        for (PyPlot* p : link_->plots) {
            const LineUp one = p->needs(m);
            all.left = std::max(all.left, one.left);
            all.right = std::max(all.right, one.right);
            if (one.x) all.x = all.x ? prism::plot::AxisRange{std::min(all.x->min, one.x->min), std::max(all.x->max, one.x->max), false} : one.x;
        }
        for (PyPlot* p : link_->plots)
            if (std::exchange(p->lined_up, all) != all && p != this) p->notify();
    }

    void take_x_of(const PyPlot& other) {
        x_range.set(other.x_range.get());
        auto v = view.get();
        v.offset_x = other.view.get().offset_x;
        v.scale_x = other.view.get().scale_x;
        view.set(v);
    }

    void give_x_to_linked() {
        if (!link_ || link_->copying) return;
        const auto link = link_;
        link->copying = true;
        for (PyPlot* p : std::vector{link->plots})
            if (p != this) p->take_x_of(*this);
        link->copying = false;
    }

    void emit_x_shown() {
        give_x_to_linked();
        const auto shown = visible_x();
        const std::pair now{shown.min, shown.max};
        if (now == told_x_) return;
        told_x_ = now;
        x_shown.emit(shown.min, shown.max);
    }

    std::shared_ptr<PlotLink> link_;
    std::pair<double, double> told_x_{};
    Graph shows_ = Graph::None;
    std::vector<std::string> track_names_;
    double flame_total_ = 0.0;
    std::optional<PlotHit> told_;
    std::vector<Connection> watching_;   // last: it watches the fields above, so it goes first
};

struct SlotPlot : SlotBase {
    PyPlot plot;
    void build(ViewBuilder& vb) override { vb.canvas(plot); }
};

}  // namespace prism_py
