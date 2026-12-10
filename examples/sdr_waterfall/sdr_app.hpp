#pragma once

// The app behind the SDR waterfall demo: its controls, the two panels, the live grid and the
// producer thread. It lives in a header (not main.cpp) so tests/test_sdr_waterfall.cpp can
// construct it headless and drive the wiring.

#include <prism/prism.hpp>
#include <prism/audio/input.hpp>
#include <prism/widgets/plot.hpp>
#include <fmt/format.h>

#include <atomic>
#include <chrono>
#include <complex>
#include <string>
#include <thread>
#include <vector>

#include "radio_source.hpp"

namespace prism_examples::sdr {

using namespace prism;

enum class Source { Radio, Microphone };

inline std::string format_hz(double hz) {
    const double a = std::abs(hz);
    if (a >= 1e6) return fmt::format("{:.2f} MHz", hz / 1e6);
    if (a >= 1e3) return fmt::format("{:.0f} kHz", hz / 1e3);
    return fmt::format("{:.0f} Hz", hz);
}

inline std::vector<double> to_doubles(const std::vector<float>& in) { return {in.begin(), in.end()}; }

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

    // The waterfall the producer pushes rows into. The app, the panel and (while it runs) the
    // producer thread each hold a shared_ptr to it; the thread is declared last, so it stops
    // and drops its reference before the grid member is released.
    std::shared_ptr<plot::LiveGrid> grid;

    plot::PlotGroup group;
    plot::PlotPanel* spectrum_panel;
    plot::PlotPanel* waterfall_panel;
    std::size_t grid_slot{};

    // The control callbacks, held by the app (a constructor local died with the constructor
    // and took the callbacks with it). Declared after the fields it watches and before the
    // producer, so on destruction the thread stops first and the fields outlive the wiring.
    core::Wiring wire;

    // Declared last so it is stopped and joined before the wiring, grid and plot die.
    std::jthread producer{};

    SdrApp() :
        spectrum_panel(&group.add_plot("Level (dB)")),
        waterfall_panel(&group.add_plot())
    {
        group.x_tick_format = format_hz;
        wire.on(source, [this](const auto&) { stop_producer(); rebuild_grid(); start_producer(); });
        wire.on(cmap, [this](const auto&) { apply_style(); });
        wire.on(reduce, [this](const auto&) { apply_style(); });
        wire.on(db_min, [this](const auto&) { apply_style(); });
        wire.on(db_max, [this](const auto&) { apply_style(); });
        wire.on(pause, [this](const auto&) { paused = pause.get().checked; });
        rebuild_grid();
        apply_style();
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

    // Stop the running producer, if any: request the stop, then join, so the thread is gone
    // (and its reference to the grid dropped) before a grid swap or destruction proceeds.
    void stop_producer()
    {
        if (producer.joinable()) {
            producer.request_stop();
            producer.join();
        }
    }

    // Start a producer matching the current source, stopping any running one first. The thread
    // keeps its own shared_ptr to the grid, so the grid cannot be freed under it. Called from
    // the UI thread (and tests) only.
    void start_producer()
    {
        stop_producer();
        const bool mic = source.get().value == Source::Microphone;
        auto g = grid;
        producer = std::jthread([this, g, mic](std::stop_token st) {
            if (mic) run_mic(g, st);
            else run_radio(g, st);
        });
    }

    void run_radio(std::shared_ptr<plot::LiveGrid> g, std::stop_token st)
    {
        sdr::RadioSource radio;
        std::vector<std::complex<float>> block(kRadioBins);
        std::vector<float> row(kRadioBins);
        std::vector<double> xs(kRadioBins);
        for (std::size_t k = 0; k < kRadioBins; ++k) xs[k] = -kRadioRate / 2 + k * kRadioRate / kRadioBins;
        const auto t0 = std::chrono::steady_clock::now();
        while (!st.stop_requested()) {
            // A real SDR receives 2.4 MS/s continuously and turns one window into a row, dropping
            // the rest. Catch the source up to wall time so its signal runs at real time; then one
            // block is exactly the window that arrived since the last row.
            const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            radio.skip_to(t);
            radio.next_block(block);
            sdr::spectrum_row(block, row);
            if (!paused) {
                g->push(row, t);
                latest.set({xs, to_doubles(row)});
            }
            // ~60 rows/s; while paused the radio keeps running (it tracks wall time) but the rows
            // are discarded.
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    void run_mic(std::shared_ptr<plot::LiveGrid> g, std::stop_token st)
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
        for (std::size_t i = 0; i < kHistory; ++i) {
            const double t = double(i) / 60.0;   // the live producer's ~60 rows/s, in real time
            radio.skip_to(t);
            radio.next_block(block);
            sdr::spectrum_row(block, row);
            grid->push(row, t);
            grid->drain();   // the push queue holds fewer rows than the history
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

} // namespace prism_examples::sdr
