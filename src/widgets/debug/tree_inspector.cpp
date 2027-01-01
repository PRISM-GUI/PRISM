#include <prism/widgets/debug/tree_inspector.hpp>

namespace prism::debug {

std::string_view layout_kind_name(LayoutKind k) {
    switch (k) {
        case LayoutKind::Default:     return "Default";
        case LayoutKind::Row:         return "Row";
        case LayoutKind::Column:      return "Column";
        case LayoutKind::Spacer:      return "Spacer";
        case LayoutKind::Canvas:      return "Canvas";
        case LayoutKind::Scroll:      return "Scroll";
        case LayoutKind::VirtualList: return "VirtualList";
        case LayoutKind::Table:       return "Table";
        case LayoutKind::Tabs:        return "Tabs";
        case LayoutKind::Handle:      return "Handle";
        case LayoutKind::Layers:      return "Layers";
        case LayoutKind::Board:       return "Board";
        case LayoutKind::Flow:        return "Flow";
    }
    return "?";
}

std::vector<NodeRow> flatten_tree(const WidgetTree& tree, const std::set<WidgetId>& expanded) {
    std::vector<NodeRow> rows;
    inspector_detail::flatten_node(tree.root(), 0, tree.hovered_id(), expanded, rows);
    return rows;
}

void TreeInspectorModel::view(WidgetTree::ViewBuilder& vb) {
    vb.vstack([&] {
        vb.widget(stats);
        vb.hstack([&] {
            // Explicit template argument: deducing T from both `rows` (a
            // List<NodeRow>&) and this lambda (not itself a std::function)
            // fails template argument deduction, so T is pinned here and the
            // lambda converts to std::function normally.
            vb.list<NodeRow>(rows, [this](size_t index, const NodeRow& row) {
                if (on_click) on_click(index, row);
            });
            vb.widget(detail);
        });
    });
}

void TreeInspectorController::refresh() {
    auto rows = flatten_tree(*main_tree_, expanded_);
    debug_model_->rows.replace_all(rows);   // rows that did not change keep their widgets

    auto hovered = main_tree_->hovered_id();
    // `selected` records which id is hovered; NodeRow::hovered (populated by flatten_tree
    // above) is what actually drives the visible main -> debug highlight. If the hovered
    // row is present in this flatten, also scroll the debug window's list to reveal it.
    if (hovered != 0) {
        debug_model_->selected.set(hovered);
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].id == hovered) {
                debug_tree_->scroll_row_into_view(list_container_id_, i, Widget<NodeRow>::row_h);
                break;
            }
        }
    }

    if (detail_selected_) {
        bool found = false;
        for (auto& row : rows) {
            if (row.id == *detail_selected_) {
                debug_model_->detail.set(row);
                found = true;
                break;
            }
        }
        if (!found) {
            detail_selected_.reset();
            debug_model_->detail.set(std::nullopt);
        }
    }
}

void TreeInspectorController::update_stats(const render::SceneSnapshot& snap) {
    debug_model_->stats.set(fmt::format(
        "build {:.2f}ms | draws {} | dirty {} | ~{}KB | layout x{} | v{}",
        snap.build_time_ms, snap.draw_command_count, snap.dirty_widget_count,
        snap.approx_bytes / 1024, snap.layout_pass_count, snap.version));
}

void TreeInspectorController::on_row_clicked(size_t, const NodeRow& row) {
    main_tree_->set_debug_highlight(row.id);
    if (row.has_children) {
        if (expanded_.contains(row.id)) expanded_.erase(row.id);
        else expanded_.insert(row.id);
    }
    detail_selected_ = row.id;
    debug_model_->detail.set(row);
}

} // namespace prism::debug
