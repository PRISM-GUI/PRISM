#include "showcase_common.hpp"
#include <prism/widgets/plot.hpp>

using namespace prism;

struct TimelineShowcase {
    plot::PlotModel plot;

    TimelineShowcase() {
        const std::vector<plot::timeline::Track> tracks{
            {"main", {{0.0, 9.2, "frame"}, {0.5, 2.0, "input"}, {2.0, 6.5, "update"},
                      {2.5, 4.0, "physics"}, {4.0, 6.0, "ai"}, {6.5, 8.5, "draw"}}},
            {"worker", {{1.0, 3.5, "decode"}, {4.0, 8.0, "upload"}, {5.0, 7.0, "compress"}}},
            {"disk", {{2.0, 2.8, "read"}, {6.0, 8.8, "write"}}},
        };
        plot.add_timeline(plot::timeline::build(tracks));
        plot.x_tick_format = [](double t) { return std::to_string(static_cast<int>(t)) + " ms"; };
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};

int main(int argc, char* argv[]) {
    TimelineShowcase model;
    return showcase(argc, argv, model, 600, 200);
}
