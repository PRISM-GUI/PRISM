#pragma once

#include <prism/app/widget_tree_layout.hpp>
#include <prism/ui/layout.hpp>
#include <prism/ui/widget_node.hpp>

#include <cstddef>
#include <utility>
#include <vector>

namespace prism::app::widget_detail {
using namespace prism::core;
using namespace prism::ui;

std::size_t count_leaves(const WidgetNode& node);

inline DY max_scroll(Height content_h, Height viewport_h) {
    return DY{std::max(0.f, content_h.raw() - viewport_h.raw())};
}

// Offset that brings [row_top, row_top + row_h) fully into the viewport: down just
// enough when the row spills past the bottom, up to its top when it sits above.
// Returns `offset` unchanged when the row is already fully visible.
DY reveal_row_offset(DY row_top, Height row_h, DY offset, Height viewport_h, DY max_off);

// The walks below skip a subtree whose mark says nothing in it changed (ui/widget_node.hpp).
inline bool check_dirty(const WidgetNode& node) {
    if (node.dirty) return true;
    if (!node.mark->below) return false;
    for (auto& c : node.children)
        if (check_dirty(c)) return true;
    return false;
}

inline std::size_t count_dirty(const WidgetNode& node) {
    std::size_t n = node.dirty ? 1 : 0;
    if (!node.mark->below) return n;
    for (auto& c : node.children) n += count_dirty(c);
    return n;
}

// Returns whether the node must still be visited next time: a widget re-recorded after this
// layout is measured again by the next one.
bool clear_dirty_impl(WidgetNode& node);

inline void mark_all_dirty_impl(WidgetNode& node) {
    node.dirty = true;
    for (auto& c : node.children) mark_all_dirty_impl(c);
}

// A widget showing its own overlay: a dropdown's list, a combo box's suggestions. Table and
// Tabs nodes draw their header in overlay_draws, which is no such thing.
inline bool has_open_overlay(const WidgetNode& node) {
    return !node.overlay_draws.empty() && node.layout_kind != LayoutKind::Table
        && node.layout_kind != LayoutKind::Tabs;
}

void close_overlays_impl(WidgetNode& node);

void collect_leaf_ids(const WidgetNode& node, std::vector<WidgetId>& ids);

// Calls fn on `node` and every node below it, parents first.
template <typename Fn>
void for_each_node(WidgetNode& node, Fn&& fn) {
    fn(node);
    for (auto& c : node.children) for_each_node(c, fn);
}

void refresh_dirty(WidgetNode& node);

// Debug builds: whether every node is linked to its parent and every change below a node is
// flagged on it. A node put in the tree without adopt() would have its changes skipped.
bool marks_consistent(const WidgetNode& node);

} // namespace prism::app::widget_detail
