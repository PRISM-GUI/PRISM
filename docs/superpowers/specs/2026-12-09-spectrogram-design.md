# Spectrograms in plots: an SDR waterfall first, scientific data in mind — design

Date: 2026-12-09. Repo: PRISM.

## Why

The user: "I was wondering if we would not also implement some spectrogram plots for SDR like apps
or later for SciQLop", then "we can start with an SDR like but keep the SciQLop or more general
scientific visualisation in mind", "make it fast and smart". PRISM's plot gained graph kinds
(spans, timelines, flame graphs, 2026-12-08/09); a spectrogram is the next kind. It shares the
plot's x axis, zoom, cursor and `PlotGroup`, so a waterfall lines up under a signal panel and a
timeline of events.

## Goals

1. **A grid graph kind in Plot** (`plot.add_grid(...)` or the builder's better name, next to
   `add_series`/`add_spans`): rows over x (time), bins over y (frequency), one value per cell, drawn
   as colours. Works for any 2-D scalar field, not only spectra (scientific use in mind).
2. **One drawing path: resample to the screen.** The kind keeps a cached image the size of the plot
   area. For each pixel it finds the cell(s) under it and colours the reduced value. Cost scales
   with pixels, not with data. The same path handles even and uneven bins, gaps in time, and
   (later) log axes.
3. **Fast where it matters** (user: "make it fast and smart"):
   - only redo what changed: a new row on an even-binned, unzoomed-in-y waterfall scrolls the
     cached image and draws one column (or row) of pixels; zoom, pan, resize or new colour settings
     rebuild it all;
   - reduce before colouring: when many rows or bins fall in one pixel, reduce them first
     (max by default — a short burst must not vanish — or mean), then colour once;
   - no allocation per frame in steady state (buffers reused);
   - perf_lab cases: a live waterfall of 4096 bins at 100 rows/s, and a large fixed grid
     (e.g. 100k rows × 1k bins) zoomed out and zoomed in.
4. **Colour**: colour maps (viridis default, plus magma/inferno-like, grey, and a diverging one),
   a linear or log (dB) value scale, an auto or fixed value range, and a **colour bar** beside the
   plot with its own ticks.
