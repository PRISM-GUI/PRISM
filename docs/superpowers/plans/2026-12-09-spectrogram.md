# Spectrogram graph kind — implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Plot gets a grid graph kind (spectrograms, waterfalls, any 2-D scalar field) drawn by resampling to a screen-sized image, with colour maps, a colour bar, a live ring buffer and an SDR-like demo.

**Architecture:** A grid kind sits beside spans behind `plot::GraphKind`. Its draw resamples the data into a recycled screen-sized pixel buffer (pixel → cell lookup, reduce, colour) and hands it to the backends as an `ImageCmd`; a live even-binned waterfall scrolls the cached pixels and resamples only the new rows. Pure logic (lookup, reduction, colour maps, value scaling, scroll decision, ring buffer) is free functions tested without a window.

**Tech Stack:** C++26 (GCC 16, `-freflection` optional), Meson, doctest, PRISM's DrawList/Image/Theme/TextMeasurer, `audio::Input`.

**Spec:** docs/superpowers/specs/2026-12-09-spectrogram-design.md

## Global Constraints

- Repo PRISM /home/jeandet/Documents/prog/PRSIM, branch `main` (user rule: no feature branches). Commit with explicit pathspecs; never `-a`, `add -A`, checkout, stash, reset. End messages with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Never push. Untracked `uv.lock` is not ours.
- AGENTS.md rules: non-template code in `src/<module>/*.cpp` (libprism), templates/reflection/short getters in headers; no mutable `inline` variables in headers; never a nested namespace named bare `detail` (use e.g. `grid_detail`); strong geometry types (`X`/`Y`/`DX`/`DY`/`Width`/`Height`), no bare float coordinates in new APIs; `simplify:` comments on deliberate cuts; no comment-decorated blocks — extract functions.
- Existing plot users unchanged: line series, spans, timelines, flame graphs keep their API (`hovered`/`selected` of `SpanHit`, `on_span_click`, `add_spans`, `add_timeline`, `add_flame_graph`) and pixels (`tests/test_pixels.cpp` and all plot tests stay green).
- No render-layer change: grids draw through the existing `ImageCmd` (immutable images); pixel buffers are recycled once the backend releases them, so a steady-state frame does not allocate. `simplify:` names the upgrade (updatable image with dirty rows).
- Frame cost bounded by the plot's pixels, not by the data size, at any zoom.
- Works with and without `-freflection`, and builds for the bare-metal/embedded targets (no new deps; no exceptions in hot paths; nothing desktop-only in the kind).
- Builds and tests run on the laptop container (pc-p-jeandet, podman `prism-build`), ONE command at a time, foreground, Bash tool timeout 600000 ms; never backgrounded; never two at once. Sync: from PRISM `rsync -a --exclude 'builddir*/' --exclude .venv/ --exclude .cvenv/ --exclude subprojects/ycpp/ --exclude .git/ --exclude .superpowers/ --exclude __pycache__ ./ pc-p-jeandet:prism-box/PRSIM/` (never `--delete`). Build+test: `ssh pc-p-jeandet 'podman exec -w /home/coder/PRSIM prism-build bash -lc "ninja -C builddir 2>&1 | tail -5 && meson test -C builddir --no-rebuild --print-errorlogs 2>&1 | tail -15"' 2>&1 | grep -v squashfs`. A single test: `meson test -C builddir --no-rebuild <name>`.
- New tests registered in `tests/meson.build` (`headless_tests` for window-free ones). Pixel tests per AGENTS.md (pixel properties, shown to fail with the bug reintroduced; `PRISM_PIXEL_DUMP=<dir>` to look).
- Before a task ends: compile each touched `.cpp` at `-O3 -Werror -Wall -Wextra` in the container (from `builddir/compile_commands.json`, `-O0`→`-O3`, `-o /tmp/x.o`, drop `-MD -MQ -MF`) and a clang/libc++ `-fsyntax-only` check without `-freflection`.

## Review Focus

