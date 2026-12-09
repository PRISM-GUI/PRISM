#include <prism/prism.hpp>
#include <prism/widgets/plot.hpp>
#include <prism/profile/dump.hpp>
#include "../showcase/showcase_common.hpp"
#include "lab_model.hpp"
#include "headless_lab_backend.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

using namespace prism;

// The perf lab workload: a 1 kHz synthetic telemetry stream ingested through a
// coalescing Shared<double> (intermediate samples are dropped by design), a 1M-point
// ring plot, and a 100k-row table whose visible rows rebind every publish. The stats
// line at the bottom shows what that costs: present FPS, present/build times, dirty
// counts, snapshot bytes, snapshot age.
struct PerfLab {
    core::Shared<double> telemetry{};

    perf_lab::RingBuffer ring;
    perf_lab::LabTable table;
    plot::PlotModel plot;
    core::Field<std::string> stats_line{"warming up"};

    uint64_t tick_count = 0;

    // ~2 Hz stats-window state
    std::chrono::steady_clock::time_point stats_window_at_{};
    uint64_t window_present_count_ = 0;

    PerfLab(size_t rows, size_t points) : ring(points), table(rows) {
        plot.x_label.set("sample");
        plot.y_label.set("value");
        // The series source reads the live ring buffer at record() time — added once,
        // never rebuilt; revision bumps drive re-recording.
        plot.add_series(perf_lab::RingPlotSource{&ring}, plot::SeriesStyle{});
        // Pre-fill the ring to capacity: --points is the number of points the plot
        // RENDERS (the record() stress this lab exists to measure), not a capacity the
        // 1 kHz stream would need ~points/rate seconds to reach. Negative t = history.
        perf_lab::TelemetryGenerator gen;
        for (size_t i = 0; i < points; ++i)
            ring.push(gen.next(-static_cast<double>(points - i) / 1000.0));
    }

    void ingest(double v) {
        ring.push(v);
        table.update_slice((tick_count * 997) % table.row_count(), 1000, v);
        ++tick_count;
        plot.notify();
    }

    // Throttled to ~2 Hz; called from the perpetual AnimationClock callback in setup.
    void update_stats(app::AppContext& ctx, std::chrono::steady_clock::time_point now) {
        if (stats_window_at_ == std::chrono::steady_clock::time_point{}) {
            stats_window_at_ = now;
            return;
        }
        const double dt = std::chrono::duration<double>(now - stats_window_at_).count();
        if (dt < 0.5) return;

        double fps = 0.0, present_ms = 0.0;
        bool have_presents = false;
        if (auto ps = ctx.backend().present_stats(ctx.window().id())) {
            fps = perf_lab::rate_per_second(ps->present_count - window_present_count_, dt);
            window_present_count_ = ps->present_count;
            present_ms = ps->last_present_ms;
            have_presents = true;
        }
        stats_window_at_ = now;

        std::string scene = "no snapshot yet";
        if (auto* entry = ctx.registry().find(ctx.window().id()); entry && entry->current_snap) {
            const auto& s = *entry->current_snap;
            const double age_ms =
                std::chrono::duration<double, std::milli>(now - s.built_at).count();
            scene = fmt::format("build {:.1f}ms · dirty {} · cmds {} · {} · age {:.0f}ms",
                                s.build_time_ms, s.dirty_widget_count, s.draw_command_count,
                                perf_lab::format_bytes(s.approx_bytes), age_ms);
        }
        stats_line.set(have_presents
            ? fmt::format("FPS {:.1f} · present {:.1f}ms · {}", fps, present_ms, scene)
            : fmt::format("FPS — · {}", scene));
    }

    // A representative static frame for the SVG capture path (no live telemetry there).
    void seed_demo_data() {
        perf_lab::TelemetryGenerator gen;
        for (size_t i = 0; i < 2000; ++i)
            ring.push(gen.next(static_cast<double>(i) * 0.01));
        table.update_slice(0, table.row_count(), 0.5);
        stats_line.set("perf lab — static capture");
        plot.notify();
    }

    void view(app::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.hstack([&] {
                vb.table(table);
                vb.canvas(plot);
            });
            // The stats line is a readout: the lab writes it, nobody types into it.
            vb.widget_readonly(stats_line);
        });
    }
};

// Drift-free fixed-rate producer: posts the telemetry value at wall time t into the
// coalescing Shared — the logic thread drains whatever is latest.
static void produce_loop(std::stop_token st, core::Shared<double>& out, double rate_hz) {
    perf_lab::TelemetryGenerator gen;
    const auto t0 = std::chrono::steady_clock::now();
    const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(1.0 / rate_hz));
    for (uint64_t n = 1; !st.stop_requested(); ++n) {
        const double t =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        out.set(gen.next(t));
        std::this_thread::sleep_until(perf_lab::tick_deadline(t0, period, n));
    }
}

// Frame time of a span plot (a trace of `count` spans on 16 lanes), drawn straight to a DrawList:
// the first frame builds the caches, the rest are the steady state at that zoom.
struct SpanFrameTimes {
    double first_ms = 0, median_ms = 0;
};

