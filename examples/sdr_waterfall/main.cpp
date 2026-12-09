// SDR-like waterfall demo: a live spectrum line over a live waterfall grid, the two panels
// sharing the frequency axis. The source is either a deterministic synthetic radio
// (radio_source.hpp) or the machine's microphone; the spectrum math itself is pure and
// unit-tested in tests/test_sdr_waterfall.cpp.

#include <prism/prism.hpp>
#include <prism/audio/input.hpp>
#include <prism/widgets/plot.hpp>
#include "../showcase/showcase_common.hpp"
#include "radio_source.hpp"

#include <atomic>
#include <chrono>
#include <complex>
#include <thread>
#include <vector>

using namespace prism;
using namespace prism_examples;

namespace {

enum class Source { Radio, Microphone };

std::string format_hz(double hz) {
    const double a = std::abs(hz);
    if (a >= 1e6) return fmt::format("{:.2f} MHz", hz / 1e6);
    if (a >= 1e3) return fmt::format("{:.0f} kHz", hz / 1e3);
    return fmt::format("{:.0f} Hz", hz);
}

std::vector<double> to_doubles(const std::vector<float>& in) { return {in.begin(), in.end()}; }

// The latest spectrum row, handed to the logic thread through core::Shared (coalescing:
// the line panel only ever needs the newest row, not a history of them).
struct SpectrumRow {
    std::vector<double> xs;
    std::vector<double> ys;
};

constexpr double kRadioRate = 2.4e6;  // synthetic radio sample rate
constexpr std::size_t kRadioBins = 1024;
constexpr double kMicRate = 48000.0;
constexpr std::size_t kMicSamples = 4096;  // -> kMicSamples/2 single-sided bins
constexpr std::size_t kHistory = 600;      // waterfall rows kept

} // namespace

struct SdrApp {
    core::Field<ui::Dropdown<Source>> source{{Source::Radio, {"Radio", "Microphone"}}};
    core::Field<ui::Dropdown<plot::ColorMap>>
        cmap{{plot::ColorMap::Viridis, {"Viridis", "Magma", "Inferno", "Grey", "Diverging"}}};
    core::Field<ui::Dropdown<plot::Reduce>> reduce{{plot::Reduce::Max, {"Max", "Mean"}}};
    core::Field<ui::Slider<double>> db_min{{-120.0, -200.0, 0.0, 1.0, "dB min", "dB"}};
    core::Field<ui::Slider<double>> db_max{{-20.0, -200.0, 0.0, 1.0, "dB max", "dB"}};
    core::Field<ui::Checkbox> pause{{false, "Pause"}};

    core::Shared<SpectrumRow> latest{};
    std::atomic<bool> paused{false};

    // The waterfall the producer pushes rows into; the plot holds its own reference to the
    // same grid, so the grid object outlives both until the panel is destroyed.
    std::shared_ptr<plot::LiveGrid> grid;

    plot::PlotGroup group;
    plot::PlotPanel* spectrum_panel;
    plot::PlotPanel* waterfall_panel;
    std::size_t grid_slot{};

    // Declared last so it is joined (and hence stopped) before the grid and the plot die.
    std::jthread producer{};

    SdrApp() :
        spectrum_panel(&group.add_plot("Level (dB)")),
        waterfall_panel(&group.add_plot())
    {
        group.x_tick_format = format_hz;
        core::Wiring wire;
        wire.on(source, [this](const auto&) { rebuild_grid(); start_producer(); });
        wire.on(cmap, [this](const auto&) { apply_style(); });
        wire.on(reduce, [this](const auto&) { apply_style(); });
        wire.on(db_min, [this](const auto&) { apply_style(); });
        wire.on(db_max, [this](const auto&) { apply_style(); });
        wire.on(pause, [this](const auto&) { paused = pause.get().checked; });
        rebuild_grid();
        apply_style();
    }

    ~SdrApp()
    {
        // The jthread member already joined itself (stop token + join in its destructor),
        // so by the time the grid reference is released no producer is pushing into it.
    }

    void view(app::ViewBuilder& vb)
    {
        vb.vstack([&] {
            vb.hstack([&] {
                vb.widget(source);
                vb.widget(cmap);
                vb.widget(reduce);
                vb.widget(db_min);
                vb.widget(db_max);
                vb.widget(pause);
            });
            group.view(vb);
        });
    }

    void rebuild_grid()
    {
        const bool mic = source.get().value == Source::Microphone;
        const double rate = mic ? kMicRate : kRadioRate;
        const std::size_t bins = mic ? kMicSamples / 2 : kRadioBins;
        const double x0 = mic ? 0.0 : -rate / 2;
        const double x1 = rate / 2;
        const double dx = mic ? double(kMicSamples) / kMicRate : 1.0 / 60.0;
        grid = std::make_shared<plot::LiveGrid>(bins, kHistory, dx, x0, (x1 - x0) / double(bins));
        waterfall_panel->clear_spans();
        grid_slot = waterfall_panel->add_grid(grid, style());
        // The group's shared x range is fixed (no auto-fit padding from the line panel).
        group.x_range.set({x0, x1, false});
    }