1. Bad values: NaN/inf cells, an empty grid (0 rows or 0 bins), one row, one bin: no crash; NaN cells drawn as the "no data" colour (transparent), not as the map's low end.
2. Extreme zoom: one cell wider than the whole plot; 1M rows in one pixel column; a value range of zero width (all cells equal): no division by zero, no float overflow in index math.
3. Uneven data: bin edges not strictly increasing (repeated or reversed), row times unsorted or with gaps far larger than a row: rejected or sorted as documented, gaps drawn empty.
4. Live data: the ring buffer wraps while the plot is zoomed/panned; rows pushed from another thread during a draw; the plot resized mid-stream; the scroll fast path must give the same pixels as a full rebuild.
5. Groups: a grid panel with a colour bar under line panels: plot areas stay aligned (shared left and right margins), shared x zoom/pan/cursor work, existing pixels unchanged when no panel has a colour bar.

---

### Task 1: Kind-neutral hits and per-kind draw caches

**Files:** `include/prism/widgets/plot_spans.hpp` (`GraphKindModel`, `GraphKind`, `KindDrawCache`), `include/prism/widgets/plot.hpp` (`KindLayer`), `src/widgets/plot*.cpp` as needed, tests in `tests/test_plot_spans.cpp`.

**Produces:**
- `plot::KindHit = std::variant<SpanHit, CellHit>`; `plot::CellHit { std::size_t kind; std::size_t row; std::size_t bin; double value; double x0, x1, y0, y1; bool operator==(const CellHit&) const = default; }` (defined here so Task 4 only fills it).
- `GraphKindModel`: `hit(map, p) -> std::optional<KindHit>`, `describe(const KindHit&) -> std::string`, `draw(dl, map, t, Cache&)` where each kind declares its own `using Cache = ...;` and `GraphKind` stores it type-erased (one cache per slot). The span kinds' `Cache` is today's `KindDrawCache`.
- `KindLayer` routes a `SpanHit` to the existing `hovered`/`selected`/`on_span_click` unchanged; a `CellHit` goes to a new `Field<std::optional<CellHit>> hovered_cell` (tooltip from `describe`).

- [ ] Step 1: tests first: a dummy kind returning a `CellHit` sets `hovered_cell` and leaves `hovered` empty; span hover/select/click tests untouched and still green; a kind's cache persists across draws (a counter kind sees its own cache).
- [ ] Step 2: run → FAIL (compile). Step 3: implement. Step 4: full suite → PASS, -O3, clang.
- [ ] Step 5: commit `refactor(plot): graph kinds return kind-neutral hits and own their draw caches`

### Task 2: Grid data and the resampler (pure logic)

**Files:** create `include/prism/widgets/plot_grid.hpp`, `src/widgets/plot_grid.cpp`, test `tests/test_plot_grid.cpp`.

**Produces:**
- `plot::GridSource` concept: `rows()`, `bins()`, `row_extent(r) -> std::pair<double,double>` (x start/end), `bin_extent(b) -> std::pair<double,double>` (y), `value(r, b) -> float`, `revision() -> std::uint64_t`.
- Tiers: `plot::EvenGrid { double x0, dx, y0, dy; std::size_t rows, bins; std::vector<float> values /* row-major */; }`, `plot::Grid` (explicit `row_starts`, optional `row_ends` or `max_gap` — a row ends at the next start unless farther than `max_gap`, then at `start + typical dx`; `bin_edges` size bins+1). Constructors validate: non-increasing bin edges → sorted or rejected (decide, document, test); unsorted rows sorted with values.
- `enum class Reduce { Max, Mean };`
- `void resample(const GridSource auto& g, const PlotMapping& map, GridOrientation o, Reduce r, std::span<float> out_values, Width w, Height h)` — template in the header, the index math in `src/` helpers: per pixel column the row range (binary search on extents), per pixel row the bin range; reduce over the covered cells; NaN where no cell (gaps, outside); a pixel inside one cell takes that cell's value (nearest).
- `enum class GridOrientation { TimeX, FrequencyX };` (TimeX default: rows along x, bins along y; FrequencyX: bins along x, rows along y, newest row on top).
- `simplify:` where a pixel's reduction over many cells is O(cells) and the ceiling (a per-row prefix max for Max at huge zoom-out).

