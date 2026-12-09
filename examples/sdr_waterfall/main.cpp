// SDR-like waterfall demo: a live spectrum line over a live waterfall grid, the two panels
// sharing the frequency axis. The source is either a deterministic synthetic radio
// (radio_source.hpp) or the machine's microphone; the spectrum math itself is pure and
// unit-tested in tests/test_sdr_waterfall.cpp.

#include <prism/prism.hpp>
#include "../showcase/showcase_common.hpp"
#include "sdr_app.hpp"

using namespace prism;
using namespace prism_examples;

int main(int argc, char** argv)
{
    sdr::SdrApp app;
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
                        ctx.receive(app.latest, [&app](const sdr::SpectrumRow& r) {
                            app.spectrum_panel->clear_series();
                            app.spectrum_panel->add_series(plot::XYData{r.xs, r.ys},
                                                           {plot::default_series_colors(ui::default_theme())[0], 2.f});
                            app.spectrum_panel->notify();
                        });
                        app.start_producer();
                    });
}
