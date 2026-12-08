# Spans in plots: timelines and flame graphs — design

Date: 2026-12-08. Repo: PRISM.

## Why

The user asked for a timeline and flame graphs in PRISM, as general widgets for app writers' own data
(not a profiler viewer; PRISM's profiler keeps exporting to Perfetto). Then: "can they be different
kinds of graphs for the same plot, instead of different widgets?" — yes: one new series kind in
`plot::PlotModel` (and `PlotPanel`/`PlotGroup`), and two ways to build its data. Desktop and web
tonight; boards, Candide and Python bindings later.

## Goals

1. **A span series kind in Plot.** `plot.add_spans(source, style)` next to `add_series`. A span is
   `{start, end, lane, label}` in data units: x from `start` to `end`, y one lane high
   (`lane .. lane + 1`). It gets Plot's x axis, ticks, wheel zoom, drag pan, reset, cursor and plot
   groups for free: a span panel in a `PlotGroup` zooms with the signal panels above it.
2. **Drawing that scales**: 1M spans stay interactive. Spans are kept sorted by start per lane;
   only the visible ones are visited (binary search); spans narrower than about a pixel merge per lane
   into one block. Labels drawn inside spans wide enough, cut with an ellipsis. A stable color per
   label (hash → theme palette), readable text on it, both themes. No allocation per span per frame.
3. **Lanes on the y axis**: a plot whose series are spans shows lane names (or track names) on the y
   axis instead of numbers, and zooms only along x by default.
4. **Hover and selection**: hovering a span shows its label and duration (app-given formatter, as
   `x_tick_format`; default for time: SI prefixes ns/µs/ms/s); clicking selects it (a `Field` the app
   observes, empty when nothing is selected).
5. **Timeline builder**: tracks of nested intervals → spans. Given intervals with start/end per track
   (the app's events, e.g. "parse 3–7 ms" inside "frame 0–16 ms"), compute lanes from nesting and stack
   tracks one above the other with their names as y labels.
6. **Flame graph builder**: folded stacks (`add_stack({"main","parse","lex"}, weight)`, and a parser
   for the `main;parse;lex 12` text format of Brendan Gregg's tools) merged by call path into a tree,
   laid out as spans: x = cumulative weight (siblings sorted by name, as classic flame graphs), lane =
   depth. Icicle (root on top, default) or flame (root at bottom). Click a frame: the x axis zooms to
   that frame; reset with the plot's usual reset. Hover shows name, total, self and percentage. A
   timeline's spans can also become stacks (nested spans → call paths, weight = duration).
7. Docs (the Plot page grows "Spans", "Timeline", "Flame graph" sections with complete examples and
   screenshots from `examples/showcase/`), the widget gallery's plot tab (so the web demo), tests,
   a `perf_lab` case with 1M spans.

8. **Graph kinds, made better as a module** (user: "like make better the plot module"): new kinds sit
   behind one small uniform interface (fit its data range, draw into a mapping, hit-test a point,
   describe a hit for the tooltip), so later kinds (bars, scatter, heatmap) slot in the same way.
   Spans are the first such kind; line series keep their API and pixels (adapted to the interface
   only if that is cheap and safe).
9. **Placing a plot takes one call.** Today `vb.canvas(plot)` needs five `.depends_on(...)` calls or
   the plot doesn't repaint; make the obvious call safe (e.g. `vb.plot(plot)`, or `vb.canvas(plot)`
   picking the plot's fields itself), keeping the old form working.

## Non-goals (tonight)

PRISM profiler integration, Chrome JSON/Perfetto import, Candide, boards, Python bindings, editing
spans, search, minimap.

## Anti-goals

- A second plot stack or a widget duplicating Plot's axis/zoom code.
- A frame that takes seconds on big data, or allocates per span every frame.
- Breaking existing Plot users (API and pixels of line series unchanged).

## Approaches considered

A. Separate `TimelineModel` / `FlameGraphModel` canvases: self-contained, but they re-implement axis,
   ticks, zoom, pan and cursor, and a timeline can't share an x axis with a signal plot.
B. **A span series kind in Plot + two data builders** (chosen, user's direction): one drawing path for
   both, everything Plot already does applies, timelines align with signals in a `PlotGroup`.
C. Spans faked as filled line series: no lanes, labels, merging or selection.

## Design notes

- Data tiers (AGENTS.md adapter pattern): a `plot::SpanSource` concept (`size()`, `span(i)`) and a
  plain `plot::SpanData`, mirroring `PlotSource`/`XYData`. The builders return `SpanData` plus lane
  labels.
- Pure logic as free functions tested without a window: visible-range search, sub-pixel merging,
  nesting → lanes, folded-stack parsing, tree building, flame layout, span hit testing, label fitting.
- Non-template code in `src/` (libprism), templates in headers (AGENTS.md).
- The flame graph's x unit is weight, so it lives in its own plot (its x axis is not time). Mixing
  spans and line series in one panel is allowed (spans use lane y units) but not a documented use.

## Left to the builder

Names inside `prism::plot` (e.g. `timeline::`/`flame::` sub-namespaces or builder functions), lane
height, palette, tooltip look, how a span plot's y range is fitted, perf_lab numbers.
