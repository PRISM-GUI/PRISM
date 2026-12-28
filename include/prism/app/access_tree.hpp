#pragma once

#include <prism/app/table_access.hpp>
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

// A part of `node`, with no id of its own: what a bridge does to it is a press at its place.
inline AccessNode part_node(const WidgetNode& node, ui::AccessPart part) {
    const core::Rect widget = ui::laid_out_rect(node);
    const core::Offset at = part.bounds.origin - core::Point{core::X{0}, core::Y{0}};
    AccessNode a{std::move(part.info), 0, false,
                 {widget.origin + core::Offset{at.dx * node.view_scale, at.dy * node.view_scale}, part.bounds.extent * node.view_scale}, {}};
    for (auto& child : part.children) a.children.push_back(part_node(node, std::move(child)));
    return a;
}

inline std::vector<ui::AccessPart> parts_of(const WidgetNode& node) {
    if (node.access_parts) return node.access_parts();
    if (const auto* table = node.find_state<std::shared_ptr<ui::TableState>>()) return table_parts(**table);
    return {};
}

// Leaves become nodes, and the containers that mean something; what the others hold is lifted into the
// parent, right after them. A table's rows and cells, and what a page shows, are parts of theirs: those on
// screen, each with its place among all.
inline void collect(const WidgetNode& node, WidgetId focused, std::vector<AccessNode>& out) {
    if (is_hidden(node)) return;
    const auto role = container_role(node);
    if (!node.access && !role) {
        for (const auto& child : node.children) collect(child, focused, out);
        return;
    }
    ui::AccessInfo info = node.access ? node.access() : ui::AccessInfo{};
    if (role && !node.access) info.role = *role;
    AccessNode a{std::move(info), node.id, node.id == focused, ui::laid_out_rect(node), {}};
    if (a.info.name.empty()) a.info.name = node.name;
    if (role)
        for (const auto& child : node.children) collect(child, focused, a.children);
    for (auto& part : parts_of(node)) a.children.push_back(part_node(node, std::move(part)));
    if (role && node.children.empty() && node.when_empty)
        if (std::string said = node.when_empty(); !said.empty())
            a.children.push_back({{.role = ui::Role::Label, .name = std::move(said)}, 0, false, a.bounds, {}});
    out.push_back(std::move(a));
    if (!role)
        for (const auto& child : node.children) collect(child, focused, out);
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
