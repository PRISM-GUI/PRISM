#include <prism/app/widget_tree_traversal.hpp>

namespace prism::app::widget_detail {

std::size_t count_leaves(const WidgetNode& node) {
    if (!node.is_container)
        return node.layout_kind == LayoutKind::Spacer ? 0 : 1;
    std::size_t n = 0;
    for (auto& c : node.children) n += count_leaves(c);
    return n;
}

DY reveal_row_offset(DY row_top, Height row_h, DY offset, Height viewport_h, DY max_off) {
    DY row_bottom = row_top + DY{row_h.raw()};
    DY vp_bottom = offset + DY{viewport_h.raw()};
    if (row_bottom > vp_bottom)
        return DY{std::clamp(row_bottom.raw() - viewport_h.raw(), 0.f, max_off.raw())};
    if (row_top < offset)
        return DY{std::clamp(row_top.raw(), 0.f, max_off.raw())};
    return offset;
}

bool clear_dirty_impl(WidgetNode& node) {
    node.dirty = false;
    if (node.mark->below) {
        bool still = false;
        for (auto& c : node.children) still |= clear_dirty_impl(c);
        node.mark->below = still;
    }
    return node.relayout || node.mark->below;
}

void close_overlays_impl(WidgetNode& node) {
    if (has_open_overlay(node)) {
        node.overlay_draws.clear();
        // Only an overlay's own state (a dropdown's or menu's open list): a combo box keeps its
        // text editing state (caret, undo) when its suggestions close.
        if (node.find_state<DropdownEditState>() || node.find_state<MenuEditState>()
            || node.find_state<ColorEditState>() || node.find_state<DateEditState>())
            node.edit_state.reset();
        node.popup_area.reset();   // or the tree would adopt it again as the open popup
        node.popup_opened_from.reset();
        node.popup_more.clear();
        node.dirty = true;
    }
    for (auto& c : node.children) close_overlays_impl(c);
}

void collect_leaf_ids(const WidgetNode& node, std::vector<WidgetId>& ids) {
    if (!node.is_container) {
        if (node.layout_kind != LayoutKind::Spacer && !node.popup_anchor)
            ids.push_back(node.id);
        return;
    }
    for (auto& c : node.children) collect_leaf_ids(c, ids);
}

void refresh_dirty(WidgetNode& node) {
    if (!node.dirty && !node.mark->below) return;
    if (node.dirty) node.intrinsic_width_cache.reset();
    if (node.dirty && node.record)
        node.record(node);
    for (auto& c : node.children)
        refresh_dirty(c);
}

bool marks_consistent(const WidgetNode& node) {
    for (auto& c : node.children) {
        if (c.mark->up != node.mark.get()) return false;
        if ((c.dirty || c.relayout || c.mark->below) && !node.mark->below) return false;
        if ((c.mark->builds || builds_children(c)) && !node.mark->builds) return false;
        if (!marks_consistent(c)) return false;
    }
    return true;
}

} // namespace prism::app::widget_detail
