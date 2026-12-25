// Plot: a live chart (drag to pan, wheel to zoom, right-click to fit) driven by sliders, and a
// canvas -- the escape hatch where an app draws its own thing -- redrawn when its inputs change.
#pragma once

#include "../sdr_waterfall/radio_source.hpp"
#include <prism/prism.hpp>
#include <prism/widgets/image_view.hpp>
#include <prism/widgets/plot.hpp>

#include <complex>
#include <memory>
#include <vector>

namespace gallery {

struct PlotTab {
    prism::core::Field<prism::ui::Label<>> title{{.value = "Plot and canvas", .heading = true}};
    prism::core::Field<prism::ui::Slider<>> frequency{{.value = 2.0, .min = 0.1, .max = 10.0, .step = 0.1, .label = "Frequency", .unit = "Hz"}};
    prism::core::Field<prism::ui::Slider<>> amplitude{{.value = 1.0, .min = 0.1, .max = 5.0, .step = 0.1, .label = "Amplitude"}};
    prism::core::Field<prism::ui::Checkbox> show_cos{{.checked = true, .label = "Show cosine"}};
    prism::core::Field<prism::ui::SpinBox<int>> ratio{{.value = 3, .min = 1, .max = 9, .step = 1}};
    prism::plot::PlotModel plot;
    // A telemetry signal over the phases that produced it: the panels share the time axis.
    prism::plot::PlotGroup run_group;
    prism::plot::PlotPanel* signal_panel = &run_group.add_plot("level");
    prism::plot::PlotPanel* phase_panel = &run_group.add_plot();
    // Where a program spent its time, from folded stacks: click a frame to zoom, right click to reset.
    prism::plot::PlotModel flame;
    // Compile time per file, one bar a row (the wheel scrolls), and how many files take how long.
    prism::plot::PlotModel file_times;
    prism::plot::PlotModel time_spread;
    // The wheel zooms it, a drag moves it, a double click fits it again.
    prism::widgets::ImageView closeup;
    // A live waterfall of the synthetic radio: one spectrum row per 1/30 s, pushed into a
    // LiveGrid the plot drains on the UI clock.
    prism::core::Field<prism::ui::Label<>> waterfall_title{{.value = "Live waterfall -- one spectrum row per 1/30 s "
                                                                     "from a synthetic radio",
                                                            .wrap = true}};
    prism::plot::PlotModel waterfall;
    prism::core::Wiring wire;

    PlotTab();
    // The canvas: a Lissajous figure with the spin box's frequency ratio.
    void canvas(prism::render::DrawList& dl, prism::core::Rect bounds, const prism::ui::WidgetNode& node);
    void view(prism::app::ViewBuilder& vb);   // plot_tab.cpp
    void attach(prism::app::AppContext& ctx);
    void set_shown(bool shown);   // the gallery calls it when the tab shows or hides

private:
    void update();
    void seed_waterfall_row(double x);
    void ensure_clock();
    bool waterfall_tick(prism::ui::AnimationClock::time_point now);
    std::shared_ptr<prism::plot::LiveGrid> grid_;
    prism_examples::sdr::RadioSource radio_;
    std::vector<std::complex<float>> iq_;
    std::vector<float> row_;
    prism::ui::AnimationClock* clock_ = nullptr;
    prism::ui::AnimationClock::time_point start_{};
    std::uint64_t clock_id_ = 0;
    bool clock_running_ = false;
    double next_x_ = 0.0;
};

} // namespace gallery
