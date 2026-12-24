#include <prism/raster/diagram_picture.hpp>

#include <prism/app/node_board.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/raster/canvas.hpp>
#include <prism/raster/draw_snapshot.hpp>
#include <prism/raster/fonts.hpp>
#include <prism/render/svg_export.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace prism::raster {

namespace {

constexpr float margin = 24.f;   // nodes::fit_all's
constexpr int smallest_side = 64;

struct Board {
    nodes::Diagram& diagram;
    void view(app::ViewBuilder& vb) { vb.diagram(diagram); }
};

// The board on a clock of its own: the tidy's glide ends without anyone waiting for it.
class Settled {
public:
    Settled(nodes::Diagram& diagram, const Fonts& fonts, const ui::Theme* theme) : board_{diagram}, tree_{board_} {
        if (theme) tree_.set_theme(*theme);
        tree_.set_text_measurer(&fonts);
        tree_.set_clock([this] { return now_; });
    }

    core::Size legend() const { return app::legend_size(board_.diagram, tree_.theme()); }

    // Every card shown on a board of this size, once the card sizes, the tidy and the fit are done.
    std::unique_ptr<render::SceneSnapshot> fitted(int width, int height) {
        // A pass first: a fit uses the size the board was last laid out at.
        auto snap = tree_.build_snapshot(static_cast<float>(width), static_cast<float>(height), ++version_);
        board_.diagram.request_fit();
        for (int pass = 0; pass < passes; ++pass) {
            snap = tree_.build_snapshot(static_cast<float>(width), static_cast<float>(height), ++version_);
            now_ += step;
        }
        return snap;
    }

private:
    static constexpr int passes = 16;   // up to 3 to agree on the sizes, 200 ms of glide, 3 to fit
    static constexpr std::chrono::milliseconds step{50};

    Board board_;
    app::WidgetTree tree_;
    std::uint64_t version_ = 0;
    std::chrono::steady_clock::time_point now_{};
};

int side_for(float content, float zoom, float extra, int max_side) {
    const int needed = static_cast<int>(std::ceil(content * zoom + 2.f * margin + extra));
    return std::clamp(needed, std::min(smallest_side, max_side), max_side);
}

std::vector<std::uint8_t> rgba_of(std::span<const std::uint32_t> argb) {
    std::vector<std::uint8_t> out;
    out.reserve(argb.size() * 4);
    for (const std::uint32_t p : argb)
        for (const int shift : {16, 8, 0, 24}) out.push_back(static_cast<std::uint8_t>(p >> shift));
    return out;
}

} // namespace

namespace {
struct Drawn {
    int width, height;
    std::unique_ptr<render::SceneSnapshot> scene;
};

Drawn drawn_whole(nodes::Diagram& diagram, const Fonts& fonts, int max_side, const ui::Theme* theme = nullptr) {
    Settled board{diagram, fonts, theme};
    max_side = std::max(max_side, 1);
    board.fitted(max_side, max_side);
    const core::Size content = diagram.fitted_size();
    const float zoom = diagram.view().zoom;
    const core::Size legend = board.legend();
    const int width = std::min(std::max(side_for(content.w.raw(), zoom, 0.f, max_side), static_cast<int>(std::ceil(legend.w.raw()))), max_side);
    const int height = side_for(content.h.raw(), zoom, legend.h.raw(), max_side);
    return {width, height, board.fitted(width, height)};
}
} // namespace

Picture draw_diagram(nodes::Diagram& diagram, int max_side) {
    const Fonts fonts;
    const auto [width, height, snap] = drawn_whole(diagram, fonts, max_side);

    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    Canvas canvas{pixels, width, height, width};
    canvas.clear(snap->window.background);
    draw(canvas, *snap, fonts);
    return {width, height, rgba_of(pixels)};
}

std::string diagram_svg(const nodes::Diagram& diagram, const ui::Theme& theme) {
    constexpr int largest_side = 1 << 14;   // no pixels are made
    const Fonts fonts;
    nodes::Diagram copy;
    copy.copy_from(diagram);
    ui::Theme bare = theme;
    bare.node_grid.a = 0;
    const auto [width, height, snap] = drawn_whole(copy, fonts, largest_side, &bare);
    return render::to_svg(*snap, static_cast<float>(width), static_cast<float>(height));
}

} // namespace prism::raster
