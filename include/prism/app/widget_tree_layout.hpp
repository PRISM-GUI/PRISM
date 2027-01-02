#pragma once

#include <prism/app/table_paint.hpp>
#include <prism/ui/layout.hpp>
#include <prism/ui/widget_node.hpp>
#include <prism/ui/table.hpp>
#include <prism/ui/delegate.hpp>
#include <prism/text/view.hpp>

#include <any>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace prism::app::widget_detail {
using namespace prism::core;
using namespace prism::ui;

inline ScrollState& ensure_scroll_state(WidgetNode& node) {
    return node.get_or_create<ScrollState>();
}

TableState* get_table_state(WidgetNode& node);

VirtualListState* get_vlist_state(WidgetNode& node);

TabsState* get_tabs_state_ptr(WidgetNode& node);

// The room a stack leaves between its children (layout_detail::StackSpacing says where).
inline float stack_spacing(const WidgetNode& node, const Theme* theme) {
    return !theme || node.flush ? 0.f : theme->spacing;
}

struct ScrollView {
    DY& offset;
    Height viewport_h;
    Height content_h;
    uint8_t& show_ticks;
    ScrollEventPolicy event_policy;
};

std::optional<ScrollView> get_scroll_view(WidgetNode& node);

// `keep`: move over the subtrees link_layout_cache() just marked as still holding. Only a
// layout linked right before may say so; any other caller builds everything.
void build_layout(WidgetNode& node, LayoutNode& parent, bool keep = false);

// --- Keeping the layout tree between publishes ---
// A widget subtree with nothing changed since the last publish keeps its layout nodes: they are
// moved over, already measured, instead of being built and measured again. Arrange still runs
// over the whole tree, so positions are always fresh.

// Containers whose layout nodes carry state read at build time (scroll offsets, visible rows,
// table columns, the selected tab) are always built again; their children may still be kept.
bool keeps_state(const WidgetNode& n);
// A container that hands its children to its parent's layout node (no node of its own): vb.each's in a flow too.
bool passes_through(const WidgetNode& n);
// A splitter rewrites its panes' size hints while measuring, so they are measured afresh.
bool splits(const WidgetNode& n);

// Whose layout follows what is no change of a widget: a scroll offset, a layer's place told by the app. Tools over a corner are
// placed by their own size.
inline bool read_at_each_layout(const WidgetNode& n) { return keeps_state(n) && n.layers_at != LayersAt::corner; }

// The passes after layout skip kept subtrees, so none may hold what they look for: a drop
// target, a popup or a scrollbar fading out. A text's scroll offset is clamped when it is drawn.
bool holds_what_passes_look_for(WidgetNode& n);

// The last publish's layout children of one node, walked in order to find each widget's own.
struct LayoutCacheCursor {
    LayoutNode* owner = nullptr;
    std::size_t next = 0;
    std::size_t* kept = nullptr;   // counts the nodes that can be kept, for the snapshot's stats
    // A few nodes ahead at most: rows inserted or removed shift the rest by little, and a miss
    // only costs a rebuild.
    LayoutNode* take(const WidgetNode& n);
    bool consumed() const { return !owner || next == owner->children.size(); }
};

// Links `node` and its subtree to their layout nodes from the last publish and marks which can
// be kept as they are. Returns whether all of it can.
bool link_layout_cache(WidgetNode& node, LayoutCacheCursor& siblings);

// Appends the layout nodes of node's children to `into`, allocating once: a LayoutNode is
// large, and growing the vector one child at a time moved every earlier sibling each time.
// A splitter's handle goes with a hidden pane: not the one right after it, nor one with only
// hidden panes beyond it, so the shown panes keep exactly one handle between each two.
bool orphan_handle(const std::vector<WidgetNode>& children, std::size_t i);

// For each pane of a split (handles left out), whether it is laid out.
std::vector<bool> shown_panes(const WidgetNode& node);

// The sizes of a split's shown panes: `sizes` holds one per pane, hidden ones included.
std::vector<float> shown_pane_sizes(const WidgetNode& node, const std::vector<float>& sizes);

void build_children(WidgetNode& node, LayoutNode& into, bool keep);

// Whether child `i` of a layers container is a layer given no room (an auto-hidden panel not open);
// child 0 is the base, never hidden.
inline bool layer_hidden(const std::vector<Rect>& rects, std::size_t i) {
    return i > 0 && i - 1 < rects.size() && (rects[i - 1].extent.w.raw() <= 0.f || rects[i - 1].extent.h.raw() <= 0.f);
}

// A layer given no room stands in as an empty spacer: its widgets are not laid out, so they are
// neither drawn nor hit, though they are kept, state and all.
void build_layers(WidgetNode& node, LayoutNode& into, bool keep);

// Tabs, layers and boards give each child a role by its place (the bar and the page, a layer's
// rectangle, a card's point): a hidden child leaves an empty one in its place, so the next
// child keeps its role.
bool reads_children_by_position(const LayoutNode& n);

LayoutNode empty_stand_in(const WidgetNode& hidden);

void build_layout(WidgetNode& node, LayoutNode& parent, bool keep);

} // namespace prism::app::widget_detail
