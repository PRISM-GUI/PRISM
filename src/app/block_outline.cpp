#include <prism/app/block_outline.hpp>

namespace prism::app::block_outline_detail {

core::Rect united(core::Rect a, core::Rect b) {
    const float x0 = std::min(a.origin.x.raw(), b.origin.x.raw());
    const float y0 = std::min(a.origin.y.raw(), b.origin.y.raw());
    const float x1 = std::max(a.origin.x.raw() + a.extent.w.raw(), b.origin.x.raw() + b.extent.w.raw());
    const float y1 = std::max(a.origin.y.raw() + a.extent.h.raw(), b.origin.y.raw() + b.extent.h.raw());
    return {core::Point{core::X{x0}, core::Y{y0}}, core::Size{core::Width{x1 - x0}, core::Height{y1 - y0}}};
}

std::optional<core::Rect> extent(const ui::WidgetNode& node,
                                 const std::unordered_map<ui::WidgetId, core::Rect>& placed) {
    std::optional<core::Rect> covered;
    if (auto it = placed.find(node.id); it != placed.end()) covered = it->second;
    for (const auto& child : node.children)
        if (auto c = extent(child, placed)) covered = covered ? united(*covered, *c) : *c;
    return covered;
}

void draw_one(render::DrawList& dl, core::Rect around, const std::string& name) {
    dl.rect_outline(around, kColour, 2.f);
    const float tab_w = kLabelPad * 2.f + kAverageGlyph * static_cast<float>(name.size());
    const float tab_h = kLabelSize + kLabelPad * 2.f;
    const core::X left{around.origin.x.raw() + std::max(0.f, around.extent.w.raw() - tab_w)};
    const core::Y top{std::max(0.f, around.origin.y.raw() - tab_h)};
    dl.filled_rect({core::Point{left, top}, core::Size{core::Width{tab_w}, core::Height{tab_h}}}, kColour);
    dl.text(name, core::Point{left + core::DX{kLabelPad}, top + core::DY{kLabelPad}}, kLabelSize,
            core::Color::rgba(255, 255, 255));
}

void draw_all(const ui::WidgetNode& node, const std::unordered_map<ui::WidgetId, core::Rect>& placed,
              std::optional<core::Rect> visible, render::DrawList& dl) {
    if (node.block)
        if (auto around = extent(node, placed))
            draw_one(dl, visible ? visible->intersect(*around) : *around, *node.block);
    if (auto it = placed.find(node.id); node.layout_kind == ui::LayoutKind::Scroll && it != placed.end())
        visible = visible ? visible->intersect(it->second) : it->second;
    for (const auto& child : node.children) draw_all(child, placed, visible, dl);
}

} // namespace prism::app::block_outline_detail

namespace prism::app {

void draw_block_outlines(const ui::WidgetNode& root, render::SceneSnapshot& snap) {
    std::unordered_map<ui::WidgetId, core::Rect> placed;
    for (const auto& [id, rect] : snap.geometry) placed.emplace(id, rect);
    block_outline_detail::draw_all(root, placed, std::nullopt, snap.overlay);
}

} // namespace prism::app