5. **A live data source**: a ring buffer of rows (fixed history length) the app pushes into from
   any thread (`Channel<T>` or the plot's existing cross-thread path), so a waterfall scrolls as
   rows arrive.
6. **Hover**: the tooltip reads time, frequency and value of the cell under the pointer (formatted
   by the app, with sensible defaults).
7. **SDR demo**: `examples/` gets an SDR-like app: a synthetic radio source (noise, a few carriers,
   a frequency sweep, bursts; complex IQ → FFT → dB rows) feeding a waterfall plus a spectrum line
   plot above it, sharing the frequency axis view; a second mode feeds the microphone through
   `audio::Input`. Runs on desktop and in the browser.
8. Docs (a "Spectrogram" section in the Plot page, screenshot from `examples/showcase/`), the
   widget gallery's plot tab, tests, perf_lab.

## Non-goals (this round)

Real SDR hardware (RTL-SDR/SoapySDR: a plugin later), demodulation, log *axes* on the plot
(the design must not block them: the resampler maps pixel → data through the plot mapping, so a
log mapping plugs in), Python bindings, SciQLop integration itself, boards (but nothing
desktop-only in the kind: it must build for the embedded targets).

## Anti-goals

- A frame cost that grows with the data size at full zoom-out.
- A second axis/zoom stack or a widget beside Plot.
- One rectangle per cell.
- Breaking line series, spans, timelines or flame graphs (API and pixels).

## Approaches considered

A. One rectangle per cell: uneven bins for free, but a million rectangles per frame.
B. Keep the data as one image and stretch it: cheapest live update, but only even bins on linear
   axes; SciQLop data would need a second path.
C. **Resample to a screen-sized image** (chosen, user: "yeah", then "make it fast and smart"):
   one path for both uses, cost bounded by pixels; plus the incremental scroll fast path from B
   for the live, even-binned case.

## Design notes

- Data tiers (AGENTS.md adapter pattern), mirroring `PlotSource`/`XYData` and
  `SpanSource`/`SpanData`: a grid source concept (row count, row x (start, or start/end), bin edges
  or centres, value(row, bin)) and plain tiers: an even grid (x0, dx, y0, dy, values), a grid with
  explicit row times and bin edges (uneven, gaps), and the live ring buffer.
- Gaps: a row's time extent is its own (start..end or start..next start up to a max gap), so a
  missing hour shows as empty, not stretched.
- The graph-kind interface (`GraphKind`: fit, draw, hit, describe) returns a `SpanHit` today. A grid
  hit is a cell (row, bin, value). Generalise the hit to something kind-neutral (e.g. the kind
  slot plus an index pair, or a small variant) without breaking the span/timeline/flame API.
- The FFT: the synth rack already has an iterative complex radix-2 FFT
  (`examples/model_synth_rack/dsp/spectrum.hpp`); the SDR demo reuses it (moved to a shared place)
  rather than adding a dependency. The plot itself never needs an FFT.
- Pure logic as free functions tested without a window: pixel → cell lookup (even and uneven,
  gaps), reduction (max/mean) over a pixel's cells, colour maps, value scaling, the incremental
  scroll decision, the ring buffer.
- Non-template code in `src/` (libprism), templates in headers; strong geometry types; no mutable
  inline variables in headers; `simplify:` on deliberate cuts.

## Settled after the builder check (designer's calls, the user can overturn them)

1. **Render layer: no change this round.** The kind hands the backends a new screen-sized
   `ImageCmd` image when its pixels change (images stay immutable; SDL and wgpu re-upload it, the
   board rasterizer draws it, the headless software renderer keeps skipping images). The pixel
   buffers are recycled once the backend lets go of them, so steady state does not allocate. The
   incremental scroll saves the CPU resampling, not the upload. `simplify:` names the upgrade: an
   updatable image with dirty rows (partial texture upload), added only if perf_lab shows the
   upload dominating.
2. **Hits:** the span API stays as it is (`hovered`/`selected` of `SpanHit`, `on_span_click`).
   Internally a kind's hit becomes kind-neutral (a variant of span hit and cell hit); grids get
   their own `hovered_cell` Field and tooltip route.
3. **Draw cache:** each kind owns its cache (type-erased per kind instead of the span-specific
   `KindDrawCache`). A grid source carries a revision counter and a count of rows appended, which
   is what the scroll decision reads.
4. **Colour bar:** drawn in the plot's right margin, ticks from the existing `nice_ticks` (no
   second axis stack). In a `PlotGroup`, panels share the widest right margin as they share the
   left one, so plot areas stay aligned.
5. **Orientation:** the grid supports both: time on x (default, lines up with other time panels —
   the SciQLop case) and the classic SDR waterfall (frequency on x, newest row on top, scrolling
   down). The SDR demo uses the classic one, with the spectrum line plot above sharing the
   frequency x axis (same zoom and pan through a `PlotGroup`).
6. **Upsampling:** a pixel covering part of one cell takes that cell's value (nearest; no
   interpolation — honest for science data). Interpolation is a later option.
7. **FFT:** the synth rack's FFT moves to a header shared by the examples (not public library API
   this round); the SDR demo and the synth rack both use it.

## Left to the builder

Names (`add_grid`/`add_spectrogram`/`add_heatmap`, the source tiers, the colour map type), where
the colour bar lives (in the plot's right margin vs a separate canvas), the exact colour map tables,
how a value range is auto-fitted (percentiles vs min/max), the waterfall direction (time on x by
default for alignment with other panels; a classic top-to-bottom SDR waterfall as an option), the
hover formatters, perf_lab numbers.
