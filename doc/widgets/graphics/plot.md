# Plot

A plot draws line series against two axes, and lets the user zoom and pan. It also draws
[spans](#spans), [timelines](#timeline), [flame graphs](#flame-graph), [bars and
histograms](#bars-and-histograms), [spectrograms](#spectrogram) and [digital signals](#waves). Python has them all: see
[Plots](../../integrations/python-reference.md#plots) there.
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
| `x_dates` | `bool` | the x are seconds since 1970 (UTC): round dates and times on the axis, and in full at the pointer and the cursors |
| `x_log10`, `y_log10` | `bool` | the numbers given are base 10 logarithms: the axis writes the values they stand for, as powers of ten (`10⁴`, or `20`, `50` when zoomed in), and the pointer too. In a `PlotGroup`, `x_log10` is the group's and `y_log10` each panel's |

| Method | Does |
|---|---|
| `add_series(source, style)` | adds a series; one whose `style.name` is set is in the legend, at the top right |
| `add_series(xs, ys, style)` | adds a series from two vectors |
| `remove_series(index)`, `clear_series()` | removes series |
| `series_count()`, `series_len(index)` | counts |
| `set_point_tips({xs, texts})` | names the points or bars: the text whose x is nearest the pointer's shows instead of the coordinates. `clear_series()` forgets them |
| `point_clicked` | a hub to `connect(f)`: `f(index)` on a click, with the nearest named point |
| `notify()` | tells the plot its data changed: call it after changing a series |
| `reset_view()` | back to the full range |
| `visible_x()`, `set_visible_x(low, high)` | the x shown now, zoomed or not; shows that range |
| `fit_x()` | the whole x range again, the y zoom as it is |
| `visible_y()`, `set_visible_y(low, high)`, `fit_y()` | the same for y |

`plot::AxisRange` is `{min, max, auto_fit}`. With `auto_fit` (the default), the axis fits the
data. Set `auto_fit = false` with your own `min` and `max` to fix it.

`plot::SeriesStyle`:

| Member | Type | Default | Meaning |
|---|---|---|---|
| `color` | `std::optional<core::Color>` | none | the line's color; without one, the series takes the theme's color for its place: the first, the second… |
| `thickness` | `float` | `2` | the line's width |
| `fill` | `bool` | `false` | fills between the line and `baseline` |
| `baseline` | `double` | `0` | where the fill stops |
| `name` | `std::string` | `""` | its name in the legend, at the top right; empty: not in it |

`plot::default_series_colors(theme)` gives those colors.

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
    {0.0, 4.0, 0, "load"},
    {4.0, 9.0, 0, "simulate"},
    {5.0, 6.5, 1, "solve"},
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
| `hovered_cell`, `hovered_bar` | `Field<std::optional<plot::CellHit>>`, `Field<std::optional<plot::BarHit>>`: the same for a grid's cell and for a bar (`hovered` stays empty then) |
| `on_span_click`, `on_cell_click`, `on_bar_click` | called with the hit on every click on a span, a cell or a bar, once the plot is done with the click: the function may show other data |
| `zoom_axes` | `plot::ZoomAxes::Auto` (default: spans zoom time only), `Both` (the wheel also changes the lane height, the drag scrolls the lanes) or `XOnly` |

A `plot::SpanHit` holds the span, its lane, and `source_index`: its place in the list you gave.
On a block of merged spans, `merged` is the number of spans in the drawn block, more than one, and `span` is the block's drawn extent, with no label: a click on a flame graph's block zooms to that extent.

A kind of your own goes in with `add_kind(plot::GraphKind{...})`. The struct names its draw buffers as `using Cache = ...;` (one is made per kind in the plot and handed to every `draw`), and its `hit` returns a `plot::KindHit`, a `SpanHit`, a `CellHit`, a `BarHit` or a `WaveHit`: the plot sets `hovered`, `hovered_cell`, `hovered_bar` or `hovered_wave` from it, and passes it back to `describe(const plot::KindHit&)` for the tooltip. A click calls the function of its hit's type, and selects for span hits only.

The plot forgets what is hovered when the pointer leaves it. A lane's name too wide for the axis
is cut in the middle: of a path, the end is what tells it from the others.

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

- To know which frame was clicked, `plot.flame_frame(hit)` gives its `FrameStat` (name, total, self
  time, parent), and `plot::flame::path_to(plot.flame_frames(hit), hit.source_index)` the names
  from the root to it.

## Bars and histograms

`named_bars(names, values)` makes one bar for each name, `histogram(samples)` one for each
interval of numbers. `add_bars` stands them on the x axis. The tooltip gives the whole name of the
bar under the pointer, on several lines if need be, and its value.

```cpp
#include <prism/widgets/plot.hpp>

using namespace prism;

struct BarsShowcase {
    plot::PlotModel plot;

    BarsShowcase() {
        const std::vector<std::string> files{
            "src/app/widget_tree.cpp", "src/widgets/plot.cpp", "src/text/editor.cpp",
            "src/app/node_board.cpp",  "src/ui/theme.cpp",     "src/core/connection.cpp"};
        const std::vector<double> seconds{31.2, 24.8, 19.5, 17.1, 4.2, 1.6};
        plot.add_bars(plot::named_bars(files, seconds),
                      {.value_format = [](double s) { return fmt::format("{:.1f} s", s); }});
        plot.y_label.set("Compile time (s)");
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};
```

<img src="../../screenshots/bars.svg" alt="Six bars, one for each source file, their names turned under the axis" width="600"/>

- The pointer needs no aim: it is on the bar whose column it is in, at any height.
- Names that do not fit side by side are turned. When there are more names than room, some are
  left out of the axis; the tooltip still names every bar.
- When bars are thinner than a pixel, each pixel shows the tallest of its bars, and the pointer is
  on that one.
- `add_bar_rows(data)` lies the same bars down, one a row, with the name on the left and the value
  at the bar's end. The wheel scrolls the rows. It is the one to pick for long names.
- `plot::histogram(samples, {.bins = 50, .range = std::pair{0.0, 10.0}})` fixes the bins. Without
  `bins`, their number is chosen from the samples; without `range`, they go from the smallest to
  the largest. A sample that is not finite, or outside the range, is left out.
- `plot::BarData` takes your own `plot::Bar` list: `{start, end, value, name, color}`.
- `plot::BarStyle` sets the `color`, `value_format` for the values and `edge_format` for the
  intervals of a histogram's tooltip.

```cpp
plot.on_bar_click = [&](const plot::BarHit& hit) { open_file(hit.name); };
```

The wheel and the drag move along x only, so the bars keep standing on 0. Set `zoom_axes` to
`plot::ZoomAxes::Both` to zoom y too.

## Spectrogram

`add_grid(source, plot::GridStyle{})` draws a 2-D field of values (rows over bins: a
spectrogram or a waterfall) as one image the size of the plot, coloured by a colour map, with
a colour bar in the right margin.

```cpp
#include <prism/widgets/plot.hpp>

using namespace prism;

struct SpectrogramShowcase {
    plot::PlotGroup group;

    SpectrogramShowcase() {
        constexpr int rows = 400, bins = 128;
        plot::EvenGrid grid;
        grid.x0 = 0.0;
        grid.dx = 0.1;
        grid.y0 = 0.0;
        grid.dy = 0.5;
        grid.row_count = rows;
        grid.bin_count = bins;
        grid.values.resize(rows * bins);
        std::vector<double> xs(rows), ys(rows);
        for (int r = 0; r < rows; ++r) {
            const double t = r * 0.1;
            const double f0 = 15.0 + 55.0 * t / 40.0;   // chirp sweeping 15 to 70 Hz
            double power = 0.0;
            for (int b = 0; b < bins; ++b) {
                const double f = b * 0.5;
                const auto d = [f](double c, double w) { return (f - c) / w; };
                const double p = 0.01                                    // noise
                                + 50.0 * std::exp(-0.5 * d(f0, 1.2) * d(f0, 1.2))   // chirp
                                + 80.0 * std::exp(-0.5 * d(40.0, 0.8) * d(40.0, 0.8));  // line
                grid.values[r * bins + b] = float(p);
                power += p;
            }
            xs[r] = t;
            ys[r] = 10.0 * std::log10(power);
        }
        plot::GridStyle style;
        style.map = plot::ColorMap::Viridis;
        style.scale.kind = plot::ValueScale::Log;   // power shown in dB
        group.add_plot("Frequency (Hz)").add_grid(std::move(grid), style);
        group.add_plot("Power (dB)").add_series(xs, ys, {});
        group.x_label = "Time (s)";
    }

    void view(app::ViewBuilder& vb) {
        group.view(vb);
    }
};
```

<img src="../../screenshots/spectrogram.svg" alt="A spectrogram with time on the x axis: a chirp sweeping over a steady line, above a line plot of the signal's total power" width="600"/>

The signal is a chirp sweeping from 15 to 70 Hz over a steady line at 40 Hz. The panel below shows its
total power over time; the `plot::PlotGroup` makes the two panels share the time axis and
the right margin, so the plot areas and the colour bar stay aligned.

### The three sources

- `plot::EvenGrid` is a plain row-major `std::vector<float>` with a step per row and bin. To edit
  one in place, share it with `add_grid(std::shared_ptr<EvenGrid>)`; `add_grid(EvenGrid)` copies it
  and the plot reads the copy. Bump its `version` after changing the values, then `notify()` the
  plot.
- `plot::Grid` is for uneven rows and bins and gaps: explicit row starts and bin edges. It is
  immutable: a plot that shares one is changed by assigning a new `Grid`.
- `plot::LiveGrid(bins, history, dx, y0, dy)` keeps the last `history` rows, pushed from any
  thread. Call `drain()` on the UI thread, then the plot's `notify()`. Its view follows its
  newest rows until you pan or zoom; a right click or the M key follows again.

```cpp
auto rows = std::make_shared<plot::LiveGrid>(/*bins*/ 1024, /*history*/ 400, /*dx*/ 1.0 / 60);
const std::size_t slot = waterfall.add_grid(
    rows, {.scale = {.kind = plot::ValueScale::Log, .already_db = true},
           .orientation = plot::GridOrientation::FrequencyX});
```

### The style

`plot::GridStyle` picks:

- the colour map: `Viridis`, `Magma`, `Inferno`, `Grey` or `Diverging`;
- the value scale: linear; log10, which writes the values as powers of ten on a logarithmic
  colour scale (zero and negative values are transparent); or log, which prints power as dB (set
  `already_db` when the values already are). With no fixed `range`, the scale follows the data on screen; set one to hold it.
  A few cells far from the others (a hot pixel) do not stretch it: they take the end colour, and
  the tooltip gives their value. Set `exact` to go from the smallest value to the largest anyway.
  In linear, -inf is transparent, so under Mean a pixel whose cells include -inf is transparent
  (its mean is -inf); under Max the finite value wins;
- the reduction where many cells share a pixel: `Max` or `Mean`;
- the orientation: `TimeX` (rows along x, a spectrogram) or `FrequencyX` (bins along x with the
  newest row on top, a waterfall);
- `color_bar`, and the `x_format`, `y_format`, `value_format` formatters for the tooltip and the
  colour bar's labels.

`add_grid` returns the grid's slot. `set_grid_style(slot, style)` changes the style in place, for
example from a colour map picker: the slot and the draw order stay, and the plot repaints.

```cpp
// later, from a control:
waterfall.set_grid_style(slot, {.map = plot::ColorMap::Viridis,
                                .orientation = plot::GridOrientation::FrequencyX});
```

### Hover

Moving the pointer over the grid sets the plot's `hovered_cell` field and shows a tooltip
with x, y and the value. A click calls `on_cell_click` with the same `plot::CellHit`.

### Performance

A grid resamples to an image the size of the plot. A full redraw (the first frame, a zoom, a
resize, a style change) reads the cells in view. When a pixel covers many rows of a large grid, the
plot keeps blocks of rows already reduced, from the second redraw on, and reads those instead: a
twelfth more memory for `Max`, a quarter for `Mean`. Panning and the rows a live grid appends resample only the new strip, and a
steady view costs nothing. A live waterfall rewrites that same image in place: it keeps a few
images and rewrites one no earlier frame still holds, so it allocates none once they exist, and
the backends upload only the rows that changed (a following waterfall changes every row as it
scrolls, and uploads them all).

`examples/sdr_waterfall/` runs the whole thing on a synthetic radio: a producer thread pushes
spectrum rows into a `LiveGrid` the plot drains.

## Waves

Digital signals over time, one a row, as a logic analyser or a simulator shows them. A bit is a line up or
down. A bus is a box with its value written in it where there is room. An unknown value (X) is red, a floating
one (Z) a line half way up.

```cpp
plot.add_waves(plot::WaveData{{
    {"clk", {{0, 5, 10, 15, 20, 25}, "010101"}},
    {"data", {{0, 7, 21}, std::vector<std::string>{"xx", "A5", "3C"}}},
    {"ready", {{0, 12, 18}, "z10"}},
}, 30.0}, {.tick = 1e-9});
```

A `plot::Wave` is `{name, {times, values}}`: at `times[i]` the signal becomes `values[i]`, and stays so until the
next change. A bit's values are the letters of one string (`0`, `1`, `l`, `h`, `z`; any other is unknown). A bus
has a list of texts, drawn as you wrote them. The second argument of `WaveData` says until when the last values
hold. `tick` is how many seconds a unit of the times lasts: `1e-9` when they count nanoseconds. The axis and the
tooltips then say `12 ns`, and the cursors stand on whole times. `gap`, the other member of
`plot::WaveStyle`, is the space between two rows, in pixels: 2 by default.

Times and values make a `plot::WaveChanges`. It never changes and a copy costs nothing: read a large simulation
once, on another thread if it is long, then show its signals in another order or another radix by making a new
`WaveData` from the same `WaveChanges`.

A `Wave` has more members, all of them optional:

| Member | Does |
|---|---|
| `radix`, `width` | the values are the bits of a bus of `width` bits, written in this radix: `Hex`, `Decimal`, `Signed`, `Binary`, `Octal` or `Ascii`; `Text`, as you gave them; above 256 bits a decimal is written in hexadecimal |
| `color` | the colour of its line; unknown and floating values keep theirs |
| `curve`, `rows` | a line as high as the value, from the least to the greatest, over that many rows |
| `marks` | pairs of times, shaded in red between the two: where two simulations differ |
| `heading` | no signal, only a name above the rows that follow |

| In the plot | Does |
|---|---|
| the pointer on a row | says the signal, its value there, and from when to when it lasts |
| a click | puts the cursor there, on the nearest change when one is close, and picks the row |
| a click on a name | picks the row, and `row_name_clicked` says which |
| a name dragged | asks for another place: `row_moved(from, to)`, and you show the rows in their new order |
| Shift and a click | puts the second cursor; the time between the two is written |
| the wheel | zooms the time about the pointer, down to a pixel; over the names, scrolls the rows |
| the left and right arrows | move the cursor to the change before or after, in the picked row |
| the up and down arrows | pick the row above or below |
| a right click | picks the row; it also shows the whole plot, unless `right_click_resets` is false: set it so where it opens a menu |

The values under the first cursor are listed beside the names.

| Member | Type | Meaning |
|---|---|---|
| `cursors` | `Field<plot::PlotCursors>` | the two cursors, `first` and `second`, each a time or empty; set it to move them |
| `picked_lane` | `Field<std::optional<std::size_t>>` | the row picked; `picked_row()` and `pick_row(i)` count the signals instead, one of which may take several rows |
| `row_name_clicked`, `row_moved` | `core::SenderHub` | what is done to the names |
| `hovered_wave` | `Field<std::optional<plot::WaveHit>>` | what is under the pointer: the row, its name and value, the time |
| `on_wave_click` | `std::function<void(const plot::WaveHit&)>` | called on each click |

A frame costs what its pixels do, not what the changes do: changes too close to be told apart are one grey
block, found by a binary search.

From Python:

```python
self.plot.set_waves([("clk", [0, 5, 10], "010"), ("data", [0, 7], ["xx", "A5"])], end=20, tick=1e-9)
self.plot.x_range = (5, 12)          # zoom there; None: everything
self.plot.cursors = (7, None)
```

A dict says more than a tuple does:

```python
self.plot.set_waves([
    {"name": "filter", "heading": True},
    {"name": "output", "times": [0, 5, 9], "values": ["0000", "1111", "0101"], "width": 4, "radix": "signed", "curve": True, "rows": 3},
    ("clk", [0, 5, 10], "010"),
], end=20)
```

`prism.WaveChanges(times, values)` keeps the changes of a signal, for a dict's `"changes"` in the place of `"times"` and
`"values"`: what is shown again is then not read again.

## Plot groups

A `plot::PlotGroup` stacks panels that share one time axis. A panel can hold line series, spans or both. While the
x range fits the data, the panels share the fit and the left margin, so a timeline lines up
with the signal panels above it.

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