static SpanFrameTimes time_plot_frames(plot::PlotModel& plot, ui::WidgetNode& node, int frames) {
    using clock = std::chrono::steady_clock;
    const core::Rect bounds{core::Point{core::X{0}, core::Y{0}}, core::Size{core::Width{1000}, core::Height{400}}};
    std::vector<double> ms;
    for (int i = 0; i < frames; ++i) {
        render::DrawList dl;
        const auto t0 = clock::now();
        plot.canvas(dl, bounds, node);
        ms.push_back(std::chrono::duration<double, std::milli>(clock::now() - t0).count());
    }
    std::sort(ms.begin() + 1, ms.end());
    return {ms.front(), ms[ms.size() / 2 + 1]};
}

static void report_span_frames(size_t count) {
    const auto theme = ui::default_theme();
    ui::WidgetNode node;
    node.theme = &theme;
    plot::PlotModel span_plot;
    span_plot.lane_height = 20.f;
    const auto lab_spans = perf_lab::make_lab_spans(count);
    std::vector<plot::Span> spans;
    spans.reserve(lab_spans.size());
    for (const auto& s : lab_spans) spans.push_back({s.start, s.end, s.lane, {}});
    const auto t0 = std::chrono::steady_clock::now();
    span_plot.add_spans(std::move(spans));
    const double add_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    const auto full = time_plot_frames(span_plot, node, 21);
    const double end = lab_spans.back().end;
    span_plot.x_range.set({end / 2, end / 2 + 200.0, false});
    const auto zoomed = time_plot_frames(span_plot, node, 21);
    fmt::print("span plot ({} spans, 16 lanes): add {:.1f} ms\n", count, add_ms);
    fmt::print("  full zoom-out: first frame {:.2f} ms, median {:.2f} ms\n", full.first_ms, full.median_ms);
    fmt::print("  zoomed to 200 time units: first frame {:.2f} ms, median {:.2f} ms\n", zoomed.first_ms, zoomed.median_ms);
}

// One frame of a live grid plot: push `rows_per_frame` rows, drain them, draw straight to a
// DrawList -- all timed, the way a UI thread does it.
static SpanFrameTimes time_live_grid_frames(plot::PlotModel& plot, plot::LiveGrid& grid,
                                            std::vector<float>& row, double& next_x,
                                            ui::WidgetNode& node, int frames, std::size_t rows_per_frame) {
    using clock = std::chrono::steady_clock;
    const core::Rect bounds{core::Point{core::X{0}, core::Y{0}}, core::Size{core::Width{1000}, core::Height{400}}};
    std::vector<double> ms;
    for (int i = 0; i < frames; ++i) {
        const auto t0 = clock::now();
        for (std::size_t r = 0; r < rows_per_frame; ++r) {
            for (std::size_t b = 0; b < row.size(); ++b)
                row[b] = float(1.0 + 0.5 * std::sin(double(b) / 700.0 + next_x * 3.0));
            grid.push(row, next_x);
            next_x += grid.dx();
        }
        grid.drain();
        render::DrawList dl;
        plot.canvas(dl, bounds, node);
        ms.push_back(std::chrono::duration<double, std::milli>(clock::now() - t0).count());
    }
    std::sort(ms.begin() + 1, ms.end());
    return {ms.front(), ms[ms.size() / 2 + 1]};
}

static void report_grid_frames() {
    const auto theme = ui::default_theme();
    ui::WidgetNode node;
    node.theme = &theme;

    // Live: 4096 bins, 100 rows pushed per frame, drained and drawn in the same frame.
    constexpr std::size_t live_bins = 4096, live_history = 1000;
    auto live_grid = std::make_shared<plot::LiveGrid>(live_bins, live_history, 0.01, 0.0, 0.01);
    plot::PlotModel live_plot;
    live_plot.add_grid(live_grid, plot::GridStyle{});
    std::vector<float> row(live_bins);
    double next_x = 0.0;
    const auto live = time_live_grid_frames(live_plot, *live_grid, row, next_x, node, 21, 100);
    fmt::print("live grid (4096 bins, 100 rows per frame):\n");
    fmt::print("  push + drain + draw: first frame {:.2f} ms, median {:.2f} ms\n",
               live.first_ms, live.median_ms);

    // Fixed: 100k rows x 1000 bins (400 MB), drawn zoomed out and zoomed in.
    constexpr std::size_t rows = 100000, bins = 1000;
    plot::EvenGrid grid;
    grid.x0 = 0.0;
    grid.dx = 0.001;
    grid.y0 = 0.0;
    grid.dy = 0.01;
    grid.row_count = rows;
    grid.bin_count = bins;
    grid.values.resize(rows * bins);
    const auto t0 = std::chrono::steady_clock::now();
    for (std::size_t r = 0; r < rows; ++r)
        for (std::size_t b = 0; b < bins; ++b)
            grid.values[r * bins + b] = float(1.0 + 0.5 * std::sin(double(r) / 1000.0 + double(b) / 500.0));
    grid.version = 1;
    plot::PlotModel grid_plot;
    grid_plot.add_grid(std::move(grid), plot::GridStyle{});
    const double build_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    const auto full = time_plot_frames(grid_plot, node, 21);
    grid_plot.x_range.set({49.5, 50.5, false});   // 1% of the 100 time units
    const auto zoomed = time_plot_frames(grid_plot, node, 21);
    fmt::print("even grid (100000 rows x 1000 bins, 400 MB): build {:.1f} ms\n", build_ms);
    fmt::print("  full zoom-out: first frame {:.2f} ms, median {:.2f} ms\n", full.first_ms, full.median_ms);
    fmt::print("  zoomed to 1% of x: first frame {:.2f} ms, median {:.2f} ms\n", zoomed.first_ms, zoomed.median_ms);
}

