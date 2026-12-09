# Plot

A plot draws line series against two axes, and lets the user zoom and pan. It also draws
[spans](#spans), [timelines](#timeline) and [flame graphs](#flame-graph).
It is a canvas: place it with `vb.canvas(plot)`.

```cpp
#include <prism/widgets/plot.hpp>

struct PlotShowcase {
    plot::PlotModel plot;

    void setup_data() {
        constexpr int N = 200;
        std::vector<double> xs(N), ys(N);
        for (int i = 0; i < N; ++i) {
            double t = static_cast<double>(i) / (N - 1) * 4.0 * std::numbers::pi;
            xs[static_cast<size_t>(i)] = t;
            ys[static_cast<size_t>(i)] = std::sin(t) * std::exp(-t * 0.1);
        }

        auto colors = plot::default_series_colors(ui::default_theme());
        plot.add_series(plot::XYData{std::move(xs), std::move(ys)},
                        plot::SeriesStyle{colors[0], 2.f});
        plot.x_label.set("Time (s)");
        plot.y_label.set("Amplitude");
        plot.notify();
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};
```

<img src="../../screenshots/plot.svg" alt="A damped sine wave with labelled axes" width="600"/>

## `plot::PlotModel`

| Member | Type | Meaning |
|---|---|---|
| `x_range`, `y_range` | `Field<plot::AxisRange>` | each axis's range |
| `x_label`, `y_label` | `Field<std::string>` | the axes' titles |
| `view` | `Field<plot::ViewTransform>` | the user's zoom and pan |
| `cursor` | `Field<plot::CursorState>` | where the crosshair is |
| `revision` | `Field<std::uint32_t>` | bumped by `notify()`: the data changed |
| `x_tick_format` | `std::function<std::string(double)>` | how x ticks print; empty: plain numbers |

| Method | Does |
|---|---|
| `add_series(source, style)` | adds a series |
| `add_series(xs, ys, style)` | adds a series from two vectors |
| `remove_series(index)`, `clear_series()` | removes series |
| `series_count()`, `series_len(index)` | counts |
| `notify()` | tells the plot its data changed: call it after changing a series |
| `reset_view()` | back to the full range |

`plot::AxisRange` is `{min, max, auto_fit}`. With `auto_fit` (the default), the axis fits the
data. Set `auto_fit = false` with your own `min` and `max` to fix it.

`plot::SeriesStyle`:

| Member | Type | Default | Meaning |
|---|---|---|---|
| `color` | `core::Color` | blue | the line's color |
| `thickness` | `float` | `2` | the line's width |
| `fill` | `bool` | `false` | fills between the line and `baseline` |
| `baseline` | `double` | `0` | where the fill stops |

`plot::default_series_colors(theme)` gives colors that read on the theme.

## Large series

A series need not be two vectors. Any type with `size()`, `x(i)` and `y(i)` is a source
(`plot::PlotSource`), so a plot can read a ring buffer or a memory-mapped file in place:

```cpp
struct Ramp {
    std::size_t size() const { return 1'000'000; }
    double x(std::size_t i) const { return static_cast<double>(i); }
    double y(std::size_t i) const { return static_cast<double>(i % 1000); }
};

// in PlotShowcase::setup_data() above:
plot.add_series(Ramp{}, plot::SeriesStyle{});
```

The three calls must agree for one scan: one scan reads `size()` once, then calls `x(i)` and
`y(i)` for every index below that count, and nothing clamps the index. A source that shrinks in
the middle is read past its end, and a `std::vector` aborts on the assertion in a debug build.

So a source a worker thread refills needs a stable shape:

- a snapshot: the worker fills a buffer of its own, and the plot is given the finished one;
- or a ring buffer of fixed capacity that returns a default value for an index past its end.

Clearing a vector and refilling it is neither: between the two calls its size changes under the
plot.

Before drawing, the plot reduces a series to what the screen can show, so a million points
draw as fast as a few thousand.
The [perf lab](https://prism-gui.github.io/PRISM/perf_lab.html) plots a million points under
live data.

## Spans

A span is an interval on a lane: a task on a thread, a phase of a run. A plot draws spans next to
line series, or alone. Add them with `add_spans`:

```cpp
plot.add_spans({
    (0.0, 4.0, 0, 'load'),
    (4.0, 9.0, 0, 'simulate'),
    (5.0, 6.5, 1, 'solve'),
});
```

A `plot::Span` is `{start, end, lane, label}`. Lane 0 is the top row. A span with a bad time (NaN,
infinity, or an end before its start) is skipped.
A frame draws only the visible spans, and spans too small to see merge into one block per
lane. The tooltip of such a block says `N spans`. In a release build, a million spans on 16
lanes take about 2 ms to draw zoomed all the way out, and under a millisecond zoomed in
(`perf_lab --headless 3` prints the numbers).

`add_spans` also takes a `plot::SpanData`, or any type with `size()` and `span(i)` (a
`plot::SpanSource`), read once when you add it. Its second argument, a `plot::SpanStyle`, sets
`labels` (default on), `font_size`, and `duration_format`: how the tooltip prints a
duration (default: SI units, `ns`, `µs`, `ms`, `s`). Durations never use `x_tick_format`, since
a clock-time tick would print them wrongly.

| Member of the plot | Meaning |
|---|---|
| `lane_labels` | `Field<std::vector<std::string>>`: the name of each lane, on the y axis. It sets the minimum number of lanes: a name past the last span still gets a lane (a timeline's empty track) |
| `lane_order` | `plot::LaneOrder::TopDown` (default, lane 0 on top) or `BottomUp` (lane 0 at the bottom, a classic flame graph) |
| `lane_height` | a lane's height in pixels, `20` by default; `0` stretches the lanes to fill the plot |
| `lane_numbers` | numbers on the y axis when no lane has a name; `true` by default |
| `hovered`, `selected` | `Field<std::optional<plot::SpanHit>>`: the span under the pointer, the span last clicked |
| `hovered_cell` | `Field<std::optional<plot::CellHit>>`: the grid cell under the pointer, set by a kind that hits cells instead of spans (`hovered` stays empty then) |
| `on_span_click` | called with the `plot::SpanHit` on every click on a span |
| `zoom_axes` | `plot::ZoomAxes::Auto` (default: spans zoom time only), `Both` (the wheel also changes the lane height, the drag scrolls the lanes) or `XOnly` |

A `plot::SpanHit` holds the span, its lane, and `source_index`: its place in the list you gave.
On a block of merged spans, `merged` is the number of spans in the drawn block, more than one, and `span` is the block's drawn extent, with no label: a click on a flame graph's block zooms to that extent.

A kind of your own goes in with `add_kind(plot::GraphKind{...})`. The struct names its draw buffers as `using Cache = ...;` (one is made per kind in the plot and handed to every `draw`), and its `hit` returns a `plot::KindHit`, a `SpanHit` or a `CellHit`: the plot sets `hovered` or `hovered_cell` from it, and passes it back to `describe(const plot::KindHit&)` for the tooltip. A click selects and calls `on_span_click` for span hits only.

The crosshair `cursor` the pointer makes shows only while the pointer is over the plot. One you
set from the app (to link the crosshairs of two plots) always shows. `clear_spans()` takes back
the lane names `add_timeline` set and the lane numbers `add_flame_graph` turned off.

With a fixed lane height, lanes that do not fit the plot scroll: drag in y. The wheel zooms
time only (with `zoom_axes = Both` it zooms the rows about the pointer). A top-down span plot has a
negative y range (lane 0 spans y from -1 to 0), so read it with `lane_order` in mind if you set
`y_range` yourself. The same holds for the `data_y` of `cursor`. The lane of a hit is
`SpanHit::span.lane`, never a y value.

## Timeline

A timeline puts tracks of intervals (threads, devices, tasks) one above the other. An interval
inside another goes one lane lower.

```cpp
#include <prism/widgets/plot.hpp>

using namespace prism;

struct TimelineShowcase {
    plot::PlotModel plot;

    TimelineShowcase() {
        const std::vector<plot::timeline::Track> tracks{
            {"main", {{0.0, 9.2, "frame"}, {0.5, 2.0, "input"}, {2.0, 6.5, "update"},
                      {2.5, 4.0, "physics"}, {4.0, 6.0, "ai"}, {6.5, 8.5, "draw"}}},
            {"worker", {{1.0, 3.5, "decode"}, {4.0, 8.0, "upload"}, {5.0, 7.0, "compress"}}},
            {"disk", {{2.0, 2.8, "read"}, {6.0, 8.8, "write"}}},
        };
        plot.add_timeline(plot::timeline::build(tracks));
        plot.x_tick_format = [](double t) { return std::to_string(static_cast<int>(t)) + " ms"; };
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};
```

<img src="../../screenshots/timeline.svg" alt="Three tracks of intervals, main, worker and disk, with nested intervals on lower lanes" width="600"/>

`plot::timeline::build(tracks)` turns tracks into lanes and lane names. `add_timeline` adds
them. Build every track in one call: a second `add_timeline` replaces `lane_labels`.

To trace a click back to your data, ask the plot where the span came from:

```cpp
plot.on_span_click = [&](const plot::SpanHit& hit) {
    if (auto origin = plot.timeline_origin(hit))
        use(tracks[origin->track].intervals[origin->interval]);
};
```

## Flame graph

A flame graph shows where time went, from stacks: each frame is as wide as the time spent in
it and below it. The input is folded stacks, one stack per line, the frames separated by `;`,
then a weight.

```cpp
#include <prism/widgets/plot.hpp>

using namespace prism;

struct FlameShowcase {
    plot::PlotModel plot;

    FlameShowcase() {
        constexpr std::string_view folded =
            "main;parse;lex 30\n"
            "main;parse;build 20\n"
            "main;render;layout 25\n"
            "main;render;paint;raster 40\n"
            "main;render;paint;text 15\n"
            "main;io 10\n";
        plot.lane_order = plot::LaneOrder::BottomUp;
        plot.add_flame_graph(plot::flame::layout(plot::flame::parse_folded(folded)));
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};
```

<img src="../../screenshots/flame.svg" alt="A flame graph: main at the bottom, parse, render and io above it, then their callees" width="600"/>

- `plot::flame::parse_folded(text)` reads folded stacks. A line that is blank, or has no valid
  weight, is skipped. `plot::flame::Stacks::add(frames, weight)` builds the same by hand.
- `plot::flame::from_timeline(data)` makes stacks from a timeline: a span's parents are the
  spans around it on the lanes above.
- `plot::flame::layout(stacks)` gives the `FlameData`, and `add_flame_graph(data)` draws it.
- The plot's `lane_order` is yours. `BottomUp` is the classic flame, `TopDown` an icicle graph.
- Click a frame to zoom to it. A right click or the M key goes back to the whole graph.
- The tooltip gives a frame's name, its total, its share and its self time. The share is of the
  whole graph, not of the zoomed frame. Pass a `SpanStyle` with `duration_format` to
  `add_flame_graph` to print weights in your unit; the default prints plain numbers.

## Grids

`add_grid(source, plot::GridStyle{})` draws a 2-D field of values (a spectrogram, a waterfall)
as one image the size of the plot, coloured by a colour map, with a colour bar in the right
margin. The source is a `plot::EvenGrid`, a `plot::Grid` (uneven rows and bins, gaps) or a shared
`plot::LiveGrid` that another thread pushes rows into: call its `drain()` on the UI thread, then
the plot's `notify()`. A live grid's view follows its newest rows until you pan or zoom; a right
click or the M key follows again. The hover tooltip reads "x — y: value" and sets `hovered_cell`.
`GridStyle` picks the colour map, a linear or dB value scale, Max or Mean where many cells share
a pixel, the orientation (time on x, or frequency on x with the newest row on top) and the
formatters. In a group, every panel takes the widest right margin, so plot areas stay aligned.

`add_grid` returns the grid's slot. `set_grid_style(slot, style)` changes its style in place, for
example from a colour map picker: the slot and the draw order stay, and the plot repaints. A
grid the app shares and changes is redrawn after `notify()` once the source says it changed: bump
an `EvenGrid`'s `version`, or assign a new `Grid` (a `Grid` is immutable). A grid keeps a few
images and rewrites one that no earlier frame still holds, so a live waterfall allocates no image
once they exist; the backends upload only the rows that changed.

```cpp
auto rows = std::make_shared<plot::LiveGrid>(/*bins*/ 1024, /*history*/ 400, /*dx*/ 1.0 / 60);
const std::size_t slot = waterfall.add_grid(
    rows, {.scale = {.kind = plot::ValueScale::Log, .already_db = true},
           .orientation = plot::GridOrientation::FrequencyX});
// later, from a control:
waterfall.set_grid_style(slot, {.map = plot::ColorMap::Viridis,
                                .orientation = plot::GridOrientation::FrequencyX});
```

## Plot groups

A `plot::PlotGroup` stacks panels that share one time axis. A panel can hold line series, spans or both. While the
x range fits the data, the panels share the fit and the left margin, so a timeline lines up
with the signal panels above it. Groups of line series only share them too: their panels now
line up on one left edge and one x range, where each used to fit its own.

```cpp
plot::PlotGroup group;
plot::PlotPanel& signal = group.add_plot("level");
plot::PlotPanel& phases = group.add_plot();
phases.add_timeline(plot::timeline::build(tracks));

// in view():
group.view(vb);
```

## Using it

- Drag to pan.
- The wheel zooms around the pointer; over an axis, it zooms that axis only.
- A right-click in the plot, or the M key, goes back to the full range.
- Moving the pointer moves the crosshair.

## Placing a plot

`vb.canvas(plot)` is the whole call. The plot repaints when its ranges, labels, view, cursor or data change (the plot lists them in
`watched_fields()`, see [Canvas](canvas.md));
`depends_on` is only for a further field you also want to repaint on.

## See also

- [Canvas](canvas.md): your own drawing.
