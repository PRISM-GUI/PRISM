#include <prism/app/handle_drag.hpp>

namespace prism::app::widget_detail {

std::optional<DY> scrollbar_drag_offset(const ScrollbarDrag& d, Y mouse_y) {
    Height track_range = d.viewport_h - d.thumb_h;
    if (track_range.raw() <= 0) return std::nullopt;
    DY max_off = max_scroll(d.content_h, d.viewport_h);
    DY dy_pixels = (mouse_y - d.anchor_y) / d.scale;
    float new_offset = std::clamp(
        d.anchor_offset.raw() + dy_pixels.raw() * max_off.raw() / track_range.raw(),
        0.f, max_off.raw());
    return DY{new_offset};
}

SplitState& engage_split(WidgetNode& container_wn) {
    auto& ss = container_wn.get_or_create<SplitState>();
    bool vertical = (container_wn.layout_kind == LayoutKind::Column);
    if (!ss.engaged) {
        ss.pane_sizes.clear();
        for (auto& child : container_wn.children) {
            if (child.layout_kind == LayoutKind::Handle) continue;
            ss.pane_sizes.push_back(vertical ? child.arranged_extent.h.raw()
                                              : child.arranged_extent.w.raw());
        }
        ss.engaged = true;
    }
    return ss;
}

std::pair<float, float> split_drag_sizes(const SplitDrag& d, float pos) {
    float delta = pos - d.anchor;
    float before = d.orig_before + delta;
    float after = d.orig_after - delta;
    if (before < splitter::min_pane_size_px) {
        after -= (splitter::min_pane_size_px - before);
        before = splitter::min_pane_size_px;
    }
    if (after < splitter::min_pane_size_px) {
        before -= (splitter::min_pane_size_px - after);
        after = splitter::min_pane_size_px;
    }
    return {before, after};
}

} // namespace prism::app::widget_detail
