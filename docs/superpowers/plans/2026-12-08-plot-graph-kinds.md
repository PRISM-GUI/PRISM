# Plot graph kinds: spans, timelines, flame graphs — implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Plot gets graph kinds behind one interface; spans are the first new kind, with builders for timelines and flame graphs; placing a plot takes one call.

**Architecture:** `plot::PlotModel` / `PlotPanel` keep their line series and gain a list of graph kinds; a span kind draws `{start, end, lane, label}` rectangles in data units through the existing `PlotMapping`, ticks, zoom and cursor. Pure logic (visible-range search, sub-pixel merging, nesting, folded stacks, flame layout, hit testing) is free functions tested without a window.

**Tech Stack:** C++26 (GCC 16, `-freflection` optional), Meson, doctest, PRISM's DrawList/Theme/TextMeasurer.

**Spec:** docs/superpowers/specs/2026-12-08-timeline-flamegraph-design.md

## Global Constraints

- Repo PRISM /home/jeandet/Documents/prog/PRSIM, branch `main` (user rule: no feature branches). Commit with explicit pathspecs; never `-a`, `add -A`, checkout, stash, reset. End messages with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Never push. Untracked `uv.lock` is not ours.
- AGENTS.md rules: non-template code in `src/<module>/*.cpp` (libprism), templates/reflection/short getters in headers; no mutable `inline` variables in headers; never a nested namespace named bare `detail` (use e.g. `plot_detail`); strong geometry types (`X`/`Y`/`DX`/`DY`/`Width`/`Height`), no bare float coordinates in new APIs; compile-time dispatch over vtables for widget behaviour where it fits (a small type-erased kind holder like `plot::Series` is fine); `simplify:` comments on deliberate cuts; no comment-decorated blocks — extract functions.
- Existing Plot users unchanged: `add_series`, `XYData`, `PlotSource`, `vb.canvas(plot).depends_on(...)` keep compiling and drawing the same pixels (`tests/test_pixels.cpp`, plot tests stay green).
- Works with and without `-freflection`, and on the bare-metal/embedded build (no new heavy deps; `std::string` labels are fine; no exceptions in hot paths).
- Scale: 1M spans: one frame visits only visible spans and merges sub-pixel ones per lane; no allocation per span per frame (reuse buffers across frames).
- Default time format: SI prefixes (`ns`, `µs`, `ms`, `s`), app-overridable like `x_tick_format`.
- Builds and tests run on the laptop container (pc-p-jeandet, podman `prism-build`), ONE command at a time, foreground, Bash tool timeout 600000 ms; never backgrounded; never two at once. Sync: from PRISM `rsync -a --exclude 'builddir*/' --exclude .venv/ --exclude .cvenv/ --exclude subprojects/ycpp/ --exclude .git/ --exclude .superpowers/ --exclude __pycache__ ./ pc-p-jeandet:prism-box/PRSIM/` (never `--delete`). Build+test: `ssh pc-p-jeandet 'podman exec -w /home/coder/PRSIM prism-build bash -lc "ninja -C builddir 2>&1 | tail -5 && meson test -C builddir --no-rebuild --print-errorlogs 2>&1 | tail -15"' 2>&1 | grep -v squashfs`. A single test: `meson test -C builddir --no-rebuild <name>`.
- New tests registered in `tests/meson.build` (`headless_tests` map for window-free ones). Pixel tests per AGENTS.md (properties of pixels, shown to fail with the bug reintroduced; `PRISM_PIXEL_DUMP=<dir>` to look).
- Before a task ends: compile each touched `.cpp` at `-O3 -Werror -Wall -Wextra` in the container (take the command from `builddir/compile_commands.json`, swap `-O0` for `-O3`, `-o /tmp/x.o`, drop `-MD -MQ -MF`).

## Review Focus

