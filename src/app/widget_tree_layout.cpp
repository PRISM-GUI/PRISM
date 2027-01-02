#include <prism/app/widget_tree_layout.hpp>

namespace prism::app::widget_detail {

TableState* get_table_state(WidgetNode& node) {
    auto* sp = node.find_state<std::shared_ptr<TableState>>();
    return sp ? sp->get() : nullptr;
}

VirtualListState* get_vlist_state(WidgetNode& node) {
    auto* sp = node.find_state<std::shared_ptr<VirtualListState>>();
    return sp ? sp->get() : nullptr;
}

TabsState* get_tabs_state_ptr(WidgetNode& node) {
    auto* sp = node.find_state<std::shared_ptr<TabsState>>();
    return sp ? sp->get() : nullptr;
}

std::optional<ScrollView> get_scroll_view(WidgetNode& node) {
    if (!node.edit_state.has_value()) return std::nullopt;   // most widgets: no state to cast
    if (auto* ss = node.find_state<ScrollState>())
        return ScrollView{ss->offset_y, ss->viewport_h, ss->content_h, ss->show_ticks, ss->event_policy};
    if (auto* vls = get_vlist_state(node)) {
        return ScrollView{vls->scroll_offset, vls->viewport_h, content_height(*vls), vls->show_ticks, vls->event_policy};
    }
    if (auto* ts = get_table_state(node)) {
        return ScrollView{ts->scroll_y, ts->viewport_h, content_height(*ts), ts->show_ticks, ts->event_policy};
    }
    if (auto* tv = node.find_state<std::shared_ptr<text::View>>())
        return ScrollView{(*tv)->scroll, (*tv)->viewport_h, (*tv)->content_h, (*tv)->show_ticks,
                          ScrollEventPolicy::BubbleAtBounds};
    if (auto* ta = node.find_state<TextAreaEditState>())
        return ScrollView{ta->scroll_y, ta->viewport_h, ta->content_h, ta->show_ticks,
                          ScrollEventPolicy::BubbleAtBounds};
    return std::nullopt;
}

bool keeps_state(const WidgetNode& n) {
    using LK = LayoutKind;
    return n.layout_kind == LK::Scroll || n.layout_kind == LK::VirtualList || n.layout_kind == LK::Table
        || n.layout_kind == LK::Tabs || n.layout_kind == LK::Layers || n.layout_kind == LK::Board;
}

bool passes_through(const WidgetNode& n) {
    using LK = LayoutKind;
    return n.is_container && (n.flows_through || (!keeps_state(n) && n.layout_kind != LK::Row && n.layout_kind != LK::Column));
}

bool splits(const WidgetNode& n) {
    return n.is_container && (n.find_state<SplitState>()
        || std::ranges::any_of(n.children, [](const WidgetNode& c) { return c.layout_kind == LayoutKind::Handle; }));
}

bool holds_what_passes_look_for(WidgetNode& n) {
    const auto scrolled = get_scroll_view(n);
    return n.drag.accepts || n.popup_area || n.popup_builder || (scrolled && scrolled->show_ticks > 0);
}

LayoutNode* LayoutCacheCursor::take(const WidgetNode& n) {
    if (!owner) return nullptr;
    std::size_t end = std::min(next + 4, owner->children.size());
    for (std::size_t k = next; k < end; ++k)
        if (owner->children[k].source == &n) {
            next = k + 1;
            return &owner->children[k];
        }
    return nullptr;
}

bool link_layout_cache(WidgetNode& node, LayoutCacheCursor& siblings) {
    bool kept_last_time = std::exchange(node.layout_reusable, false);
    // A hidden widget that was not in the last layout either has nothing to keep or rebuild; one
    // that just turned hidden is dirty, and its parent must not keep the layout it was in.
    if (is_hidden(node) && !node.dirty && !node.relayout && !siblings.take(node)) {
        node.cached_layout = nullptr;
        return true;
    }
    if (passes_through(node)) {
        node.cached_layout = nullptr;
        bool all = true;
        for (auto& c : node.children) all &= link_layout_cache(c, siblings);
        return all;
    }
    LayoutNode* cached = siblings.take(node);
    node.cached_layout = cached;
    // Kept whole last time, and nothing below it changed since (its mark): kept whole again,
    // without walking it. Its own conditions below held then and only change with a redraw.
    if (kept_last_time && cached && cached->id == node.id && !node.dirty && !node.relayout
        && !node.mark->below) {
        node.layout_reusable = true;
        if (siblings.kept) *siblings.kept += node.kept_nodes;
        return true;
    }
    std::size_t kept_before = siblings.kept ? *siblings.kept : 0;
    bool children_kept = true;
    bool split = splits(node);
    if (node.is_container) {
        LayoutCacheCursor inner{cached, 0, siblings.kept};
        for (auto& c : node.children) children_kept &= link_layout_cache(c, inner);
        children_kept &= inner.consumed();
        if (split)
            for (auto& c : node.children) c.layout_reusable = false;
    }
    node.layout_reusable = cached && children_kept && !split && cached->id == node.id && !node.dirty
        && !node.relayout && node.overlay_draws.empty() && cached->overlay_draws.empty()
        && cached->measured_axis.has_value() && !read_at_each_layout(node) && !holds_what_passes_look_for(node);
    if (node.layout_reusable && siblings.kept) ++*siblings.kept;
    node.kept_nodes = siblings.kept ? *siblings.kept - kept_before : 0;
    return node.layout_reusable;
}

bool orphan_handle(const std::vector<WidgetNode>& children, std::size_t i) {
    if (children[i].layout_kind != LayoutKind::Handle) return false;
    const bool hidden_before = i > 0 && is_hidden(children[i - 1]);
    const auto after = std::span{children}.subspan(i + 1);
    const auto is_pane = [](const WidgetNode& c) { return c.layout_kind != LayoutKind::Handle; };
    const auto is_shown = [](const WidgetNode& c) { return !is_hidden(c); };
    const bool only_hidden_after = std::ranges::any_of(after, is_pane)
        && std::ranges::none_of(after, [&](const WidgetNode& c) { return is_pane(c) && is_shown(c); });
    return hidden_before || only_hidden_after;
}

std::vector<bool> shown_panes(const WidgetNode& node) {
    std::vector<bool> out;
    for (const auto& c : node.children)
        if (c.layout_kind != LayoutKind::Handle) out.push_back(!is_hidden(c));
    return out;
}

std::vector<float> shown_pane_sizes(const WidgetNode& node, const std::vector<float>& sizes) {
    const auto shown = shown_panes(node);
    std::vector<float> out;
    for (std::size_t pane = 0; pane < sizes.size() && pane < shown.size(); ++pane)
        if (shown[pane]) out.push_back(sizes[pane]);
    return out;
}

void build_children(WidgetNode& node, LayoutNode& into, bool keep) {
    into.children.reserve(into.children.size() + node.children.size());
    for (std::size_t i = 0; i < node.children.size(); ++i)
        if (!orphan_handle(node.children, i)) build_layout(node.children[i], into, keep);
}

void build_layers(WidgetNode& node, LayoutNode& into, bool keep) {
    into.children.reserve(into.children.size() + node.children.size());
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        if (!layer_hidden(into.layer_rects, i)) {
            build_layout(node.children[i], into, keep);
            continue;
        }
        LayoutNode none;
        none.kind = LayoutNode::Kind::Spacer;
        none.id = node.children[i].id;
        into.children.push_back(std::move(none));
    }
}

