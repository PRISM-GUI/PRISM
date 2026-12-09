#include "showcase_common.hpp"
#include <prism/widgets/plot.hpp>

#include <cmath>
#include <vector>

using namespace prism;

// A spectrogram (time on x) of a synthetic chirp sweeping over a steady line and noise, with a
// line panel of the signal's total power over time below it.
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

int main(int argc, char* argv[]) {
    SpectrogramShowcase model;
    return showcase(argc, argv, model, 600, 400);
}
