#pragma once

#include <prism/prism.hpp>
#include <prism/app/capturing_backend.hpp>
#include <prism/render/svg_export.hpp>

#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>

// Run model_app headlessly, capture snapshot, write SVG to argv[1]. `setup` runs exactly
// like a real model_app setup lambda would, so an example can seed any state it wires up
// there (e.g. a computed label) -- as long as that state doesn't depend on the animation
// clock ticking, since a headless capture never runs a real tick loop.
template <typename Model>
int showcase(int argc, char* argv[], Model& model, int w, int h,
             std::function<void(prism::app::AppContext&)> setup) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <output.svg>\n";
        return 1;
    }

    std::shared_ptr<const prism::render::SceneSnapshot> snap;
    // The bundled fonts' real widths for the layout, not estimates.
    auto fonts = prism::backends::headless_text_measurer();
    auto backend = prism::app::Backend{std::make_unique<prism::app::CapturingBackend>(snap, fonts.get())};
    auto& window = backend.create_window({.title = "showcase", .width = w, .height = h, .decoration = prism::app::DecorationMode::Native});
    prism::app::model_app(backend, window, model, setup);

    if (!snap) {
        std::cerr << "No snapshot captured\n";
        return 1;
    }

    std::ofstream out(argv[1]);
    out << prism::render::to_svg(*snap, static_cast<float>(w), static_cast<float>(h));
    return 0;
}

template <typename Model>
int showcase(int argc, char* argv[], Model& model, int w = 400, int h = 300) {
    return showcase(argc, argv, model, w, h, std::function<void(prism::app::AppContext&)>{});
}

// Like showcase(), but drives the widget tree by hand and advances a fake clock for `settle_ms`,
// so a layout that glides into place (a diagram's tidy) is captured where it ends. `theme`: the palette.
template <typename Model>
int showcase_settled(int argc, char* argv[], Model& model, int w, int h, prism::ui::Theme theme, int settle_ms = 1000) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <output.svg> [dark|light]\n";
        return 1;
    }
    auto fonts = prism::backends::headless_text_measurer();
    prism::app::WidgetTree tree{model};
    auto now = std::chrono::steady_clock::now();
    tree.set_clock([&now] { return now; });
    tree.set_text_measurer(fonts.get());
    tree.set_theme(std::move(theme));
    std::uint64_t version = 1;
    auto snap = tree.build_snapshot(w, h, version);
    for (int ms = 0; ms < settle_ms; ms += 16) {
        now += std::chrono::milliseconds(16);
        snap = tree.build_snapshot(w, h, ++version);
    }
    std::ofstream out(argv[1]);
    out << prism::render::to_svg(*snap, static_cast<float>(w), static_cast<float>(h));
    return 0;
}
