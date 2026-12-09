#include "showcase_common.hpp"
#include <prism/widgets/plot.hpp>

using namespace prism;

struct FlameShowcase {
    plot::PlotModel plot;

    FlameShowcase() {
        constexpr std::string_view folded =
            "main;parse;lex 30\n"
            "main;parse;build 20\n"
            "main;render;layout 25\n"
            "main;render;paint;raster 40\n"
            "main;render;paint;text 15\n"
            "main;io 10\n";
        plot.lane_order = plot::LaneOrder::BottomUp;
        plot.add_flame_graph(plot::flame::layout(plot::flame::parse_folded(folded)));
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};

int main(int argc, char* argv[]) {
    FlameShowcase model;
    return showcase(argc, argv, model, 600, 170);
}
