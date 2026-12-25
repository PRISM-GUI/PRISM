#pragma once

#include <prism/app/widget_tree.hpp>
#include <prism/ui/access.hpp>

#include <optional>
#include <utility>
#include <vector>

namespace prism::app {

// The accessibility tree: what an assistive-technology bridge (e.g. AccessKit) publishes.
// Built from the widget tree on the logic thread; pure, so it is tested without any platform.
struct AccessNode {
    ui::AccessInfo info;
    WidgetId id = 0;
    bool focused = false;
    core::Rect bounds{};   // in the window, as last laid out
    std::vector<AccessNode> children;
};

namespace access_detail {

// What a container is to assistive technology; none for one that only lays out (stacks, splits, scroll areas).
inline std::optional<ui::Role> container_role(const WidgetNode& node) {
    switch (node.layout_kind) {
    case ui::LayoutKind::Table: return ui::Role::Table;
    case ui::LayoutKind::VirtualList: return ui::Role::List;
    case ui::LayoutKind::Tabs: return ui::Role::TabPanel;
    default: return std::nullopt;
    }
}

// Leaves become nodes, and the containers that mean something; what the others hold is lifted into the parent.
// simplify: a table's and a list's rows are the widgets shown, their cells not told apart by row, and a tree is a list.
// Rows and tree items want the bridge's incremental updates first.
inline void collect(const WidgetNode& node, WidgetId focused, std::vector<AccessNode>& out) {
    if (is_hidden(node)) return;
    const auto role = node.access ? std::nullopt : container_role(node);
    if (!node.access && !role) {
        for (const auto& child : node.children) collect(child, focused, out);
        return;
    }
    ui::AccessInfo info = node.access ? node.access() : ui::AccessInfo{};
    if (role) info.role = *role;
    AccessNode a{std::move(info), node.id, node.id == focused, ui::laid_out_rect(node), {}};
    if (a.info.name.empty()) a.info.name = node.name;
    if (role)
        for (const auto& child : node.children) collect(child, focused, a.children);
    out.push_back(std::move(a));
}

} // namespace access_detail

inline AccessNode build_access_tree(const WidgetTree& tree) {
    AccessNode root;
    root.info.role = ui::Role::Window;
    root.bounds = ui::laid_out_rect(tree.root());
    access_detail::collect(tree.root(), tree.focused_id(), root.children);
    return root;
}

} // namespace prism::app