1. Empty data, one span, zero-length spans (start == end), negative or reversed spans (end < start), NaN/inf times: no crash, nothing drawn for the bad ones.
2. Extreme zoom: zoomed so one span is wider than 1e6 px, or 1M spans in one pixel: correct clipping, labels stay inside, no float overflow in pixel math.
3. A span plot in a `PlotGroup` with line panels: shared x zoom/pan/cursor keep working; the line panels' pixels unchanged.
4. Labels: empty, very long, non-ASCII (UTF-8 cut on a code-point boundary when ellipsized).
5. Folded-stack text with blank lines, missing weight, non-numeric weight, `;;` empty frames, CRLF, a trailing newline: bad lines skipped, the rest kept.

---

### Task 1: Placing a plot takes one call

**Files:** `include/prism/app/view_builder.hpp` (or where `canvas` is), `include/prism/widgets/plot.hpp`, tests `tests/test_plot*.cpp` (find the existing plot tests), `doc/widgets/graphics/plot.md`, `examples/showcase/showcase_plot.cpp`.

**Produces:** a single call that places a `PlotModel` (and a `PlotGroup`/`PlotPanel` if they are placed the same way) and repaints on every field change that today needs `depends_on`. Prefer `vb.canvas(plot)` doing it by itself when the model exposes its fields (e.g. a model member listing them, found by a concept), so no new name is needed; old `depends_on` chains still compile.

- [ ] Step 1: failing test: a headless app with `vb.canvas(plot)` and no `depends_on`; changing `plot.view` (and `revision` via `notify()`) repaints / re-records the canvas.
- [ ] Step 2: run → FAIL. Step 3: implement. Step 4: full suite → PASS; update the doc page and showcase to the one-call form.
- [ ] Step 5: commit `feat(plot): vb.canvas(plot) repaints on the plot's own fields; no depends_on needed`

### Task 2: Graph kinds and the span kind's pure logic

**Files:** create `include/prism/widgets/plot_spans.hpp`, `src/widgets/plot_spans.cpp` (check how libprism compiles `src/` subdirs in `src/meson.build`; create the subdir entry if needed), test `tests/test_plot_spans.cpp`.

