#include "plot_tab.hpp"
#include "gallery_icons.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <format>
#include <numbers>
#include <string_view>
#include <utility>
#include <vector>

namespace gallery {

namespace {

constexpr std::string_view folded_stacks =
    "main;load;read 40\nmain;load;decode 55\nmain;simulate;solve 120\nmain;simulate;solve;factor 70\n"
    "main;simulate;assemble 45\nmain;render;shade 60\nmain;render;blit 25\nmain;idle 10\n";

constexpr std::size_t waterfall_bins = 256, waterfall_history = 300;
constexpr double waterfall_row_dt = 1.0 / 30.0;   // a row every 1/30 s
constexpr double sample_rate = 2.4e6;

std::vector<prism::plot::timeline::Track> run_tracks() {
    return {{"phase", {{0, 20, "run"}, {0, 4, "warm up"}, {4, 16, "steady"}, {16, 20, "cool down"}}},
            {"events", {{3, 4, "spike"}, {9, 11, "retry"}, {13, 14, "alarm"}, {17, 19, "flush"}}}};
}

struct CompileTimes {
    std::vector<std::string> files;
    std::vector<double> seconds;
};

// Made up, slowest first.
CompileTimes compile_times() {
    constexpr int n = 60;
    CompileTimes out;
    for (int i = 0; i < n; ++i) {
        out.files.push_back(std::format("src/{}/part_{:02}.cpp", i % 3 == 0 ? "widgets" : i % 3 == 1 ? "app" : "text", i));
        out.seconds.push_back(1.0 + 38.0 * std::exp(-i / 14.0));
    }
    return out;
}

void fill_bars(prism::plot::PlotModel& rows, prism::plot::PlotModel& spread) {
    auto times = compile_times();
    const auto seconds = [](double s) { return std::format("{:.1f} s", s); };
    spread.add_bars(prism::plot::histogram(times.seconds), {.edge_format = seconds});
    spread.x_label.set("Compile time (s)");
    spread.y_label.set("Files");
    rows.add_bar_rows(prism::plot::named_bars(std::move(times.files), times.seconds), {.value_format = seconds});
}

void fill_signal(prism::plot::PlotPanel& panel) {
    constexpr int n = 400;
    std::vector<double> xs(n), ys(n);
    for (int i = 0; i < n; ++i) {
        xs[i] = 20.0 * i / (n - 1);
        const double ramp = std::min(xs[i] / 4.0, 1.0) * std::min((20.0 - xs[i]) / 4.0, 1.0);
        ys[i] = ramp * (1.0 + 0.2 * std::sin(xs[i] * 3.0)) + (std::fabs(xs[i] - 3.5) < 0.5 ? 0.8 : 0.0);
    }
    auto colors = prism::plot::default_series_colors(prism::ui::default_theme());
    panel.add_series(prism::plot::XYData{std::move(xs), std::move(ys)}, prism::plot::SeriesStyle{colors[0], 2.f});
}

} // namespace

void PlotTab::seed_waterfall_row(double x) {
    radio_.skip_to(x);   // a row is one window of a stream that runs in real time
    radio_.next_block(iq_);
    prism_examples::sdr::spectrum_row(iq_, row_);
    grid_->push(row_, x);
}

PlotTab::PlotTab() {
    grid_ = std::make_shared<prism::plot::LiveGrid>(waterfall_bins, waterfall_history, waterfall_row_dt,
                                                    -sample_rate / 2, sample_rate / waterfall_bins);
    iq_.resize(waterfall_bins);
    row_.resize(waterfall_bins);
    for (std::size_t i = 0; i < waterfall_history; ++i) {
        seed_waterfall_row(double(i) * waterfall_row_dt);
        grid_->drain();   // the push queue holds fewer rows than the history
    }
    next_x_ = waterfall_history * waterfall_row_dt;
    prism::plot::GridStyle style;
    style.orientation = prism::plot::GridOrientation::FrequencyX;   // a waterfall: newest row on top
    style.scale.kind = prism::plot::ValueScale::Log;
    style.scale.already_db = true;   // spectrum_row already prints dB
    style.scale.range = {-100.f, 0.f};
    waterfall.add_grid(grid_, style);
    waterfall.x_label.set("Frequency");
    waterfall.y_label.set("Time (s)");
    waterfall.x_tick_format = [](double f) { return std::format("{:.2f} MHz", f / 1e6); };
    fill_signal(*signal_panel);
    phase_panel->add_timeline(prism::plot::timeline::build(run_tracks()));
    run_group.x_label.set("Time (s)");
    flame.lane_order = prism::plot::LaneOrder::BottomUp;
    flame.add_flame_graph(prism::plot::flame::layout(prism::plot::flame::parse_folded(folded_stacks)));
    fill_bars(file_times, time_spread);
    plot.x_label.set("Time (rad)");
    plot.y_label.set("Amplitude");
    auto refresh = [this](const auto&) { update(); };
    wire.on(frequency, refresh);
    wire.on(amplitude, refresh);
    wire.on(show_cos, refresh);
    wire.on(pages, [this](const auto&) { run_clock_if_seen(); });
    update();
    closeup.show(picture_of("landscape.svg", 960));
}

void PlotTab::canvas(prism::render::DrawList& dl, prism::core::Rect bounds, const prism::ui::WidgetNode& node) {
    using namespace prism::core;
    const auto& t = *node.theme;
    dl.rounded_rect(bounds, t.surface, 6.f);
    float cx = bounds.extent.w.raw() / 2, cy = bounds.extent.h.raw() / 2;
    float r = 0.42f * std::min(bounds.extent.w.raw(), bounds.extent.h.raw());
    std::vector<Point> pts;
    for (int i = 0; i <= 600; ++i) {
        double s = 2 * std::numbers::pi * i / 600;
        pts.push_back({X{cx + r * static_cast<float>(std::sin(value(ratio) * s + 0.5))},
                       Y{cy + r * static_cast<float>(std::sin(2 * s))}});
    }
    dl.polyline(pts, t.accent, 2.f);
}

void PlotTab::attach(prism::app::AppContext& ctx) {
    clock_ = &ctx.clock();
    start_ = prism::ui::AnimationClock::clock::now();
}

// The waterfall has work every tick, so the clock never removes it on its own: it is added when
// the waterfall comes in sight and removed when it goes.
void PlotTab::set_shown(bool shown) {
    shown_ = shown;
    run_clock_if_seen();
}

void PlotTab::run_clock_if_seen() {
    if (shown_ && pages.get().selected == waterfall_page) {
        ensure_clock();
    } else if (clock_running_) {
        clock_->remove(clock_id_);
        clock_running_ = false;
    }
}

void PlotTab::ensure_clock() {
    if (!clock_ || clock_running_) return;
    clock_running_ = true;
    clock_id_ = clock_->add([this](prism::ui::AnimationClock::time_point now) { return waterfall_tick(now); });
}

bool PlotTab::waterfall_tick(prism::ui::AnimationClock::time_point now) {
    const double t = std::chrono::duration<double>(now - start_).count();
    const double target = waterfall_history * waterfall_row_dt + t;
    while (next_x_ < target) {
        if (target - next_x_ > 1.0) next_x_ = target - waterfall_row_dt;   // fell behind: skip rows
        seed_waterfall_row(next_x_);
        next_x_ += waterfall_row_dt;
    }
    if (grid_->drain() != 0) waterfall.notify();
    return true;
}

void PlotTab::view(prism::app::ViewBuilder& vb) {
    using Page = prism::app::ViewBuilder;
    vb.tabs(pages, [&] {
        vb.tab("Curves", "Drag to pan, the wheel zooms, right-click to fit", [this](Page& p) { curves(p); });
        vb.tab("Shared time axis", "Two plots that pan and zoom together", [this](Page& p) { run_group.view(p); });
        vb.tab("Flame graph", "Where a program spent its time: click a frame to zoom, right-click to reset",
               [this](Page& p) { p.canvas(flame); });
        vb.tab("Bars", "Compile times: one bar a file, and how many files take how long", [this](Page& p) {
            p.hstack([&] {
                p.canvas(file_times);
                p.handle();
                p.canvas(time_spread);
            });
        });
        vb.tab("Waterfall", "A live spectrum: 30 rows a second from a synthetic radio", [this](Page& p) { p.canvas(waterfall); });
        vb.tab("Canvas and picture", "What you draw yourself, and a picture to look at closely", [this](Page& p) { drawing(p); });
    });
}

void PlotTab::curves(prism::app::ViewBuilder& vb) {
    vb.hstack([&] {
        vb.widget(frequency);
        vb.gap(16.f);
        vb.widget(amplitude);
        vb.gap(16.f);
        vb.widget(show_cos);
    });
    vb.canvas(plot);
}

void PlotTab::drawing(prism::app::ViewBuilder& vb) {
    vb.hstack([&] {
        vb.vstack([&] {
            vb.hstack([&] {
                vb.widget(ratio_label);
                vb.widget(ratio).tooltip("The canvas reads this field, and is drawn again when it changes");
                vb.spacer();
            });
            vb.canvas(*this).depends_on(ratio);
        });
        vb.handle();
        vb.canvas(closeup);
    });
}

void PlotTab::update() {
    constexpr int n = 500;
    double f = value(frequency), a = value(amplitude);
    std::vector<double> xs(n), sin_ys(n), cos_ys(n);
    for (int i = 0; i < n; ++i) {
        xs[i] = static_cast<double>(i) / (n - 1) * 4.0 * std::numbers::pi;
        sin_ys[i] = a * std::sin(f * xs[i]);
        cos_ys[i] = a * std::cos(f * xs[i]);
    }
    auto colors = prism::plot::default_series_colors(prism::ui::default_theme());
    plot.clear_series();
    plot.add_series(prism::plot::XYData{xs, sin_ys}, prism::plot::SeriesStyle{.color = colors[0], .name = "sine"});
    if (value(show_cos))
        plot.add_series(prism::plot::XYData{std::move(xs), std::move(cos_ys)}, prism::plot::SeriesStyle{.color = colors[2], .name = "cosine"});
    plot.notify();
}

} // namespace gallery
