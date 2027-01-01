#pragma once
// The methods of the plot handles. Mutations convert and check their arguments on the calling
// thread, then post one operation to the logic thread.

#include "plot_graphs.hpp"
#include "plot_handles.hpp"
#include "py_model.hpp"

namespace prism_py {

struct SeriesSpec {
    prism::plot::XYData data;
    prism::plot::SeriesStyle style;
};

inline SeriesSpec series_of(nb::handle xs, nb::handle ys, const std::string& color, float thickness, bool fill,
                            const std::string& name = {}) {
    SeriesSpec out{{numbers_of<double>(xs, "xs"), numbers_of<double>(ys, "ys")}, {.thickness = thickness, .fill = fill, .name = name}};
    check_same_length("xs", out.data.xs.size(), "ys", out.data.ys.size());
    if (!color.empty()) out.style.color = hex_color(color);
    return out;
}

// [(xs, ys), (xs, ys, color), (xs, ys, color, name), ...]
inline std::vector<SeriesSpec> series_list_of(nb::handle list, float thickness) {
    constexpr const char* shape = "replace_series(): each series must be (xs, ys), (xs, ys, color) or (xs, ys, color, name)";
    std::vector<SeriesSpec> out;
    for (const nb::object& item : items_of(list, "the series")) {
        if (!nb::isinstance<nb::tuple>(item) || nb::len(item) < 2 || nb::len(item) > 4) raise_type(shape);
        const nb::tuple t = nb::borrow<nb::tuple>(item);
        const auto text_at = [&](std::size_t i, const char* what) {
            return nb::len(t) > i && !t[i].is_none() ? text_of(t[i], what) : std::string{};
        };
        out.push_back(series_of(t[0], t[1], text_at(2, "color"), thickness, false, text_at(3, "name")));
    }
    return out;
}

inline void add_series(const PlotOps& h, nb::object xs, nb::object ys, const std::string& color, float thickness, bool fill,
                       const std::string& name) {
    h.post([spec = series_of(xs, ys, color, thickness, fill, name)](PyPlot& p) { p.add_series(spec.data, spec.style); });
}

inline void replace_series(const PlotOps& h, nb::object xs, nb::object ys, nb::object color, float thickness, bool fill) {
    if (ys.is_none() && (!color.is_none() || fill))
        raise_type("replace_series(): color/fill are not valid with the list form — set color per series in the (xs, ys, color) tuple");
    std::vector<SeriesSpec> all;
    if (ys.is_none()) all = series_list_of(xs, thickness);
    else all.push_back(series_of(xs, ys, color.is_none() ? std::string{} : text_of(color, "color"), thickness, fill));
    h.post([all = std::move(all)](PyPlot& p) {
        p.clear_series();
        for (const SeriesSpec& s : all) p.add_series(s.data, s.style);
        p.notify();
    });
}

inline void set_point_tips(const PlotOps& h, nb::object xs, nb::object texts) {
    prism::plot::PointTips tips{numbers_of<double>(xs, "xs"), texts_of(texts, "texts")};
    if (tips.xs.size() != tips.texts.size()) raise_value("set_point_tips(): one text for each x");
    h.post([tips = std::move(tips)](PyPlot& p) {
        p.set_point_tips(tips);
        p.notify();
    });
}

inline void set_labels(const PlotOps& h, std::optional<std::string> x, std::optional<std::string> y) {
    h.post([x = std::move(x), y = std::move(y)](PyPlot& p) {
        if (x) p.x_label.set(*x);
        if (y) p.y_label.set(*y);
    });
}

inline void set_date_axis(const PlotOps& h, bool on) {
    h.post([on](PyPlot& p) {
        p.x_dates = on;
        p.notify();
    });
}

inline void set_log10_axes(const PlotOps& h, bool x, bool y) {
    h.post([x, y](PyPlot& p) {
        p.x_log10 = x;
        p.y_log10 = y;
        p.notify();
    });
}

inline void set_spans(const PlotOps& h, nb::object starts, nb::object ends, nb::object lanes, nb::object labels,
                      nb::object lane_names, nb::object colors, nb::object tips, const std::string& unit, double row_height) {
    h.post([data = spans_of(starts, ends, lanes, labels, colors, tips), style = span_style(unit), rows = row_height_of(row_height),
            names = lane_names.is_none() ? std::vector<std::string>{} : texts_of(lane_names, "lane_names")](PyPlot& p) {
        p.show(PyPlot::Graph::Spans, true, [&](PyPlot& plot) {
            plot.lane_height = rows;
            plot.lane_labels.set(names);
            plot.add_spans(data, style);
        });
    });
}

inline void set_timeline(const PlotOps& h, nb::object tracks_in, const std::string& unit, double row_height) {
    const auto tracks = tracks_of(tracks_in);
    std::vector<std::string> names;
    for (const auto& t : tracks) names.push_back(t.name);
    h.post([data = prism::plot::timeline::build(tracks), names = std::move(names), style = span_style(unit),
            rows = row_height_of(row_height)](PyPlot& p) {
        p.show(PyPlot::Graph::Timeline, true, [&](PyPlot& plot) {
            plot.lane_height = rows;
            plot.show_timeline(data, names, style);
        });
    });
}

inline void set_flame_graph(const PlotOps& h, nb::object stacks, const std::string& unit, const std::string& roots,
                            double row_height) {
    using prism::plot::LaneOrder;
    const auto order = choice_of<LaneOrder>(roots, "roots", {{"top", LaneOrder::TopDown}, {"bottom", LaneOrder::BottomUp}});
    h.post([data = prism::plot::flame::layout(stacks_of(stacks)), style = span_style(unit), order,
            rows = row_height_of(row_height)](PyPlot& p) {
        p.show(PyPlot::Graph::Flame, false, [&](PyPlot& plot) {
            plot.lane_height = rows;
            plot.lane_order = order;
            plot.show_flame(data, style);
        });
    });
}

inline void set_grid(const PlotOps& h, nb::object values, nb::object rows, nb::object columns, const std::string& colors,
                     const std::string& scale, nb::object range, const std::string& reduce, bool waterfall,
                     const std::string& unit) {
    auto grid = std::make_shared<const prism::plot::Grid>(grid_of(values, rows, columns));
    h.post([grid, style = grid_style_of(colors, scale, range, reduce, waterfall, unit)](PyPlot& p) {
        p.show(PyPlot::Graph::Grid, true, [&](PyPlot& plot) { plot.add_grid(grid, style); });
    });
}

inline void set_bars(const PlotOps& h, nb::object names, nb::object values, nb::object colors, bool horizontal, const std::string& unit) {
    const auto graph = horizontal ? PyPlot::Graph::BarRows : PyPlot::Graph::Bars;
    prism::plot::BarStyle style{.value_format = [unit](double v) { return amount_text(v, unit); }};
    h.post([data = bars_of(names, values, colors), style = std::move(style), graph](PyPlot& p) {
        p.show(graph, true, [&](PyPlot& plot) {
            plot.lane_height = 20.f;
            if (graph == PyPlot::Graph::BarRows) plot.add_bar_rows(data, style);
            else plot.add_bars(data, style);
        });
    });
}

inline void set_histogram(const PlotOps& h, nb::object samples, std::optional<std::int64_t> bins, nb::object range, const std::string& unit) {
    prism::plot::BarStyle style{.edge_format = [unit](double v) { return amount_text(v, unit); }};
    h.post([data = histogram_of(samples, bins, range), style = std::move(style)](PyPlot& p) {
        p.show(PyPlot::Graph::Histogram, true, [&](PyPlot& plot) { plot.add_bars(data, style); });
    });
}

inline void set_waves(const PlotOps& h, nb::object waves, std::optional<double> end, std::optional<double> tick, double row_height, double gap) {
    h.post([data = waves_of(waves, end), style = wave_style_of(tick, gap), rows = row_height_of(row_height)](PyPlot& p) {
        p.show(PyPlot::Graph::Waves, true, [&](PyPlot& plot) {
            plot.lane_height = rows;
            plot.show_waves(data, style);
        });
    });
}

inline void set_x_range(const PlotOps& h, nb::handle range) {
    const auto ends = range_of(range);
    h.post([ends](PyPlot& p) {
        if (ends) p.set_visible_x(ends->first, ends->second);
        else p.fit_x();
    });
}

inline void set_y_range(const PlotOps& h, nb::handle range) {
    const auto ends = range_of(range);
    h.post([ends](PyPlot& p) {
        if (ends) p.set_visible_y(ends->first, ends->second);
        else p.fit_y();
    });
}

// `others`: BoundPlot or PlotHandle, whichever each is.
inline void link_plots(const PlotOps& h, const nb::args& others) {
    std::vector<PlotOps> all{h};
    for (nb::handle other : others) {
        if (nb::isinstance<BoundPlot>(other)) all.push_back(nb::cast<const BoundPlot&>(other));
        else if (nb::isinstance<PlotHandle>(other)) all.push_back(nb::cast<const PlotHandle&>(other));
        else raise_type("link(): needs plots");
    }
    h.post([all = std::move(all)](PyPlot& p) {
        if (all.size() < 2) {
            p.leave_link();
            return p.notify();
        }
        const auto link = std::make_shared<PlotLink>();
        for (const PlotOps& each : all)
            if (each.plot && !std::ranges::contains(link->plots, each.plot)) each.plot->join_link(link);
    });
}

inline void clear_graph(const PlotOps& h) {
    h.post([](PyPlot& p) { p.show(PyPlot::Graph::None, true, [](PyPlot&) {}); });
}

// Subscribes `cb` to one of the plot's hubs for as long as the handle `self` lives.
template <typename Hub>
nb::object observe_plot(nb::object self, const PlotOps& h, Hub PyPlot::* hub, nb::callable cb) {
    if (!h.plot) raise_value("this handle is not bound to a Model");
    auto connection = (h.plot->*hub).connect(WeakCallback(cb));
    connection.keep_alive(h.owner);
    return keep_connection(self, std::move(connection), cb);
}

inline nb::object observe_point_click(nb::object self, const PlotOps& h, nb::callable cb) {
    if (!h.plot) raise_value("this handle is not bound to a Model");
    auto connection = h.plot->point_clicked.connect(WeakCallback(cb));
    connection.keep_alive(h.owner);
    return keep_connection(self, std::move(connection), cb);
}

inline nb::object observe_cursors(nb::object self, const PlotOps& h, nb::callable cb) {
    if (!h.plot) raise_value("this handle is not bound to a Model");
    auto connection = h.plot->cursors.on_change().connect(
        [call = WeakCallback(cb)](const prism::plot::PlotCursors& c) { call(c.first, c.second); });
    connection.keep_alive(h.owner);
    return keep_connection(self, std::move(connection), cb);
}

template <typename Sender>
nb::object observe_rows(nb::object self, const PlotOps& h, Sender prism::plot::KindLayer::* sender, nb::callable cb) {
    if (!h.plot) raise_value("this handle is not bound to a Model");
    auto connection = ((*h.plot).*sender).connect([call = WeakCallback(cb)](auto... rows) { call(rows...); });
    connection.keep_alive(h.owner);
    return keep_connection(self, std::move(connection), cb);
}

inline nb::object observe_picked_row(nb::object self, const PlotOps& h, nb::callable cb) {
    if (!h.plot) raise_value("this handle is not bound to a Model");
    auto connection = h.plot->picked_lane.on_change().connect(
        [call = WeakCallback(cb), plot = h.plot](const std::optional<std::size_t>&) { call(plot->picked_row()); });
    connection.keep_alive(h.owner);
    return keep_connection(self, std::move(connection), cb);
}

template <typename H>
void bind_series(nb::class_<H>& c) {
    c.def("add_series", [](const H& h, nb::object xs, nb::object ys, std::string color, float thickness, bool fill, std::string name) {
             add_series(h, xs, ys, color, thickness, fill, name);
         }, nb::arg("xs"), nb::arg("ys"), nb::arg("color") = "", nb::arg("thickness") = 2.f, nb::arg("fill") = false,
             nb::arg("name") = "",
         "Append a series; xs and ys are lists or numpy arrays of one length. color is '#rrggbb' "
         "(malformed strings raise ValueError at the call site). A series with a name is in the legend.")
        .def("set_point_tips", [](const H& h, nb::object xs, nb::object texts) { set_point_tips(h, xs, texts); },
             nb::arg("xs"), nb::arg("texts"),
             "texts[i] is shown when the pointer is nearest to xs[i], in place of the pointer's "
             "coordinates: name a chart's points. Call it after replace_series(), which "
             "(like clear_series()) forgets them.")
        .def("observe_point_click", [](nb::object self, nb::callable cb) {
             return observe_point_click(self, nb::cast<const H&>(self), cb);
         }, nb::arg("callback"),
             "cb(index) on a click, with the index of the nearest point named by set_point_tips(). "
             "Subscribe before the app runs. The subscription lives as long as this handle (or its Model) does.")
        .def("clear_series", [](const H& h) { h.post([](PyPlot& p) { p.clear_series(); }); }, "Remove all series.")
        .def("notify", [](const H& h) { h.post([](PyPlot& p) { p.notify(); }); },
             "Retrigger a redraw after mutating series in place.")
        .def("replace_series", [](const H& h, nb::object xs, nb::object ys, nb::object color, float thickness, bool fill) {
             replace_series(h, xs, ys, color, thickness, fill);
         }, nb::arg("xs"), nb::arg("ys") = nb::none(), nb::kw_only(),
             nb::arg("color") = nb::none(), nb::arg("thickness") = 2.f, nb::arg("fill") = false,
             "Atomically replace all series: replace_series(xs, ys) for one series, or "
             "replace_series([(xs, ys, color, name), ...]) for several: color and name may be left out or None: a series "
             "without a color takes the theme's for its place. "
             "Those with a name are in the legend.")
        .def("series_count", [](const H& h) { return h.template read<std::size_t>([](const PyPlot& p) { return p.series_count(); }); },
             "Dispatched read. Number of series.")
        .def("series_len", [](const H& h, std::size_t i) {
             return h.template read<std::size_t>([i](const PyPlot& p) { return p.series_len(i); });
         }, nb::arg("i"), "Dispatched read. Point count of series i.");
}

template <typename H>
void bind_axes(nb::class_<H>& c) {
    c.def("set_labels", [](const H& h, std::optional<std::string> x, std::optional<std::string> y) {
             set_labels(h, std::move(x), std::move(y));
         }, nb::kw_only(), nb::arg("x") = nb::none(), nb::arg("y") = nb::none(),
         "Set axis labels; None leaves the axis unchanged.")
        .def("set_date_axis", [](const H& h, bool on) { set_date_axis(h, on); }, nb::arg("on") = true,
             "The x are seconds since 1970-01-01 00:00 UTC: the axis shows round dates and times, and the pointer and "
             "the cursors say theirs in full. Stays until it is turned off.")
        .def("set_log10_axes", [](const H& h, bool x, bool y) { set_log10_axes(h, x, y); }, nb::kw_only(),
             nb::arg("x") = false, nb::arg("y") = false,
             "The x, the y, you give are base 10 logarithms (numpy.log10(values)): the axis writes the values they "
             "stand for, as powers of ten. Stays until it is turned off.")
        .def_prop_rw("x_range", [](const H& h) {
             return h.template read<std::pair<double, double>>([](PyPlot& p) {
                 const auto shown = p.visible_x();
                 return std::pair{shown.min, shown.max};
             });
         }, [](const H& h, nb::object range) { set_x_range(h, range); }, nb::for_setter(nb::arg("range").none()),
             "(low, high): what the x axis shows, the user's zoom included (dispatched read). Set it to zoom there; "
             "None shows the whole width and follows the data again.")
        .def_prop_rw("y_range", [](const H& h) {
             return h.template read<std::pair<double, double>>([](PyPlot& p) {
                 const auto shown = p.visible_y();
                 return std::pair{shown.min, shown.max};
             });
         }, [](const H& h, nb::object range) { set_y_range(h, range); }, nb::for_setter(nb::arg("range").none()),
             "(low, high): what the y axis shows, as x_range for the x. The rows of set_spans() go down from 0: row 2 is "
             "from -3 to -2.")
        .def("link", [](const H& h, nb::args others) { link_plots(h, others); },
             "link(*others): these plots, placed one below the other, show the same x: a zoom of one is a zoom of all, "
             "they start with the x of all their data, and their margins are the same, so that their axes line up. "
             "Replaces the links they had; link() alone takes this plot out of its own.")
        .def("observe_x_range", [](nb::object self, nb::callable cb) {
             return observe_plot(self, nb::cast<const H&>(self), &PyPlot::x_shown, cb);
         }, nb::arg("callback"),
             "callback(low, high) when the user or the app zooms or moves along x. Not when new data stretches the "
             "axis. The thread and lifetime of observe_click().")
        .def_prop_rw("cursors", [](const H& h) {
             using Pair = std::pair<std::optional<double>, std::optional<double>>;
             return h.template read<Pair>([](PyPlot& p) { return Pair{p.cursors.get().first, p.cursors.get().second}; });
         }, [](const H& h, nb::object cursors) {
             h.post([cursors = cursors_of(cursors)](PyPlot& p) { p.cursors.set(cursors); });
         }, nb::for_setter(nb::arg("cursors").none()),
             "(first, second): two x marked by a line across the plot, None for one that is not there; the time "
             "between them is said under the first. Set a number, a pair or None. On waves a click puts the first, "
             "Shift and a click the second.")
        .def("observe_cursors", [](nb::object self, nb::callable cb) {
             return observe_cursors(self, nb::cast<const H&>(self), cb);
         }, nb::arg("callback"),
             "callback(first, second) when a cursor is put, moved or taken away. The thread and lifetime of observe_click().")
        .def_prop_rw("picked_row", [](const H& h) {
             return h.template read<std::optional<std::size_t>>([](PyPlot& p) { return p.picked_row(); });
         }, [](const H& h, std::optional<std::size_t> row) {
             h.post([row](PyPlot& p) { p.pick_row(row); });
         }, nb::for_setter(nb::arg("row").none()),
             "The row of set_waves(), set_spans() or set_timeline() lit from side to side, or None. A click on waves "
             "or on their names picks one; Up and Down pick the next, Left and Right go from one of its changes to the next.")
        .def("observe_picked_row", [](nb::object self, nb::callable cb) {
             return observe_picked_row(self, nb::cast<const H&>(self), cb);
         }, nb::arg("callback"), "callback(row) when picked_row changes, None for no row. The thread and lifetime of observe_click().")
        .def("observe_row_name_click", [](nb::object self, nb::callable cb) {
             return observe_rows(self, nb::cast<const H&>(self), &PyPlot::row_name_clicked, cb);
         }, nb::arg("callback"), "callback(row) on a click on the name of a row of set_waves(). The thread and lifetime of observe_click().")
        .def("observe_row_moved", [](nb::object self, nb::callable cb) {
             return observe_rows(self, nb::cast<const H&>(self), &PyPlot::row_moved, cb);
         }, nb::arg("callback"),
             "callback(row, to) when the name of a row of set_waves() was dragged elsewhere: call set_waves() with the row moved "
             "to place `to`. The thread and lifetime of observe_click().")
        .def_prop_rw("right_click_resets", [](const H& h) {
             return h.template read<bool>([](const PyPlot& p) { return p.right_click_resets; });
         }, [](const H& h, bool resets) { h.post([resets](PyPlot& p) { p.right_click_resets = resets; }); },
             "Whether a right click shows the whole plot again (the default). Set it to False where a right click opens a menu.")
        .def_prop_ro("pointer", [](const H& h) {
             return h.template read<std::optional<std::pair<double, double>>>([](PyPlot& p) -> std::optional<std::pair<double, double>> {
                 const auto at = p.cursor.get();
                 return at.visible ? std::optional{std::pair{at.data_x, at.data_y}} : std::nullopt;
             });
         }, "(x, y) under the pointer, None when it is not on the plot: for a menu opened there.")
        .def("reset_view", [](const H& h) { h.post([](PyPlot& p) { p.reset_view(); }); },
             "Zoom back to the whole of what is shown.")
        .def_prop_rw("x_label", [](const H& h) { return h.template read<std::string>([](const PyPlot& p) { return p.x_label.get(); }); },
                     [](const H& h, std::string s) { set_labels(h, std::move(s), std::nullopt); }, "X axis label.")
        .def_prop_rw("y_label", [](const H& h) { return h.template read<std::string>([](const PyPlot& p) { return p.y_label.get(); }); },
                     [](const H& h, std::string s) { set_labels(h, std::nullopt, std::move(s)); }, "Y axis label.");
}

template <typename H>
void bind_graphs(nb::class_<H>& c) {
    c.def("set_spans", [](const H& h, nb::object starts, nb::object ends, nb::object lanes, nb::object labels,
                          nb::object lane_names, nb::object colors, nb::object tips, std::string unit, double row_height) {
             set_spans(h, starts, ends, lanes, labels, lane_names, colors, tips, unit, row_height);
         }, nb::arg("starts"), nb::arg("ends"), nb::kw_only(), nb::arg("lanes") = nb::none(), nb::arg("labels") = nb::none(),
         nb::arg("lane_names") = nb::none(), nb::arg("colors") = nb::none(), nb::arg("tips") = nb::none(),
         nb::arg("unit") = "s", nb::arg("row_height") = 20.0,
         "Show rectangles from starts[i] to ends[i], in row lanes[i] (0 is the top one; None: all in "
         "row 0), named labels[i]. Lists or numpy arrays of one length. lane_names names the rows. "
         "unit prints the durations: 's' as '4 ms', another as '12 MB'. row_height is in pixels, 0 "
         "stretches the rows to the plot. colors: '#rrggbb' for all, or a list with one (or None) for each; "
         "None: one by the label. tips are what the tooltips say, in place of the name and the duration. "
         "Replaces the graph shown before. A click gives a SpanHit.")
        .def("set_timeline", [](const H& h, nb::object tracks, std::string unit, double row_height) {
             set_timeline(h, tracks, unit, row_height);
         }, nb::arg("tracks"), nb::kw_only(), nb::arg("unit") = "s", nb::arg("row_height") = 20.0,
         "Show tracks one above the other: {name: [(start, end, label), ...], ...} or a list of "
         "(name, intervals). An interval inside another goes one row lower. unit and row_height as "
         "in set_spans(). Replaces the graph shown before. A click gives an IntervalHit.")
        .def("set_flame_graph", [](const H& h, nb::object stacks, std::string unit, std::string roots, double row_height) {
             set_flame_graph(h, stacks, unit, roots, row_height);
         }, nb::arg("stacks"), nb::kw_only(), nb::arg("unit") = "", nb::arg("roots") = "top", nb::arg("row_height") = 20.0,
         "Show where time (or memory...) went. stacks is folded text ('main;load;read 12' a line), "
         "{('main', 'load', 'read'): 12, ...} or a list of (frames, weight), root first; equal stacks "
         "add up. unit prints the weights: 's' as '4 ms', another as '12 MB'. roots is 'top' or "
         "'bottom'. A click zooms to the frame and gives a FrameHit; a right click zooms back. "
         "Replaces the graph shown before.")
        .def("set_grid", [](const H& h, nb::object values, nb::object rows, nb::object columns, std::string colors,
                            std::string scale, nb::object range, std::string reduce, bool waterfall, std::string unit) {
             set_grid(h, values, rows, columns, colors, scale, range, reduce, waterfall, unit);
         }, nb::arg("values"), nb::kw_only(), nb::arg("rows") = nb::none(), nb::arg("columns") = nb::none(),
         nb::arg("colors") = "viridis", nb::arg("scale") = "linear", nb::arg("range") = nb::none(),
         nb::arg("reduce") = "max", nb::arg("waterfall") = false, nb::arg("unit") = "",
         "Show values[row][column] as colours (a spectrogram, a heat map): a 2-D numpy array or rows "
         "of one length. Rows go along x, columns up y; waterfall=True puts columns along x and rows "
         "up y. rows and columns say where: the start of each, or its edges (one more), increasing; "
         "None counts 0, 1, 2. NaN is a hole. colors: viridis, magma, inferno, grey, diverging. "
         "scale: linear, log (powers, shown in dB) or db (already dB). range: (low, high) in the "
         "scale's unit; None follows the data, and a few cells far from the others do not stretch it; "
         "'full' follows them too. reduce: max or mean, where cells share a pixel. "
         "Replaces the graph shown before. A click gives a CellHit.")
        .def("set_bars", [](const H& h, nb::object names, nb::object values, nb::object colors, bool horizontal, std::string unit) {
             set_bars(h, names, values, colors, horizontal, unit);
         }, nb::arg("names"), nb::arg("values"), nb::kw_only(), nb::arg("colors") = nb::none(),
         nb::arg("horizontal") = false, nb::arg("unit") = "",
         "Show a bar for each name, in the order given. However many there are, the tooltip gives the "
         "whole name of the one under the pointer. horizontal=True puts one bar a row, its name on the "
         "left, its value at its end: a list to scroll, for long names. NaN draws no bar. unit prints "
         "the values as in set_spans(). colors: '#rrggbb' for all, or a list with one (or None) for "
         "each. Replaces the graph shown before. A click gives a BarHit.")
        .def("set_histogram", [](const H& h, nb::object samples, std::optional<std::int64_t> bins, nb::object range, std::string unit) {
             set_histogram(h, samples, bins, range, unit);
         }, nb::arg("samples"), nb::kw_only(), nb::arg("bins") = nb::none(), nb::arg("range") = nb::none(),
         nb::arg("unit") = "",
         "Count the samples that fall in each of `bins` equal intervals of range=(low, high). None: "
         "from the smallest to the largest, in a number of bins that suits them. NaN and samples "
         "outside are left out. unit is the samples'. Replaces the graph shown before. A click gives a "
         "BarHit, whose start and end are the interval.")
        .def("set_waves", [](const H& h, nb::object waves, std::optional<double> end, std::optional<double> tick, double row_height, double gap) {
             set_waves(h, waves, end, tick, row_height, gap);
         }, nb::arg("waves"), nb::kw_only(), nb::arg("end") = nb::none(), nb::arg("tick") = nb::none(), nb::arg("row_height") = 20.0, nb::arg("gap") = 2.0,
         "Show digital signals, one a row: waves is a list of (name, times, values), where the signal became "
         "values[i] at times[i]. values is one text for a bit, a letter a change ('01x1'; z floats, any other letter "
         "than 0, 1, l and h is unknown), or a list of texts for a bus, written as they are (an x among the digits is "
         "unknown). The last values hold until end. tick is how many seconds a unit of time lasts when the times "
         "count something (1e-12: picoseconds); clicks then fall on whole times. None: times are seconds. "
         "A signal is also a dict of name, times, values and, as needed: radix (how the bits a bus's values are given in "
         "are written: 'hex', 'decimal', 'signed', 'binary', 'octal', 'ascii'; 'text' as given) and width, its bits; color; "
         "curve=True, a line as high as the value, over rows rows; marks, (start, end) pairs shaded in red; heading=True, only "
         "a name, above the rows that follow. gap is the pixels between a signal and the next, taken from the rows: make them "
         "taller by as much to keep the height of the signals. "
         "The values at the first cursor are beside the names. Replaces the graph shown before. A click gives a WaveHit.")
        .def("clear_graph", [](const H& h) { clear_graph(h); },
             "Remove what the last set_...() showed; the series stay.")
        .def("observe_click", [](nb::object self, nb::callable cb) {
             return observe_plot(self, nb::cast<const H&>(self), &PyPlot::clicked, cb);
         }, nb::arg("callback"),
             "callback(hit) on a click on the graph shown: a SpanHit, IntervalHit, FrameHit, CellHit, BarHit or WaveHit, "
             "as the set_...() that showed it says. Not on a block of spans too small to tell apart: "
             "zoom in first. On the logic thread; lives as long as this handle (or its Model) does.")
        .def("observe_hover", [](nb::object self, nb::callable cb) {
             return observe_plot(self, nb::cast<const H&>(self), &PyPlot::hovering, cb);
         }, nb::arg("callback"),
             "callback(hit) when the pointer comes on another span, cell or bar, callback(None) when it is "
             "on none or leaves the plot. The hits, thread and lifetime of observe_click().");
}

inline void bind_plot_hits(nb::module_& m) {
    nb::class_<SpanHit>(m, "SpanHit", "A span of BoundPlot.set_spans() under the pointer.")
        .def_ro("index", &SpanHit::index, "Its index in the lists given.")
        .def_ro("start", &SpanHit::start)
        .def_ro("end", &SpanHit::end)
        .def_ro("lane", &SpanHit::lane)
        .def_ro("label", &SpanHit::label)
        .def("__repr__", [](const SpanHit& h) { return fmt::format("SpanHit(index={}, label='{}')", h.index, h.label); });
    nb::class_<IntervalHit>(m, "IntervalHit", "An interval of BoundPlot.set_timeline() under the pointer.")
        .def_ro("track", &IntervalHit::track, "The track's name.")
        .def_ro("track_index", &IntervalHit::track_index, "The track's index in what was given.")
        .def_ro("index", &IntervalHit::index, "The interval's index in its track.")
        .def_ro("start", &IntervalHit::start)
        .def_ro("end", &IntervalHit::end)
        .def_ro("label", &IntervalHit::label)
        .def("__repr__", [](const IntervalHit& h) {
            return fmt::format("IntervalHit(track='{}', index={}, label='{}')", h.track, h.index, h.label);
        });
    nb::class_<FrameHit>(m, "FrameHit", "A frame of BoundPlot.set_flame_graph() under the pointer.")
        .def_prop_ro("name", [](const FrameHit& h) { return h.path.empty() ? std::string{} : h.path.back(); })
        .def_prop_ro("path", [](const FrameHit& h) { return nb::tuple(nb::cast(h.path)); }, "The names from the root to this frame.")
        .def_ro("total", &FrameHit::total, "The weight of the frame and all it called.")
        .def_ro("own", &FrameHit::own, "The weight of the frame itself.")
        .def_ro("share", &FrameHit::share, "total over the weight of the whole graph, from 0 to 1.")
        .def("__repr__", [](const FrameHit& h) {
            return fmt::format("FrameHit(path='{}', total={})", fmt::join(h.path, ";"), h.total);
        });
    nb::class_<CellHit>(m, "CellHit", "A cell of BoundPlot.set_grid() under the pointer.")
        .def_ro("row", &CellHit::row)
        .def_ro("column", &CellHit::column)
        .def_ro("value", &CellHit::value, "values[row][column]")
        .def_ro("x", &CellHit::x, "(start, end) on the x axis.")
        .def_ro("y", &CellHit::y, "(start, end) on the y axis.")
        .def("__repr__", [](const CellHit& h) { return fmt::format("CellHit(row={}, column={}, value={})", h.row, h.column, h.value); });
    nb::class_<prism::plot::WaveChanges>(m, "WaveChanges",
        "The changes of a signal, for a dict's \"changes\" in set_waves(): kept once, shown as often as you want.")
        .def("__init__", [](prism::plot::WaveChanges* self, nb::object times, nb::object values) {
             new (self) prism::plot::WaveChanges(wave_changes_of(times, values, "a wave"));
         }, nb::arg("times"), nb::arg("values"), "The signal became values[i] at times[i], as in set_waves(). On any thread.")
        .def("__len__", &prism::plot::WaveChanges::size, "How many there are, without those that repeat a value.");
    nb::class_<WaveHit>(m, "WaveHit", "A signal of BoundPlot.set_waves() under the pointer.")
        .def_ro("index", &WaveHit::index, "Its index in the list given.")
        .def_ro("name", &WaveHit::name)
        .def_ro("value", &WaveHit::value, "Its value there.")
        .def_ro("time", &WaveHit::time, "The time pointed at: that of a change next to the pointer, if there is one.")
        .def_ro("start", &WaveHit::start, "Since when it has that value.")
        .def_ro("end", &WaveHit::end, "Until when.")
        .def("__repr__", [](const WaveHit& h) { return fmt::format("WaveHit(index={}, name='{}', value='{}', time={})", h.index, h.name, h.value, h.time); });
    nb::class_<BarHit>(m, "BarHit", "A bar of BoundPlot.set_bars() or set_histogram() under the pointer.")
        .def_ro("index", &BarHit::index, "Its index in the lists given, or among the histogram's bars.")
        .def_ro("name", &BarHit::name, "The name given; a histogram's bar has its interval, as text.")
        .def_ro("value", &BarHit::value, "The value given, or the count of samples.")
        .def_ro("start", &BarHit::start, "Where a histogram's bar starts.")
        .def_ro("end", &BarHit::end, "Where a histogram's bar ends.")
        .def("__repr__", [](const BarHit& h) { return fmt::format("BarHit(index={}, name='{}', value={})", h.index, h.name, h.value); });
}

template <typename H>
void bind_plot_methods(nb::class_<H>& c) {
    bind_series(c);
    bind_axes(c);
    bind_graphs(c);
}

}  // namespace prism_py