**Produces:**
- `plot::Span { double start; double end; int lane; std::string label; }` (or a label index if that is what scales — builder's call), `plot::SpanSource` concept (`size()`, `span(i)` returning something convertible to/readable as a `Span`), `plot::SpanData` (vector of spans, kept sorted by (lane, start) by a `sort()`/constructor).
- The graph-kind interface (the spec's goal 8): a small type-erased holder (like `plot::Series`) with: data range (`x`, `y`), `draw(DrawList&, const PlotMapping&, const Theme&, const TextMeasurer*, KindDrawCache&)`, `hit(double x, double y) -> optional<Hit>`, `describe(Hit) -> std::string`.
- Pure functions, each tested: visible index range of a lane for `[x0, x1]` (binary search; spans sorted by start; must also find long spans that start before `x0` and end inside — store per-lane prefix max of `end`, or document the cut with `simplify:`); sub-pixel merging producing draw rects for one lane given a pixel width per data unit (adjacent spans whose pixel extent < ~1 px merge into one block; output reuses a buffer); label fitting (ellipsize on a UTF-8 code-point boundary to a pixel width with a `TextMeasurer`, or no label if under ~2 chars); stable color for a label (hash → `default_series_colors`-style palette from the theme); hit test (lane from y, then the span containing x).
- Review Focus 1, 2 and 4 cases as tests.

- [ ] Steps: tests first (RED), implement, full suite, `-O3 -Werror` on the new .cpp, commit `feat(plot): span data and the graph-kind interface (visible range, sub-pixel merging, labels, hit test)`

### Task 3: Spans in PlotModel and PlotPanel

**Files:** `include/prism/widgets/plot.hpp`, `include/prism/widgets/plot_render.hpp` (and `src/` for non-templates), tests `tests/test_plot_spans.cpp`, a pixel case in `tests/test_pixels.cpp`.

**Consumes:** Task 2. **Produces:** `PlotModel::add_spans(SpanSource, SpanStyle)` (+ remove/clear/count like series), same on `PlotPanel`; auto-fit includes span kinds (y = lanes `0 .. max_lane + 1`); lane names on the y axis when a plot has span kinds (`lane_labels` member, a `std::vector<std::string>`, empty → lane numbers); x-only zoom/pan by default when a plot holds only span kinds; hover: the span under the pointer is described in a tooltip-like box drawn by the plot (label + duration via `x_tick_format` or the SI default); `Field<std::optional<plot::SpanHit>> selected` set on click (Field must be comparable; define equality); selected span outlined.

- [ ] Steps: tests first (fit range with spans; hit/selection through `handle_canvas_input` with synthetic events; y labels; line-series pixels unchanged), pixel test (a span covers exactly its x range and lane rows; label inside its span) shown to fail with the bug reintroduced; implement; full suite; `-O3`; commit `feat(plot): span series in plots: lanes, labels, hover and selection`

### Task 4: Timeline builder

**Files:** `include/prism/widgets/plot_timeline.hpp`, `src/widgets/plot_timeline.cpp`, test `tests/test_plot_timeline.cpp`.

**Produces:** `plot::timeline::Track { std::string name; std::vector<Interval> intervals; }`, `Interval { double start, end; std::string label; }`; `plot::timeline::build(std::span<const Track>) -> TimelineData { SpanData spans; std::vector<std::string> lane_labels; }`: per track, lanes from nesting (an interval inside another goes one lane deeper; overlapping-but-not-nested intervals go to the next free lane), tracks stacked one above the other, the track name on its first lane (other lanes of the track labelled empty). Plus `PlotModel::set_timeline(TimelineData)` or equivalent one-liner for the user.

- [ ] Steps: tests first (nested, siblings, partial overlap, unsorted input, empty track, two tracks), implement, full suite, `-O3`, commit `feat(plot): timeline builder: tracks of intervals become span lanes`

### Task 5: Flame graph builder

**Files:** `include/prism/widgets/plot_flame.hpp`, `src/widgets/plot_flame.cpp`, test `tests/test_plot_flame.cpp`.

**Produces:** `plot::flame::Stacks` with `add(std::span<const std::string_view> frames, double weight)` and `parse_folded(std::string_view text) -> Stacks` (Review Focus 5); `plot::flame::from_timeline(const TimelineData&)` (nested spans → call paths, weight = duration minus nothing: total; self computed in layout); `plot::flame::layout(const Stacks&, Orientation) -> FlameData { SpanData spans; per-frame total and self; }` (merge by call path, siblings sorted by name, x = cumulative weight, lane = depth, flame orientation flips lanes); hover text "name — total (p%), self"; click on a frame sets the plot's x range to that frame (helper `plot::flame::zoom_to(PlotModel&, const SpanHit&)` or done by the kind's click behaviour — builder's call, documented); x tick format default: plain weight (the app may give its own).

- [ ] Steps: tests first (merge of equal paths, self vs total, ordering, orientation, parser edge cases, from_timeline), implement, full suite, `-O3`, commit `feat(plot): flame graph builder: folded stacks, layout as spans, click to zoom`

### Task 6: Showcase, docs, gallery, web, perf_lab

**Files:** `examples/showcase/showcase_timeline.cpp`, `examples/showcase/showcase_flame.cpp` (+ `examples/showcase/meson.build`), screenshots (`doc/screenshots/…` the way the plot one is made — find the script), `doc/widgets/graphics/plot.md` (sections "Spans", "Timeline", "Flame graph", each with a complete example = the showcase struct), `examples/widget_gallery/plot_tab.cpp` (a timeline panel in a group under a signal + a flame graph), `examples/perf_lab/` (a 1M-span case with its `--headless N` report line).

- [ ] Steps: build; generate screenshots; LOOK at them (Read the PNG/SVG) and fix what looks wrong; `sphinx-build -W doc /tmp/out` clean; web: `scripts/build_web_site.sh` + COOP/COEP server + headless Chromium in real time via playwright-core (see AGENTS.md and the user's web-testing notes) — open the gallery's plot tab, zoom with the wheel, hover a span, click a frame; screenshot and look; perf_lab numbers recorded in the report; full suite; commit `docs(plot): spans, timelines and flame graphs: showcase, gallery, perf_lab`
