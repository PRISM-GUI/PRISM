#include <prism/ui/when_empty.hpp>

#include <prism/ui/text_metrics.hpp>

#include <string>

namespace prism::ui {

void draw_when_empty(render::DrawList& dl, std::string_view words, core::Rect room, const Theme& theme) {
    using namespace prism::core;
    constexpr float size = 14.f, margin = 8.f;
    const float width = room.extent.w.raw() - 2.f * margin;
    if (words.empty() || width <= 0.f) return;
    const float line_h = line_height(theme.measurer, size);
    Point at{room.origin.x + DX{margin}, room.origin.y + DY{margin}};
    for (const auto& line : wrap_lines(words, Width{width}, theme.measurer, size, render::FontRole::Ui)) {
        dl.text(std::string{words.substr(line.start, line.length)}, at, size, theme.text_muted);
        at.y = at.y + DY{line_h};
    }
}

} // namespace prism::ui
