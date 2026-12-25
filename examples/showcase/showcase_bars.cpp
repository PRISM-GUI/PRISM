#include "showcase_common.hpp"
#include <prism/widgets/plot.hpp>
#include <fmt/format.h>

using namespace prism;

struct BarsShowcase {
    plot::PlotModel plot;

    BarsShowcase() {
        const std::vector<std::string> files{
            "src/app/widget_tree.cpp", "src/widgets/plot.cpp", "src/text/editor.cpp",
            "src/app/node_board.cpp",  "src/ui/theme.cpp",     "src/core/connection.cpp"};
        const std::vector<double> seconds{31.2, 24.8, 19.5, 17.1, 4.2, 1.6};
        plot.add_bars(plot::named_bars(files, seconds),
                      {.value_format = [](double s) { return fmt::format("{:.1f} s", s); }});
        plot.y_label.set("Compile time (s)");
    }

    void view(app::ViewBuilder& vb) {
        vb.canvas(plot);
    }
};

int main(int argc, char* argv[]) {
    BarsShowcase model;
    return showcase(argc, argv, model, 600, 340);
}
