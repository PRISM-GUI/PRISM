#include "showcase_common.hpp"
#include "class_diagram.hpp"

#include <cstring>

using namespace prism;

// The second argument ("dark" or "light") picks the palette.
struct ClassDiagram {
    nodes::Diagram diagram;
    ClassDiagram() { fill_class_diagram(diagram); }
    void view(app::ViewBuilder& vb) { vb.diagram(diagram); }
};

int main(int argc, char* argv[]) {
    ClassDiagram model;
    const bool light = argc > 2 && std::strcmp(argv[2], "light") == 0;
    return showcase_settled(argc, argv, model, 900, 760, light ? ui::modern_light_theme() : ui::modern_dark_theme());
}