bool reads_children_by_position(const LayoutNode& n) {
    using K = LayoutNode::Kind;
    return n.kind == K::Tabs || n.kind == K::Layers || n.kind == K::Board;
}

LayoutNode empty_stand_in(const WidgetNode& hidden) {
    LayoutNode none;
    none.kind = LayoutNode::Kind::Spacer;
    none.id = hidden.id;
    return none;
}

namespace {
// Past the end, the layout stops at the end: it stays there as the content grows.
void take_scroll_area(ScrollState& state, const ScrollArea& asked) {
    state.scrollbar = asked.scrollbar;
    state.event_policy = asked.event_policy;
    state.offset_y = asked.scroll_y;
}
}

void build_layout(WidgetNode& node, LayoutNode& parent, bool keep) {
    using LK = LayoutKind;

    if (is_hidden(node)) {
        if (reads_children_by_position(parent)) parent.children.push_back(empty_stand_in(node));
        return;
    }

    if (keep && node.layout_reusable && node.cached_layout) {
        parent.children.push_back(std::move(*node.cached_layout));
        parent.children.back().kept = true;
        node.cached_layout = nullptr;
        return;
    }
    node.relayout = false;
    const auto laid_out = [&node](LayoutNode::Kind kind) {
        LayoutNode l;
        l.kind = kind;
        l.id = node.id;
        l.source = &node;
        l.theme = node.theme;
        return l;
    };
    if (!node.is_container) {
        if (node.layout_kind == LK::Spacer) {
            LayoutNode spacer = laid_out(LayoutNode::Kind::Spacer);
            spacer.spacer_size = node.spacer_size;
            parent.children.push_back(std::move(spacer));
        } else if (node.layout_kind == LK::Canvas) {
            LayoutNode canvas = laid_out(LayoutNode::Kind::Canvas);
            canvas.overlay_draws = node.overlay_draws;
            canvas.canvas_min_width = node.canvas_min_width;
            canvas.canvas_min_height = node.canvas_text_height && node.theme ? node.canvas_text_height(*node.theme) : node.canvas_min_height;
            canvas.widget = &node;
            parent.children.push_back(std::move(canvas));
        } else if (node.layout_kind == LK::Handle) {
            LayoutNode handle = laid_out(LayoutNode::Kind::Handle);
            handle.overlay_draws = node.overlay_draws;
            handle.widget = &node;
            parent.children.push_back(std::move(handle));
        } else {
            LayoutNode leaf = laid_out(LayoutNode::Kind::Leaf);
            leaf.overlay_draws = node.overlay_draws;
            leaf.hint.expand = node.expand;
            leaf.hint.expand_axis = node.expand_axis;
            if (node.intrinsic_width) {
                if (!node.intrinsic_width_cache) node.intrinsic_width_cache = node.intrinsic_width(node);
                leaf.intrinsic_width = *node.intrinsic_width_cache;
            }
            leaf.gives_way = node.gives_way;
            leaf.widget = &node;
            parent.children.push_back(std::move(leaf));
        }
    } else if (node.layout_kind == LK::Scroll) {
        LayoutNode container = laid_out(LayoutNode::Kind::Scroll);
        if (auto* ss = node.find_state<ScrollState>()) {
            if (ss->area) take_scroll_area(*ss, ss->area->get());
            container.scroll_offset = ss->offset_y;
            container.scrollbar = ss->scrollbar;
            container.max_height = ss->max_height;
        }
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.layout_kind == LK::VirtualList) {
        LayoutNode container = laid_out(LayoutNode::Kind::VirtualList);
        if (auto* vls = get_vlist_state(node)) {
            container.scroll_offset = vls->scroll_offset;
            container.scroll_content_h = content_height(*vls);
            container.vlist_visible_start = vls->visible_start.raw();
            container.vlist_item_height = vls->item_height;
            container.fit_rows = vls->fit_rows;
        }
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.layout_kind == LK::Table) {
        LayoutNode container = laid_out(LayoutNode::Kind::Table);
        if (auto* ts = get_table_state(node)) {
            container.scroll_offset = ts->scroll_y;
            container.scroll_content_h = content_height(*ts);
            container.vlist_visible_start = ts->visible_start.raw();
            container.vlist_item_height = ts->row_height;
            container.table_column_count = ts->columns();
            container.table_header_h = header_height(*ts);
            container.table_scroll_x = ts->scroll_x;
            if (node.popup_area) container.popup_draws = choice_list_draws(*ts, *node.popup_area, *node.theme);
        }
        container.overlay_draws = node.overlay_draws;
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.layout_kind == LK::Layers) {
        LayoutNode container = laid_out(LayoutNode::Kind::Layers);
        if (node.layer_places) container.layer_rects = node.layer_places();
        container.layers_at = node.layers_at;
        build_layers(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.layout_kind == LK::Board) {
        LayoutNode container = laid_out(LayoutNode::Kind::Board);
        if (node.board_places) container.board_points = node.board_places();
        container.board_under = node.board_under;
        container.canvas_min_width = node.canvas_min_width;
        container.canvas_min_height = node.canvas_min_height;
        container.board_over = node.board_over;
        if (node.board_scale) container.board_scale = node.board_scale();
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.layout_kind == LK::Flow) {
        LayoutNode container = laid_out(LayoutNode::Kind::Flow);
        container.spacing = stack_spacing(node, node.theme);
        container.flow_width = Width{node.flow_width};
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.layout_kind == LK::Tabs) {
        LayoutNode container = laid_out(LayoutNode::Kind::Tabs);
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else if (node.flows_through) {   // its parts, the flow's own items
        build_children(node, parent, keep);
    } else if (node.layout_kind == LK::Row || node.layout_kind == LK::Column) {
        LayoutNode container = laid_out((node.layout_kind == LK::Row)
            ? LayoutNode::Kind::Row : LayoutNode::Kind::Column);
        container.spacing = stack_spacing(node, node.theme);
        container.form = node.form;
        if (auto* ss = node.find_state<SplitState>(); ss && ss->engaged)
            container.split_sizes = shown_pane_sizes(node, ss->pane_sizes);
        container.frame = node.frame;
        if (container.frame && node.frame_now) node.frame_now(*container.frame);
        build_children(node, container, keep);
        parent.children.push_back(std::move(container));
    } else {
        for (auto& c : node.children)
            build_layout(c, parent, keep);
    }
}

} // namespace prism::app::widget_detail