- [ ] Step 1: tests first: even grid 4×3 onto 4×3 pixels is identity; onto 2×3 Max and Mean; a 1-cell grid fills every pixel; NaN cells stay NaN under Max/Mean of only NaNs and are ignored when mixed; a gap between rows gives NaN pixels; uneven bin edges map to the right pixel rows; FrequencyX transposes; 1M rows into 1 pixel column finishes (a time-free step-count assert); Review Focus 1-3 cases.
- [ ] Step 2: RED. Step 3: implement. Step 4: full suite, -O3, clang.
- [ ] Step 5: commit `feat(plot): grid data and the screen resampler (even and uneven bins, gaps, max/mean)`

### Task 3: Colour maps, value scale, live ring buffer

**Files:** `include/prism/widgets/plot_grid.hpp` / `src/widgets/plot_grid.cpp` (or `plot_colormap.hpp/.cpp` if the first grows past ~300 lines), test `tests/test_plot_grid.cpp`.

**Produces:**
- `enum class ColorMap { Viridis, Magma, Inferno, Grey, Diverging };` `Color color_at(ColorMap, float t /*0..1*/)` from 256-entry tables (viridis/magma/inferno from matplotlib's published tables, CC0); `Grey` black→white; `Diverging` blue→white→red.
- `struct ValueScale { enum Kind { Linear, Log } kind = Linear; std::optional<std::pair<float,float>> range; }` — `Log` maps values through 10·log10 (dB) unless the data already are dB (a flag `already_db`); auto range = min/max of the finite visible values (decide percentiles vs min/max; document).
- `void colorize(std::span<const float> values, const ValueScale&, std::pair<float,float> range, ColorMap, std::span<std::uint32_t> rgba)` — NaN → fully transparent; zero-width range → the map's middle colour.
- `plot::LiveGrid` (a `GridSource`): fixed `bins`, `history` rows, x step `dx`, a ring of rows; `push(std::span<const float> row, double x)` callable from any thread (lock-free single producer into the existing `mpsc_queue`/`Channel` pattern, drained on the UI thread by `drain()`, or a mutex with a `simplify:` — pick the codebase's established way, check `core/channel.hpp`); `appended_since(revision) -> std::size_t` for the scroll decision.

- [ ] Step 1: tests first: viridis endpoints and midpoint match the table; NaN → alpha 0; Log of 1 → 0 dB, of 0 → floor (not -inf); zero-width range; ring wraps after `history` rows with row extents still increasing; `appended_since` counts; a producer thread pushing 10k rows while the test thread drains loses none (ordered).
- [ ] Step 2: RED. Step 3: implement. Step 4: full suite, -O3, clang.
- [ ] Step 5: commit `feat(plot): colour maps, value scales and a live grid ring buffer`

### Task 4: Grids in PlotModel and PlotPanel

**Files:** `include/prism/widgets/plot.hpp`, `include/prism/widgets/plot_render.hpp`, `src/widgets/plot.cpp`, `src/widgets/plot_grid.cpp`, tests `tests/test_plot_grid.cpp`, a pixel case in `tests/test_pixels.cpp`.

**Consumes:** Tasks 1-3. **Produces:**
- `std::size_t add_grid(GridSource auto source, GridStyle style = {})` on `PlotModel` and `PlotPanel` (removal/clear via the existing kind slot functions). `struct GridStyle { ColorMap map = ColorMap::Viridis; ValueScale scale{}; Reduce reduce = Reduce::Max; GridOrientation orientation = GridOrientation::TimeX; bool color_bar = true; std::function<std::string(double)> x_format, y_format, value_format; }`.
- Draw: resample into a cached float buffer + RGBA `Image`; rebuild when the mapping, style or data revision changes; the scroll fast path when only rows were appended, the grid is even, orientation along the scroll axis and the view is following the newest row — shift the cached pixels by the rows' pixel width and resample only the new strip (must equal a full rebuild: test). Buffers recycled when `shared_ptr::use_count()==1`.
- Fit: x from row extents, y from bin extents (TimeX), swapped for FrequencyX; a live grid's default view follows the newest `history` rows.
- Colour bar: in the plot's right margin (width from the tick labels), value ticks via `nice_ticks`, the colour gradient drawn as a small image; `PlotGroup` panels share the widest right margin like the left one; no colour bar anywhere → margins and pixels unchanged.
- Hover: `hovered_cell` tooltip "x — y: value" with the style's formatters (defaults: plot's `x_tick_format`/SI for x, plain for y, `{:.3g}` + " dB" when Log).

- [ ] Step 1: tests first: fit; a draw produces exactly one `ImageCmd` covering the plot area; scroll fast path pixels == full rebuild pixels after pushes (compare the two buffers); no new image buffer allocated across 100 steady frames (count via a hook or `use_count` reuse); hover gives the right cell; group alignment with and without colour bar; Review Focus 4-5 cases. Pixel test (SDL): a 2-cell grid paints its two colours in exactly its two halves at 1x and 2x; colour bar present and the plot area shrinks by its width; shown to fail with the bug reintroduced.
- [ ] Step 2: RED. Step 3: implement. Step 4: full suite, -O3, clang; dump frames and look.
- [ ] Step 5: commit `feat(plot): grid graph kind in plots: resampled image, scroll fast path, colour bar, hover`

### Task 5: SDR-like demo

**Files:** move the FFT out of `examples/model_synth_rack/dsp/spectrum.hpp` into `examples/common/fft.hpp` (synth rack includes it; its tests stay green); create `examples/sdr_waterfall/` (`main.cpp`, `radio_source.hpp/.cpp`, `meson.build`, registered in `examples/meson.build`), tests `tests/test_sdr_waterfall.cpp` (headless).

**Produces:**
- `RadioSource`: pure generator of complex IQ blocks at a sample rate (e.g. 2.4 MS/s simulated, scaled down for the web): white noise floor, 3-4 carriers (one AM-modulated), a slow frequency sweep, periodic bursts; deterministic from a seed.
- `spectrum_row(std::span<const std::complex<float>> iq, std::span<float> out_db)`: Hann window, complex FFT, fftshift (DC centred), dB.
- The app: a `PlotGroup` with a spectrum line panel (frequency on x, dB on y) above a `LiveGrid` waterfall panel (`GridOrientation::FrequencyX`, newest on top, shared x = frequency), a producer thread pushing rows at ~60/s; controls: colour map, dB range, Max/Mean, pause; a "Microphone" mode feeding `audio::Input` blocks (real FFT magnitude, 0..sr/2) instead of the radio source.
- Runs on desktop and in the web build (threads already supported there).

- [ ] Step 1: tests first: a single carrier at +200 kHz peaks in the right bin after fftshift; noise floor level within ±3 dB of expected; same seed → same rows; the synth rack's FFT tests still pass after the move.
- [ ] Step 2: RED. Step 3: implement. Step 4: full suite, -O3, clang; run the app headless-capable path if any, else build it.
- [ ] Step 5: commit `feat(examples): SDR-like waterfall demo with a synthetic radio and a microphone mode`

### Task 6: Showcase, docs, gallery, perf_lab, web

**Files:** `examples/showcase/showcase_spectrogram.cpp` (+ meson), screenshot via `scripts/update_screenshots.sh` (only the new SVG committed), `doc/widgets/graphics/plot.md` ("Spectrogram" section: complete example = the showcase struct; `add_grid`, tiers, `LiveGrid`, `GridStyle`, colour maps, scales, orientation, colour bar, group margins, hover, the no-render-change `simplify:`), `examples/widget_gallery/plot_tab.cpp` (a small live waterfall), `examples/perf_lab/` (`--grid` cases: live 4096 bins at 100 rows/s; fixed 100k rows × 1k bins zoomed out and in; frame times in the `--headless N` report).

- [ ] Steps: build; generate the screenshot; LOOK at it and fix what looks wrong; `sphinx-build -W doc /tmp/out` clean; web: `scripts/build_web_site.sh` in the container (emsdk in `~/emsdk`), COOP/COEP server + headless Chromium (playwright-core, real time) locally — open the gallery's plot tab and the SDR demo if it is on the site, hover the waterfall, zoom, pan, change colour map; screenshot and look; perf_lab numbers in the report; full suite; commit `docs(plot): spectrograms: showcase, gallery, perf_lab`