static constexpr std::string_view kUsage =
    "usage: perf_lab [--rows N] [--points N] [--spans N] [--rate HZ] [--headless SECONDS] [--trace FILE] [capture.svg]";

int main(int argc, char* argv[]) {
    auto cfg = perf_lab::parse_lab_args({argv + 1, argv + argc});
    if (!cfg) {
        fmt::print(stderr, "{}\n", kUsage);
        return 2;
    }
#if !defined(PRISM_PROFILING)
    if (!cfg->trace_path.empty()) {
        fmt::print(stderr, "perf_lab was built without -Dprofiling=enabled\n");
        return 2;
    }
#endif
    // --trace FILE: at exit, dump the global recorder's marks to FILE. dump_to_file is
    // declared only with PRISM_PROFILING, so this one call is the guarded spot (the marks
    // themselves never are).
    auto dump_trace = []([[maybe_unused]] const std::string& path) {
#if defined(PRISM_PROFILING)
        if (path.empty()) return;
        if (auto res = prism::profile::dump_to_file(path); res)
            fmt::print("profile trace written to {}\n", path);
        else
            fmt::print(stderr, "profile trace not written to {}: {}\n", path,
                       res.error().message());
#endif
    };
    PerfLab app(cfg->rows, cfg->points);

    // One-frame SVG capture (examples convention: positional argv[1] is the output path).
    if (!cfg->svg_path.empty()) {
        app.seed_demo_data();
        const int rc = showcase(argc, argv, app, 1280, 800);
        dump_trace(cfg->trace_path);
        return rc;
    }

    if (cfg->headless_seconds > 0) {
        auto lab_backend = std::make_unique<perf_lab::HeadlessLabBackend>(cfg->headless_seconds);
        auto* stats_source = lab_backend.get();
        auto backend = app::Backend{std::move(lab_backend)};
        auto& window = backend.create_window({.title = "perf_lab", .width = 1280, .height = 800});

        std::jthread producer;
        const auto started = std::chrono::steady_clock::now();
        app::model_app(backend, window, app, [&](app::AppContext& ctx) {
            ctx.receive(app.telemetry, [&app](const double& v) { app.ingest(v); });
            // Perpetual tick: a frame per turn even with no sample landing, the same cadence the
            // interactive path measures.
            ctx.clock().add([](ui::AnimationClock::time_point) { return true; });
            producer = std::jthread(produce_loop, std::ref(app.telemetry), cfg->rate_hz);
        });
        producer.request_stop();
        producer.join();

        const auto summary = perf_lab::summarize_build_times(stats_source->build_times());
        const auto last = stats_source->last_stats();
        // Rate against measured wall time: the cv deadline overshoots and startup/teardown
        // adds time, so nominal headless_seconds would flatter the printed /s.
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        fmt::print("perf_lab headless report ({} s, {} rows, {} points, {:.0f} Hz target)\n",
                   cfg->headless_seconds, cfg->rows, cfg->points, cfg->rate_hz);
        fmt::print("publishes: {} ({:.1f}/s, measured {:.1f} s)\n", stats_source->publish_count(),
                   perf_lab::rate_per_second(stats_source->publish_count(), seconds), seconds);
        fmt::print("build_time_ms: min {:.2f} median {:.2f} p95 {:.2f} max {:.2f}\n",
                   summary.min_ms, summary.median_ms, summary.p95_ms, summary.max_ms);
        fmt::print("last frame: dirty {} · cmds {} · {}\n",
                   last.dirty_widgets, last.draw_commands,
                   perf_lab::format_bytes(last.approx_bytes));
        report_span_frames(cfg->spans);
        report_grid_frames();
        dump_trace(cfg->trace_path);
        return 0;
    }

    std::jthread producer;
    app::run(app, {.title = "PRISM Perf Lab", .width = 1280, .height = 800}, [&](app::AppContext& ctx) {
        ctx.receive(app.telemetry, [&app](const double& v) { app.ingest(v); });
        ctx.clock().add([&app, &ctx](ui::AnimationClock::time_point now) {
            app.update_stats(ctx, now);
            return true; // perpetual: the stats window needs a tick even when no sample lands
        });
        producer = std::jthread(produce_loop, std::ref(app.telemetry), cfg->rate_hz);
    });
    dump_trace(cfg->trace_path);
    return 0;
}
