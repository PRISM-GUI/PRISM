#pragma once

#include <prism/nodes/diagram.hpp>

// The class diagram of a small drawing editor, top to bottom, as a design an agent might write:
// the showcase page and the widget gallery draw the same one.
inline void fill_class_diagram(prism::nodes::Diagram& diagram) {
    namespace nodes = prism::nodes;
    using nodes::LinkHead;
    using nodes::LinkStyle;
    diagram.set_direction(nodes::TidyDirection::top_to_bottom);
    const auto editor = diagram.add_group("Editor core");
    const auto model = diagram.add_group("Model", editor);   // groups nest: Model and Rendering frame inside Editor core
    const auto render = diagram.add_group("Rendering", editor);
    const auto storage = diagram.add_group("Persistence and caching adapters", editor);

    const auto circle = diagram.add({.title = "Circle", .family = "math", .lines = {"- radius: float"}, .group = model});
    const auto rect = diagram.add({.title = "Rect", .family = "math", .lines = {"- size: Size"}, .group = model});
    const auto shape = diagram.add({.title = "Shape", .subtitle = "abstract", .family = "source",
                                    .lines = {"+ bounds(): Rect", "+ accept(Renderer&)"}, .group = model});
    const auto document = diagram.add({.title = "Document", .family = "source",
                                       .lines = {"- shapes: vector", "+ save()"}, .group = model});

    const auto renderer = diagram.add({.title = "Renderer", .family = "display",
                                       .lines = {"+ visit(Shape&)"}, .group = render});
    const auto legacy = diagram.add({.title = "GdiCanvas", .subtitle = "deprecated", .family = "display",
                                     .emphasis = nodes::Emphasis::muted, .group = render});
    const auto canvas = diagram.add({.title = "Canvas", .family = "display", .lines = {"+ line(), fill()"}, .group = render});

    const auto store = diagram.add({.title = "Store", .family = "source", .lines = {"+ write(bytes)"}, .group = storage});
    const auto exporter = diagram.add({.title = "SvgExporter", .subtitle = "fails on gradients", .family = "display",
                                       .emphasis = nodes::Emphasis::flagged});

    diagram.connect(circle, shape, {.head = LinkHead::triangle});
    diagram.connect(rect, shape, {.head = LinkHead::triangle});
    diagram.connect(document, shape, {.label = "shapes 1..*"});
    diagram.connect(shape, renderer, {.label = "accept()"});
    diagram.connect(renderer, canvas, {.label = "owns", .head = LinkHead::diamond});
    diagram.connect(legacy, canvas, {.head = LinkHead::triangle});
    diagram.connect(document, store, {.label = "save()", .style = LinkStyle::thick});
    diagram.connect(exporter, document, {.label = "maybe", .style = LinkStyle::dashed});
    diagram.tidy();
    diagram.request_fit();
}