    std::pair<float, float> db_range() const
    {
        const double lo = std::min(db_min.get().value, db_max.get().value);
        double hi = std::max(db_min.get().value, db_max.get().value);
        if (hi - lo < 1.0) hi = lo + 1.0;
        return {static_cast<float>(lo), static_cast<float>(hi)};
    }

    plot::GridStyle style() const
    {
        plot::GridStyle st;
        st.map = cmap.get().value;
        st.reduce = reduce.get().value;
        st.orientation = plot::GridOrientation::FrequencyX;
        st.scale.already_db = true;
        st.scale.range = db_range();
        return st;
    }

    void apply_style()
    {
        waterfall_panel->set_grid_style(grid_slot, style());
        const auto [lo, hi] = db_range();
        spectrum_panel->y_range.set({lo, hi, false});
    }

    // Join any running producer, then start one matching the current source. Called from the
    // UI thread only, so the grid pointer handed to the thread is stable for its lifetime.
    void start_producer()
    {
        if (producer.joinable()) producer.join();
        const bool mic = source.get().value == Source::Microphone;
        auto* g = grid.get();
        producer = std::jthread([this, g, mic](std::stop_token st) {
            if (mic) run_mic(g, st);
            else run_radio(g, st);
        });
    }

    void run_radio(plot::LiveGrid* g, std::stop_token st)
    {
        sdr::RadioSource radio;
        std::vector<std::complex<float>> block(kRadioBins);
        std::vector<float> row(kRadioBins);
        std::vector<double> xs(kRadioBins);
        for (std::size_t k = 0; k < kRadioBins; ++k) xs[k] = -kRadioRate / 2 + k * kRadioRate / kRadioBins;
        const auto t0 = std::chrono::steady_clock::now();
        while (!st.stop_requested()) {
            radio.next_block(block);
            sdr::spectrum_row(block, row);
            if (!paused) {
                const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                g->push(row, t);
                latest.set({xs, to_doubles(row)});
            }
            // ~60 rows/s; while paused the radio keeps running but the rows are discarded.
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    void run_mic(plot::LiveGrid* g, std::stop_token st)
    {
        audio::Input input(audio::Format{.sample_rate = 48000, .channels = 1, .block_frames = 1024});
        std::vector<double> xs(kMicSamples / 2);
        for (std::size_t k = 0; k < kMicSamples / 2; ++k) xs[k] = k * kMicRate / kMicSamples;
        std::vector<float> row(kMicSamples / 2);
        std::vector<float> acc;
        acc.reserve(kMicSamples);
        std::vector<float> buf(1024);
        const auto t0 = std::chrono::steady_clock::now();
        while (!st.stop_requested()) {
            if (!input.ok()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            const std::size_t n = input.read(buf);
            if (n == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            acc.insert(acc.end(), buf.begin(), buf.begin() + std::ptrdiff_t(n));
            if (acc.size() > kMicSamples) acc.erase(acc.begin(), acc.begin() + std::ptrdiff_t(acc.size() - kMicSamples));
            if (acc.size() == kMicSamples) {
                sdr::mic_spectrum_row(acc, row);
                if (!paused) {
                    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    g->push(row, t);
                    latest.set({xs, to_doubles(row)});
                }
                acc.clear();
            }
        }
    }

    // Headless showcase path: no threads, a synchronous burst of rows so the capture shows
    // a full waterfall and the latest spectrum line.
    void seed_demo_data()
    {
        sdr::RadioSource radio;
        std::vector<std::complex<float>> block(kRadioBins);
        std::vector<float> row(kRadioBins);
        for (int i = 0; i < 120; ++i) {
            radio.next_block(block);
            sdr::spectrum_row(block, row);
            grid->push(row, i / 60.0);
            grid->drain();
        }
        std::vector<double> xs(kRadioBins);
        for (std::size_t k = 0; k < kRadioBins; ++k) xs[k] = -kRadioRate / 2 + k * kRadioRate / kRadioBins;
        latest.set({xs, to_doubles(row)});
        // The capture runs no logic-thread ticks, so draw the line panel directly.
        spectrum_panel->clear_series();
        spectrum_panel->add_series(plot::XYData{xs, to_doubles(row)},
                                    {plot::default_series_colors(ui::default_theme())[0], 2.f});
        spectrum_panel->notify();
    }
};

int main(int argc, char** argv)
{
    SdrApp app;
    if (argc >= 2) {
        app.seed_demo_data();
        return showcase(argc, argv, app, 1280, 800);
    }
    return app::run(app,
                    {.title = "SDR Waterfall", .width = 1280, .height = 800, .organization = "prism", .name = "sdr_waterfall"},
                    [&app](app::AppContext& ctx) {
                        // UI thread: drain the waterfall each frame, repaint when rows landed.
                        ctx.clock().add([&app](ui::AnimationClock::time_point) {
                            if (app.grid && app.grid->drain() > 0) app.waterfall_panel->notify();
                            return true;
                        });
                        // The latest spectrum row arrives on the logic thread (coalesced).
                        ctx.receive(app.latest, [&app](const SpectrumRow& r) {
                            app.spectrum_panel->clear_series();
                            app.spectrum_panel->add_series(plot::XYData{r.xs, r.ys},
                                                           {plot::default_series_colors(ui::default_theme())[0], 2.f});
                            app.spectrum_panel->notify();
                        });
                        app.start_producer();
                    });
}
