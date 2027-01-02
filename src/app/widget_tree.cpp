#include <prism/app/widget_tree.hpp>

#include <prism/app/block_outline.hpp>
#include <prism/app/drag_draw.hpp>
#include <prism/app/layout_writeback.hpp>
#include <prism/app/popup_layout.hpp>
#include <prism/app/table_paint.hpp>
#include <prism/input/hit_test.hpp>
#include <prism/core/list.hpp>
#include <prism/profile/profile.hpp>
#include <prism/ui/dock.hpp>
#include <prism/ui/popup_place.hpp>
#include <prism/ui/table_ops.hpp>
#include <prism/ui/tree.hpp>

#include <algorithm>
#include <any>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <limits>
#include <utility>

namespace prism::app {

namespace {
constexpr Height whole{std::numeric_limits<float>::infinity()};   // for reveal(): all of it, or its top when it is taller than the page
// A part brought into sight (PartHandle::reveal) may get its text or its picture just after.
constexpr auto brings_for = std::chrono::milliseconds{300}, brings_every = std::chrono::milliseconds{30};

bool is_of_page(const Node& n) {
    if (n.menu_bar || (n.build_content && !n.of_controls)) return false;
    if (n.frame && n.frame->look != FrameLook::Group && n.frame->look != FrameLook::Card) return false;
    switch (n.layout_kind) {
    case LayoutKind::Default:
    case LayoutKind::Spacer: return true;
    case LayoutKind::Row:
    case LayoutKind::Column:
    case LayoutKind::Flow:
    case LayoutKind::Scroll: return std::ranges::all_of(n.children, is_of_page);
    case LayoutKind::Canvas: return n.canvas_min_height || n.canvas_text_height;   // as tall as it says, among controls
    case LayoutKind::VirtualList:
    case LayoutKind::Table:
    case LayoutKind::Tabs:
    case LayoutKind::Handle:
    case LayoutKind::Layers:
    case LayoutKind::Board: return false;
    }
    return false;
}
}

namespace {
void tell_scrolled(WidgetNode& area) {
    if (const auto* state = area.find_state<ScrollState>(); state && state->area)
        state->area->update([to = state->offset_y](ScrollArea& a) { a.scroll_y = to; });
}
}

bool page_of_controls(const Node& root) {
    return !root.children.empty() && !root.frame && !root.build_content && std::ranges::all_of(root.children, is_of_page);
}

WidgetTree::WidgetTree() = default;
WidgetTree::~WidgetTree() = default;

void WidgetTree::set_text_measurer(const TextMeasurer* m) {
    if (theme_.measurer == m) return;
    theme_.measurer = m;
    mark_all_dirty_impl(root_);
}

void WidgetTree::set_theme(Theme t) {
    t.measurer = theme_.measurer;
    t.clipboard = theme_.clipboard;
    t.url_opener = theme_.url_opener;
    t.taken = theme_.taken + 1;
    theme_ = t;
    mark_all_dirty_impl(root_);
    tooltip_dirty_ = true;
}

void WidgetTree::scroll_at(WidgetId target, DY delta, WidgetId stop) {
    WidgetId current = target;
    while (current != 0 && current != stop) {
        auto it = index_.find(current);
        if (it != index_.end()) {
            auto sv = get_scroll_view(*it->second);
            if (sv) {
                DY max_off = max_scroll(sv->content_h, sv->viewport_h);
                DY new_off{std::clamp(sv->offset.raw() + delta.raw(), 0.f, max_off.raw())};

                if (std::abs(new_off.raw() - sv->offset.raw()) < 0.001f) {
                    if (sv->event_policy == ScrollEventPolicy::BubbleAtBounds) {
                        auto pit = parent_map_.find(current);
                        current = (pit != parent_map_.end()) ? pit->second : 0;
                        continue;
                    }
                    return;
                }

                sv->offset = new_off;
                sv->show_ticks = 30;
                set_dirty(current);
                tell_scrolled(*it->second);
                return;
            }
        }
        auto pit = parent_map_.find(current);
        current = (pit != parent_map_.end()) ? pit->second : 0;
    }
}

bool WidgetTree::touch_may_pan(WidgetId id) {
    const auto it = index_.find(id);
    if (it == index_.end()) return false;
    if (it->second->layout_kind == LayoutKind::Handle) return false;
    if (it->second->access) {
        switch (it->second->access().role) {
        case Role::Slider: case Role::ScrollBar: case Role::SpinButton: case Role::Canvas:
        case Role::TextInput: case Role::MultilineTextInput: case Role::PasswordInput:
            return false;
        default: break;
        }
    }
    for (WidgetId current = id; current != 0;) {
        if (const auto node = index_.find(current); node != index_.end()) {
            WidgetNode& n = *node->second;
            if (get_scroll_view(n) || get_vlist_state(n) || get_table_state(n)) return true;
        }
        const auto parent = parent_map_.find(current);
        current = parent != parent_map_.end() ? parent->second : 0;
    }
    return false;
}

void WidgetTree::scroll_to(WidgetId id, DY offset) {
    auto it = index_.find(id);
    if (it == index_.end()) return;
    auto sv = get_scroll_view(*it->second);
    if (!sv) return;
    DY max_off = max_scroll(sv->content_h, sv->viewport_h);
    sv->offset = DY{std::clamp(offset.raw(), 0.f, max_off.raw())};
    sv->show_ticks = 30;
    set_dirty(id);
    tell_scrolled(*it->second);
}

void WidgetTree::scroll_row_into_view(WidgetId container_id, size_t row_index, Height row_h) {
    auto it = index_.find(container_id);
    if (it == index_.end()) return;
    auto sv = get_scroll_view(*it->second);
    if (!sv) return;
    if (auto* vls = get_vlist_state(*it->second); vls && vls->viewport_h.raw() <= 0.f) {
        vls->row_wanted = row_index;
        return;
    }

    DY row_top{static_cast<float>(row_index) * row_h.raw()};
    DY max_off = max_scroll(sv->content_h, sv->viewport_h);
    DY new_offset = reveal_row_offset(row_top, row_h, sv->offset, sv->viewport_h, max_off);
    if (new_offset.raw() != sv->offset.raw())
        scroll_to(container_id, new_offset);
}

void WidgetTree::dispatch(WidgetId id, const InputEvent& ev) {
    if (auto it = index_.find(id); it != index_.end() && is_enabled(*it->second)) {
        it->second->on_input.emit(ev);
        track_popup(*it->second);
    }
}

void WidgetTree::close_popup() {
    if (auto it = index_.find(popup_owner()); it != index_.end()) {
        WidgetNode& n = *it->second;
        n.popup_area.reset();
        n.popup_opened_from.reset();
        n.popup_more.clear();
        n.dirty = true;
        if (auto* ts = get_table_state(n))   // its overlay is the header and its state the table's own
            cancel_choice(*ts);
        else {
            n.overlay_draws.clear();
            n.edit_state.reset();   // the owner's open/highlight state, as close_overlays does
        }
    }
    if (!popup_stack_.empty()) popup_stack_.pop_back();
}

void WidgetTree::close_table_choice(WidgetId id) {
    auto it = index_.find(id);
    auto* ts = it == index_.end() ? nullptr : get_table_state(*it->second);
    if (!ts || !ts->choosing) return;
    cancel_choice(*ts);
    it->second->popup_area.reset();
    it->second->popup_opened_from.reset();
    it->second->dirty = true;
    drop_closed_popups();
}

[[nodiscard]] std::optional<WidgetId> WidgetTree::menu_neighbour(WidgetId from, int dir) const {
    auto parent = parent_map_.find(from);
    if (parent == parent_map_.end()) return std::nullopt;
    auto pit = index_.find(parent->second);
    if (pit == index_.end()) return std::nullopt;
    std::vector<WidgetId> bar;
    for (const auto& c : pit->second->children)
        if (c.opens_menu) bar.push_back(c.id);
    auto at = std::ranges::find(bar, from);
    if (at == bar.end()) return std::nullopt;
    auto i = (at - bar.begin()) + dir;
    if (i < 0 || i >= static_cast<std::ptrdiff_t>(bar.size())) return std::nullopt;
    return bar[static_cast<size_t>(i)];
}

[[nodiscard]] const WidgetNode& WidgetTree::container_at(const WidgetNode& n, Point p) const {
    for (const auto& c : n.children)
        if (c.is_container && laid_out_rect(c).contains(p))
            return container_at(c, p);
    return n;
}

std::optional<WidgetId> WidgetTree::claimed(WidgetId hit, const input::InputEvent& ev) const {
    for (auto id = parent_of(hit); id; id = parent_of(*id))
        if (auto it = index_.find(*id); it != index_.end() && it->second->claims)
            if (auto to = it->second->claims(ev)) return to;
    return std::nullopt;
}

[[nodiscard]] std::optional<WidgetId> WidgetTree::context_menu_for(std::optional<WidgetId> hit, Point p) const {
    const WidgetNode* popup = open_content_popup();   // what is under it opens nothing
    const WidgetId top = popup ? popup->children.front().id : root_.id;
    WidgetId current = hit.value_or(container_at(root_, p).id);
    if (popup && current == popup->id) current = container_at(popup->children.front(), p).id;   // the card's own ground
    while (true) {
        if (auto it = index_.find(current); it != index_.end())
            for (const auto& c : it->second->children)
                if (c.context_menu) return c.id;
        if (current == top || current == root_.id) return std::nullopt;
        auto parent = parent_map_.find(current);
        current = parent != parent_map_.end() ? parent->second : root_.id;
    }
}

void WidgetTree::refresh_popup_owner() {
    auto it = index_.find(popup_owner());
    if (popup_owner() == 0 || it == index_.end()) return;
    if (it->second->dirty && it->second->record) it->second->record(*it->second);
}

void WidgetTree::release_closed_popup() {
    refresh_popup_owner();
    auto it = index_.find(popup_owner());
    if (popup_owner() != 0 && it != index_.end() && !it->second->popup_area) close_popup();
}

// The first menu of that letter in the window: one under a hidden node has nowhere to open.
static const WidgetNode* shown_menu(const WidgetNode& node, std::int32_t key) {
    if (is_hidden(node)) return nullptr;
    if (!node.is_container) return node.opens_menu && node.mnemonic_key && node.mnemonic_key() == key ? &node : nullptr;
    for (const auto& c : node.children)
        if (const auto* menu = shown_menu(c, key)) return menu;
    return nullptr;
}

[[nodiscard]] std::optional<WidgetId> WidgetTree::menu_for_key(const KeyPress& kp) const {
    for (const auto letter : menu_detail::mnemonics_of(kp))
        if (const auto* menu = letter == 0 ? nullptr : shown_menu(root_, letter)) return menu->id;
    return std::nullopt;
}

void WidgetTree::set_system_menu_bar(bool on) {
    if (std::exchange(system_menu_bar_, on) == on) return;
    for (auto id : menu_bars_)
        if (auto it = index_.find(id); it != index_.end()) {
            it->second->in_system_bar = on;
            mark_relayout(*it->second);
        }
}

void WidgetTree::set_title_band(std::optional<TitleBand> band) {
    if (std::exchange(title_band_, band) != band) mark_relayout(root_);
}

static float right_edge(const LayoutNode& node) {
    float right = node.children.empty() && node.kind != LayoutNode::Kind::Spacer
                ? node.allocated.origin.x.raw() + node.allocated.extent.w.raw() : 0.f;
    for (const auto& c : node.children) right = std::max(right, right_edge(c));
    return right;
}

// How far above the window's top the page starts, so that its menu bar lies in the title bar.
Height WidgetTree::lift_menus(LayoutNode& page, Width w) {
    title_menus_.reset();
    if (!title_band_ || page.kind != LayoutNode::Kind::Column) return Height{0};
    const auto first = std::ranges::find_if(root_.children, [](const WidgetNode& c) { return !is_hidden(c); });
    if (first == root_.children.end() || !first->menu_bar) return Height{0};
    const auto bar = std::ranges::find(page.children, first->id, &LayoutNode::id);
    if (bar == page.children.end()) return Height{0};
    const float bar_h = bar->hint.preferred;
    const float lift = (title_band_->height.raw() + bar_h) / 2.f;   // centred in the title bar
    layout_arrange(*bar, Rect{Point{X{0}, Y{-lift}}, Size{w, Height{bar_h}}});
    const float right = right_edge(*bar);
    if (right > w.raw() - title_band_->kept_free.raw()) return Height{0};
    title_menus_ = {first->id, right};
    return Height{lift};
}

// The window draws nothing of the page over its title bar: the menus there go in a list of their own.
void WidgetTree::emit_title_bar(SceneSnapshot& snap) const {
    if (!title_menus_) return;
    snap.menus_right = title_menus_->right;
    for (auto i : snap.z_order) {
        if (!within(snap.geometry[i].first, title_menus_->id)) continue;
        DrawList moved = *snap.draw_lists[i];
        layout_detail::translate_draw_list(moved, DX{0}, DY{title_band_->height.raw()});
        std::ranges::move(moved.commands, std::back_inserter(snap.title_bar.commands));
    }
}

std::vector<MenuBarMenu> WidgetTree::menu_bar() const {
    // A dialog over the window takes every click: the menus behind it are greyed.
    const auto* popup = popup_node();
    const bool blocked = popup && popup->popup_modal;
    std::vector<MenuBarMenu> out;
    const auto collect = [&](auto& self, const WidgetNode& n, bool enabled) -> void {
        enabled = enabled && is_enabled(n);
        if (n.menu) {
            const auto& m = n.menu->get();
            out.push_back({n.id, menu_text(m.title), m.items, enabled});
        }
        for (const auto& c : n.children)
            if (!is_hidden(c)) self(self, c, enabled);
    };
    for (auto id : menu_bars_)
        if (auto it = index_.find(id); it != index_.end() && !(it->second->visible && !it->second->visible()))
            collect(collect, *it->second, !blocked);
    return out;
}

void WidgetTree::choose_menu_item(const MenuChoice& choice) {
    const auto menus = menu_bar();
    if (std::ranges::any_of(menus, [&](const MenuBarMenu& m) { return m.id == choice.menu && m.enabled; }))
        dispatch(choice.menu, choice);
}

void WidgetTree::drop_closed_popups() {
    while (!popup_stack_.empty()) {
        auto it = index_.find(popup_stack_.back());
        if (it != index_.end() && it->second->popup_area) return;
        popup_stack_.pop_back();
    }
}

void WidgetTree::adopt_popup_in(WidgetNode& node) {
    if (node.layout_reusable) return;   // no popup in a kept subtree (link_layout_cache)
    if (node.popup_area && node.id != 0 && !in_popup_stack(node.id) && adopts(node)) {
        if (!nested_in_top(node.id)) close_popup();   // a modal popup over a plain one
        popup_stack_.push_back(node.id);
    }
    for (auto& c : node.children) adopt_popup_in(c);
}

void WidgetTree::track_popup(const WidgetNode& n) {
    if (n.popup_area) {
        if (in_popup_stack(n.id)) return;
        while (!popup_stack_.empty() && !within(n.id, popup_stack_.back())) popup_stack_.pop_back();
        popup_stack_.push_back(n.id);
    } else if (popup_owner() == n.id) {
        popup_stack_.pop_back();
    }
}

void WidgetTree::flip_visual_flag(WidgetId id, bool WidgetVisualState::* flag, bool value) {
    if (id == 0) return;
    if (auto it = index_.find(id); it != index_.end() && (!value || is_enabled(*it->second))) {
        it->second->visual_state.*flag = value;
        it->second->dirty = true;
    }
}

void WidgetTree::update_hover(std::optional<WidgetId> id) {
    WidgetId new_id = id.value_or(0);
    if (new_id == hovered_id_) return;
    const WidgetId left = std::exchange(hovered_id_, new_id);
    flip_visual_flag(left, &WidgetVisualState::hovered, false);
    flip_visual_flag(hovered_id_, &WidgetVisualState::hovered, true);
    tell_canvas_pointer_left(left);
}

// Last: what listens to a canvas may rebuild the tree.
void WidgetTree::tell_canvas_pointer_left(WidgetId id) {
    if (auto it = index_.find(id); it != index_.end() && it->second->layout_kind == LayoutKind::Canvas)
        dispatch(id, input::MouseLeave{});
}

std::string WidgetTree::declared_tooltip(const void* field) const {
    if (const auto tip = field_tooltips_.find(field); tip != field_tooltips_.end()) return tip->second;
    for (const auto& [owner, find] : tooltip_sources_)
        if (auto tip = find(field); !tip.empty()) return tip;
    return {};
}

std::optional<WidgetTree::TooltipHit> WidgetTree::tooltip_resolve(WidgetId from, Point window_point) const {
    WidgetId id = from;
    while (id != 0) {
        auto it = index_.find(id);
        if (it == index_.end()) break;
        const auto& n = *it->second;
        Point local = ui::place_of(n).to_local(window_point);
        if (n.tooltip_at) {
            auto text = n.tooltip_at(n, local);
            if (!text.empty()) return TooltipHit{id, std::move(text)};
        }
        if (auto text = n.tooltip_live ? n.tooltip_live() : n.tooltip; !text.empty()) return TooltipHit{id, std::move(text)};
        if (!n.cut_text.empty()) return TooltipHit{id, n.cut_text};
        id = parent_of(id).value_or(0);
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<TooltipState::clock::time_point> WidgetTree::next_wake() const {
    auto wake = tooltip_wake();
    if (rest_due_ && (!wake || *rest_due_ < *wake)) wake = rest_due_;
    auto earliest = [&](auto& self, const WidgetNode& n) -> void {
        if (n.redraw_at && (!wake || *n.redraw_at < *wake)) wake = n.redraw_at;
        for (auto& c : n.children) self(self, c);
    };
    earliest(earliest, root_);
    return wake;
}

void WidgetTree::tick(TooltipState::clock::time_point now) {
    tick_tooltip(now);
    if (rest_due_ && *rest_due_ <= now) {
        rest_due_.reset();
        if (auto it = index_.find(resting_id_); it != index_.end() && it->second->on_rest) {
            auto run = it->second->on_rest;   // a copy: it may rebuild what holds it
            run();
        }
    }
    auto due = [&](auto& self, WidgetNode& n) -> void {
        if (n.redraw_at && *n.redraw_at <= now) {   // its record() sets the next one
            if (const auto part = std::exchange(n.to_reveal, std::nullopt))
                reveal(n, DY{part->origin.y.raw()}, part->extent.h);
            n.dirty = true;
            n.redraw_at.reset();
            if (n.bring_until) {
                reveal(n, DY{0}, whole);
                if (now < *n.bring_until) n.redraw_at = now + brings_every;
                else n.bring_until.reset();
            }
        }
        for (auto& c : n.children) self(self, c);
    };
    due(due, root_);
}

namespace {
// The on_outside of the containers that `pick` chooses, copied first: running one may rebuild
// the very containers walked.
template <typename Pick>
std::vector<std::function<void(WidgetId)>> outside_calls(const WidgetNode& n, Pick&& pick) {
    std::vector<std::function<void(WidgetId)>> calls;
    auto walk = [&](auto& self, const WidgetNode& at) -> void {
        if (at.on_outside && pick(at.id)) calls.push_back(at.on_outside);
        for (auto& c : at.children) self(self, c);
    };
    walk(walk, n);
    return calls;
}
} // namespace

void WidgetTree::notify_outside(WidgetId target) {
    for (auto& call : outside_calls(root_, [&](WidgetId id) { return target == 0 || !within(target, id); }))
        call(target);
}

std::vector<std::function<void(int)>> WidgetTree::told_of_press(WidgetId target) const {
    std::vector<std::function<void(int)>> calls;
    for (std::optional<WidgetId> at = target; at && *at != 0; at = parent_of(*at))
        if (auto it = index_.find(*at); it != index_.end() && it->second->on_press) calls.push_back(it->second->on_press);
    return calls;
}

bool WidgetTree::dismiss_focused() {
    if (focused_id_ == 0) return false;
    auto calls = outside_calls(root_, [&](WidgetId id) { return within(focused_id_, id); });
    for (auto& call : calls) call(0);
    if (!calls.empty()) clear_focus();   // what held it is going: keys must not go on typing into it
    return !calls.empty();
}

void WidgetTree::hover_rest(WidgetId hovered, TooltipState::clock::time_point now) {
    resting_id_ = 0;
    rest_due_.reset();
    for (std::optional<WidgetId> at = hovered; at && *at != 0; at = parent_of(*at))
        if (auto it = index_.find(*at); it != index_.end() && it->second->on_rest) {
            resting_id_ = *at;
            rest_due_ = now + std::chrono::milliseconds{400};
            return;
        }
}

[[nodiscard]] CursorShape WidgetTree::desired_cursor() const {
    if (dragging()) return drag_->target != 0 ? CursorShape::Default : CursorShape::NotAllowed;
    WidgetId active = captured_id_ != 0 ? captured_id_ : hovered_id_;
    if (active == 0) return CursorShape::Default;
    auto it = index_.find(active);
    return it != index_.end() && is_enabled(*it->second) ? it->second->visual_state.cursor : CursorShape::Default;
}

void WidgetTree::begin_scrollbar_drag(WidgetId id, Y mouse_y) {
    auto it = index_.find(id);
    if (it == index_.end()) return;
    auto sv = get_scroll_view(*it->second);
    if (!sv || sv->content_h.raw() <= sv->viewport_h.raw()) return;
    scrollbar_drag_ = ScrollbarDrag{
        .scroll_id = id,
        .anchor_y = mouse_y,
        .anchor_offset = sv->offset,
        .viewport_h = sv->viewport_h,
        .content_h = sv->content_h,
        .thumb_h = scrollbar::thumb_height(sv->viewport_h, sv->content_h),
        .scale = it->second->view_scale,
    };
    captured_id_ = id;
    captured_button_ = input::buttons::left;
}

void WidgetTree::update_scrollbar_drag(Y mouse_y) {
    if (scrollbar_drag_.scroll_id == 0) return;
    if (auto offset = scrollbar_drag_offset(scrollbar_drag_, mouse_y))
        scroll_to(scrollbar_drag_.scroll_id, *offset);
}

void WidgetTree::begin_split_drag(WidgetId container_id, size_t handle_index, float pos) {
    auto it = index_.find(container_id);
    if (it == index_.end()) return;
    if (std::ranges::any_of(it->second->children, [](const WidgetNode& c) { return is_hidden(c); })) return;
    auto& ss = engage_split(*it->second);
    if (handle_index + 1 >= ss.pane_sizes.size()) return;
    split_drag_ = SplitDrag{
        .container_id = container_id,
        .handle_index = handle_index,
        .anchor = pos,
        .orig_before = ss.pane_sizes[handle_index],
        .orig_after = ss.pane_sizes[handle_index + 1],
    };
}

void WidgetTree::update_split_drag(float pos) {
    if (split_drag_.container_id == 0) return;
    auto it = index_.find(split_drag_.container_id);
    if (it == index_.end()) return;
    auto* ss = it->second->find_state<SplitState>();
    if (!ss) return;
    auto [before, after] = split_drag_sizes(split_drag_, pos);
    ss->pane_sizes[split_drag_.handle_index] = before;
    ss->pane_sizes[split_drag_.handle_index + 1] = after;
    set_dirty(split_drag_.container_id);
}

void WidgetTree::end_split_drag() {
    if (auto it = index_.find(split_drag_.container_id); it != index_.end() && it->second->split_changed)
        if (auto* ss = it->second->find_state<SplitState>())
            it->second->split_changed(ss->pane_sizes);
    split_drag_ = {};
}

void WidgetTree::set_focused(WidgetId id) {
    if (id == focused_id_ || !enabled(id) || !shown(id)) return;
    if (std::find(focus_order_.begin(), focus_order_.end(), id) == focus_order_.end()) return;
    flip_visual_flag(focused_id_, &WidgetVisualState::focused, false);
    flip_visual_flag(focused_id_, &WidgetVisualState::focus_visible, false);
    focused_id_ = id;
    flip_visual_flag(focused_id_, &WidgetVisualState::focused, true);
    flip_visual_flag(focused_id_, &WidgetVisualState::focus_visible, focus_shown_);
    if (auto told = index_.at(id)->on_focused) told();   // a copy: it may rebuild what holds it
}

namespace {
bool has_one_line(const WidgetNode& n) {
    const Role role = n.access ? n.access().role : Role::GenericContainer;
    return role == Role::TextInput || role == Role::PasswordInput || role == Role::ComboBox;
}
}

void WidgetTree::focus_asked(WidgetId id, FocusAsk ask) {
    if (!index_.contains(id)) {   // being built: focused once the tree knows it
        if (ask >= focus_wanted_.ask) focus_wanted_ = {id, ask};
        return;
    }
    if (ask <= focus_ask_ && index_.contains(focused_id_)) return;
    set_focused(id);
    if (focused_id_ != id) return;
    focus_ask_ = std::max(focus_ask_, ask);
    reveal_focused();
    WidgetNode& node = *index_.at(id);
    if (has_one_line(node)) node.on_input.emit(KeyPress{keys::a, mods::ctrl});
}

void WidgetTree::show_focus(bool on) {
    focus_shown_ = on;
    flip_visual_flag(focused_id_, &WidgetVisualState::focus_visible, on);
}

[[nodiscard]] std::vector<WidgetId> WidgetTree::focus_ring() const {
    const WidgetNode* p = open_content_popup();
    std::vector<WidgetId> ring;
    const auto tabs_to = [this](WidgetId id) { return index_.at(id)->focus_policy == FocusPolicy::tab_and_click; };
    for (WidgetId id : focus_order_)
        if ((!p || within(id, p->id)) && enabled(id) && tabs_to(id) && shown(id)) ring.push_back(id);
    return ring;
}

bool WidgetTree::shown(WidgetId id) const {
    if (auto it = index_.find(id); it != index_.end() && is_hidden(*it->second)) return false;
    // Not `auto parent = ...` as the condition: GCC 14's ASan flags its read in the step.
    WidgetId child = id;
    for (auto parent = parent_of(child); parent; child = *parent, parent = parent_of(child)) {
        if (is_hidden(*index_.at(*parent))) return false;
        const WidgetNode* p = index_.at(*parent);
        if (!p->layer_places) continue;
        auto at = std::ranges::find(p->children, child, &WidgetNode::id) - p->children.begin();
        if (widget_detail::layer_hidden(p->layer_places(), static_cast<std::size_t>(at))) return false;
    }
    return true;
}

// The first of `order` after `from` (before it when `dir` < 0) that is in `ring`, wrapping
// around; from a widget not in `order`, the ring's first (last).
static WidgetId next_in_ring(const std::vector<WidgetId>& order, const std::vector<WidgetId>& ring,
                             WidgetId from, int dir) {
    const auto at = std::ranges::find(order, from);
    if (at == order.end()) return dir > 0 ? ring.front() : ring.back();
    const auto n = static_cast<std::ptrdiff_t>(order.size());
    const auto start = at - order.begin();
    for (std::ptrdiff_t k = 1; k <= n; ++k) {
        const WidgetId id = order[static_cast<std::size_t>(((start + dir * k) % n + n) % n)];
        if (std::ranges::contains(ring, id)) return id;
    }
    return ring.front();
}

// From a widget focused by a click but not by Tab (a board), Tab goes on from its place in the
// tree: the focus order lists content built later (a board's) after the rest.
void WidgetTree::step_focus(int dir) {
    show_focus(true);
    auto ring = focus_ring();
    if (ring.empty()) return;
    auto it = std::ranges::find(ring, focused_id_);
    if (it == ring.end()) {
        std::vector<WidgetId> in_tree;
        widget_detail::for_each_node(root_, [&](const WidgetNode& n) { in_tree.push_back(n.id); });
        set_focused(next_in_ring(in_tree, ring, focused_id_, dir));
        return reveal_focused();
    }
    auto i = static_cast<std::ptrdiff_t>(it - ring.begin()) + dir;
    auto n = static_cast<std::ptrdiff_t>(ring.size());
    set_focused(ring[static_cast<std::size_t>((i % n + n) % n)]);
    reveal_focused();
}

// Where the last layout put it: each scroll area around it moves as little as shows it.
void WidgetTree::reveal_focused() {
    if (const auto found = index_.find(focused_id_); found != index_.end())
        reveal(*found->second, DY{0}, found->second->arranged_extent.h);
}

void WidgetTree::reveal(const WidgetNode& widget, DY from, Height tall) {
    float y = widget.absolute_y.raw() + from.raw() * widget.view_scale;
    for (auto id = parent_of(widget.id); id; id = parent_of(*id)) {
        const auto it = index_.find(*id);
        auto* area = it == index_.end() ? nullptr : it->second->find_state<ScrollState>();
        if (!area || area->viewport_h.raw() <= 0.f) continue;
        const float scale = it->second->view_scale;
        const DY top{(y - it->second->absolute_y.raw()) / scale + area->offset_y.raw()};
        const Height shown = tall == whole ? std::min(widget.arranged_extent.h, area->viewport_h) : tall;
        const DY offset = reveal_row_offset(top, shown, area->offset_y, area->viewport_h,
                                            max_scroll(area->content_h, area->viewport_h));
        if (offset == area->offset_y) continue;
        y -= (offset - area->offset_y).raw() * scale;
        scroll_to(*id, offset);
    }
}

bool WidgetTree::start_drag_at(Point p) {
    if (!drag_ || dragging()) return dragging();
    float dx = p.x.raw() - drag_->press.x.raw(), dy = p.y.raw() - drag_->press.y.raw();
    if (dx * dx + dy * dy < drag_threshold * drag_threshold) return false;
    auto it = index_.find(drag_->source);
    Point local{X{drag_->grab.dx.raw()}, Y{drag_->grab.dy.raw()}};   // where it was pressed, in it
    drag_->value = it != index_.end() ? it->second->drag.source(*it->second, local) : std::any{};
    if (!drag_->value.has_value()) {
        drag_.reset();
        return false;
    }
    set_pressed(drag_->source, false);   // the source lets go: no click on release
    tooltip_dirty_ = true;
    return true;
}

namespace {
// What a target is offered of a dragged value: of a CarryingDrag, its own part when it takes it,
// else what it carries.
[[nodiscard]] const std::any& offered(const WidgetNode& n, const std::any& value) {
    auto* both = std::any_cast<CarryingDrag>(&value);
    if (!both) return value;
    return n.drag.accepts && n.drag.accepts(both->own) ? both->own : both->carried;
}
}

[[nodiscard]] bool WidgetTree::takes(WidgetId id, const std::any& dragged) const {
    auto it = index_.find(id);
    if (it == index_.end() || !is_enabled(*it->second)) return false;
    const auto& n = *it->second;
    const std::any& value = offered(n, dragged);
    if (n.drag.accepts) return n.drag.accepts(value);
    return value.type() == typeid(std::string) && edits_text(n);
}

[[nodiscard]] bool WidgetTree::takes_at(WidgetId id, const std::any& value, Point p) const {
    auto it = index_.find(id);
    if (it == index_.end() || !it->second->drag.takes_at) return true;
    const DropArea* a = drop_area(id);
    return !a || it->second->drag.takes_at(offered(*it->second, value), drop_place_in(a->place(), p));
}

[[nodiscard]] WidgetId WidgetTree::claiming_drop_area(Point p, const std::any& value) const {
    for (auto& a : drop_areas_) {
        auto it = index_.find(a.id);
        if (it == index_.end() || !it->second->drag.claims || !a.visible.contains(p) || !takes(a.id, value)) continue;
        if (it->second->drag.claims(drop_place_in(a.place(), p))) return a.id;
    }
    return 0;
}

void WidgetTree::drop_outside() {
    if (!dragging()) return drag_.reset();
    auto d = std::move(*drag_);
    drag_.reset();
    tooltip_dirty_ = true;
    if (auto it = index_.find(d.source); it != index_.end() && it->second->drag.outside) it->second->drag.outside(d.value);
}

void WidgetTree::cancel_drag() {
    if (!dragging()) return drag_.reset();
    const auto d = std::move(*drag_);
    drag_.reset();
    tooltip_dirty_ = true;
    if (auto it = index_.find(d.source); it != index_.end() && it->second->drag.cancelled) it->second->drag.cancelled(d.value);
}

void WidgetTree::end_drag(std::optional<DropPlace> place) {
    if (!dragging()) {
        drag_.reset();
        return;
    }
    auto d = std::move(*drag_);
    drag_.reset();
    tooltip_dirty_ = true;
    if (!place || d.target == 0) return;
    auto it = index_.find(d.target);
    if (it == index_.end()) return;
    if (it->second->drag.slot) place->slot = it->second->drag.slot(*it->second, place->at);
    const std::any& value = offered(*it->second, d.value);
    if (it->second->drag.drop) it->second->drag.drop(value, *place);
    else if (value.type() == typeid(std::string))   // a text widget: typed in, as a drop from the OS
        drop_text(d.target, {place->at, std::any_cast<const std::string&>(value)});
}

void WidgetTree::drop_text(WidgetId id, const TextDrop& drop) {
    set_focused(id);
    dispatch(id, drop);
    dispatch(id, Paste{drop.text});
}

[[nodiscard]] bool WidgetTree::within(WidgetId id, WidgetId ancestor) const {
    for (WidgetId cur = id; cur != 0;) {
        if (cur == ancestor) return true;
        auto it = parent_map_.find(cur);
        cur = it == parent_map_.end() ? 0 : it->second;
    }
    return false;
}

[[nodiscard]] const WidgetNode* WidgetTree::open_content_popup() const {
    auto it = index_.find(popup_owner());
    if (popup_owner() == 0 || it == index_.end()) return nullptr;
    return it->second->popup_builder && !it->second->children.empty() ? it->second : nullptr;
}

std::unique_ptr<SceneSnapshot> WidgetTree::build_snapshot(float w, float h, uint64_t version) {
    auto snap = std::make_unique<SceneSnapshot>();
    build_snapshot(*snap, w, h, version);
    return snap;
}

void WidgetTree::build_snapshot(SceneSnapshot& out, float w, float h, uint64_t version) {
    last_built_version_ = version;
    building_ = true;
    changed_while_building_.clear();   // only this build's: clear_dirty keeps them dirty
    struct Built { bool& building; ~Built() { building = false; } } built{building_};
    auto build_start = std::chrono::steady_clock::now();
    auto window_colors = WindowColors{theme_.canvas_bg, theme_.chrome_bg, theme_.chrome_border,
                                      theme_.chrome_text, theme_.chrome_icon, theme_.chrome_close};
    // Counted before refresh_dirty() runs record() -- record() never touches the
    // dirty flag itself (only clear_dirty(), called by the caller after publish,
    // does), so this reflects exactly what changed since the last publish.
    assert(widget_detail::marks_consistent(root_) && "a widget node was put in the tree without adopt()");
    std::size_t dirty_widgets;
    {
        PRISM_PROFILE_SCOPE("record dirty");
        dirty_widgets = count_dirty(root_);
        refresh_dirty(root_);
        materialize_all_virtual_lists(root_);
    }

    if (const auto wanted = std::exchange(focus_wanted_, {}); index_.contains(wanted.id)) focus_asked(wanted.id, wanted.ask);
    if (focused_id_ != 0 && !shown(focused_id_)) clear_focus();   // its layer closed under it
    std::optional<PopupLayout> popup;   // the open popup's content, laid out by do_layout
    bool viewport_moved = false;   // a list's viewport, which its rows were materialized for
    std::size_t layout_kept = 0;
    // The first layout of a publish keeps what it can of the last publish's; a second one
    // (a viewport or a wrapped label changed) builds everything again.
    bool keep_layout = last_layout_.has_value();
    auto do_layout = [&] {
        LayoutNode layout;
        assert(root_.layout_kind != LayoutKind::Spacer);
        layout.kind = (root_.layout_kind == LayoutKind::Row)
            ? LayoutNode::Kind::Row : LayoutNode::Kind::Column;
        layout.id = root_.id;
        layout.source = &root_;
        layout.theme = &theme_;
        layout.spacing = widget_detail::stack_spacing(root_, &theme_);
        layout.frame = root_.frame;   // the margin of a window of controls (page_of_controls)
        layout.form = root_.form;   // a lone top-level form hoisted into the root (finalize)
        // ViewBuilder::finalize() hoists a lone top-level Row/Column into
        // root_ itself (see its id-adoption comment), so this root layout
        // node is built by hand here rather than via build_layout()'s
        // Row/Column branch -- it needs the same split_sizes read as that
        // branch, or an engaged split on the sole top-level container
        // would silently never apply.
        if (auto* ss = root_.find_state<SplitState>(); ss && ss->engaged)
            layout.split_sizes = widget_detail::shown_pane_sizes(root_, ss->pane_sizes);
        layout_kept = 0;   // a later pass builds everything: only the last pass's count holds
        LayoutCacheCursor cursor{keep_layout ? &*last_layout_ : nullptr, 0, &layout_kept};
        keep_layout = false;
        bool root_splits = splits(root_);
        for (auto& c : root_.children) {
            link_layout_cache(c, cursor);
            if (root_splits) c.layout_reusable = false;
        }
        layout.children = std::move(spare_layout_children_);   // its capacity, from the last publish
        layout.children.clear();
        layout.children.reserve(root_.children.size());
        for (std::size_t i = 0; i < root_.children.size(); ++i)
            if (!widget_detail::orphan_handle(root_.children, i)) build_layout(root_.children[i], layout, /*keep=*/true);

        layout_measure(layout, LayoutAxis::Vertical);
        const Height lift = lift_menus(layout, Width{w});
        layout_arrange(layout, {Point{X{0}, Y{-lift.raw()}}, Size{Width{w}, Height{h} + lift}});
        viewport_moved = update_scroll_state(layout);
        viewport_moved |= update_split_state(layout);   // panes resized: the layout is stale
        drop_areas_.clear();
        collect_drop_areas(layout, DY{0}, std::nullopt, drop_areas_);
        popup = layout_popup(root_, layout, Size{Width{w}, Height{h}}, theme_);
        popup_card_ = popup ? std::optional{popup->card} : std::nullopt;
        if (popup) viewport_moved |= popup->viewport_moved;
        return layout;
    };

    std::size_t layout_passes = 1;
    LayoutNode layout;
    {
        PRISM_PROFILE_SCOPE("layout");
        layout = do_layout();

        // Tables and virtual lists depend on viewport sizes set by update_scroll_state,
        // itself only known after this arrange pass -- on the first frame (or any real
        // resize) they were materialized against a stale/zero viewport, producing wrong
        // cell positions. Re-materialize and re-layout only when a viewport actually
        // changed, not on any unrelated dirty flag elsewhere in the tree: every publish
        // that touches a VirtualList/Table freshly rebinds its visible rows (marking them
        // dirty regardless of whether their viewport moved), so gating on check_dirty()
        // reran this whole second pass on every single publish for any app using one.
        // A split's first layout uses its stored sizes, then fits them to its space; one nested in
        // another can only fit once its parent has. Each level takes a pass, hence the loop.
        constexpr int kMaxSettlePasses = 4;
        for (int pass = 0; viewport_moved && pass < kMaxSettlePasses; ++pass) {
            materialize_all_virtual_lists(root_);
            layout = do_layout();
            ++layout_passes;
        }

        // A widget whose height follows its width (a wrapped label) learns its height only
        // once placed: lay out again with it, so it shows right in this frame, not the next.
        if (update_canvas_bounds(layout, Size{Width{w}, Height{h}})) {
            layout = do_layout();
            ++layout_passes;
            update_canvas_bounds(layout, Size{Width{w}, Height{h}});
        }
        if (popup && update_canvas_bounds(popup->content, Size{Width{w}, Height{h}})) {
            popup = layout_popup(root_, layout, Size{Width{w}, Height{h}}, theme_);
            popup_card_ = popup->card;
            update_canvas_bounds(popup->content, Size{Width{w}, Height{h}});
        }
    }
    adopt_popup(root_);
    if (keep_rects_) {
        rects_.clear();
        widget_detail::keep_rects_into(layout, rects_);
    }

    out.clear();
    SceneSnapshot* snap = &out;
    snap->version = version;
    snap->window = window_colors;
    snap->draws_unseen = draws_unseen_;
    snap->viewport = Size{Width{w}, Height{h}};
    {
        PRISM_PROFILE_SCOPE("flatten");
        layout_flatten(layout, *snap);
        resolve_clips(*snap, clip_scratch_);
        if (popup) flatten_popup(*popup, *snap, theme_);
        emit_title_bar(*snap);
    }
    draw_overlays(*snap);

    snap->dirty_widget_count = dirty_widgets;
    snap->layout_pass_count = layout_passes;
    snap->layout_nodes_reused = layout_kept;
    snap->draw_command_count = snap->overlay.size();
    snap->approx_bytes = snap->overlay.approx_bytes();
    for (auto& dl : snap->draw_lists) {
        snap->draw_command_count += dl->size();
        snap->approx_bytes += dl->approx_bytes();
    }
    const auto build_end = std::chrono::steady_clock::now();
    snap->build_time_ms = std::chrono::duration<double, std::milli>(
        build_end - build_start).count();
    snap->built_at = build_end;
    if (last_layout_) {
        // The old root's children were moved out into the new layout where reused: keep the
        // vector's capacity for the next publish's root.
        last_layout_->children.clear();
        spare_layout_children_ = std::move(last_layout_->children);
    }
    last_layout_ = std::move(layout);
    tell_widths();
}

// What floats above the frame: the debug highlight, the blocks' outlines, a tooltip or a started
// shortcut, and the drag in progress.
void WidgetTree::draw_overlays(SceneSnapshot& snap) {
    if (highlight_id_) {
        for (auto& [id, rect] : snap.geometry) {
            if (id == *highlight_id_) {
                snap.overlay.rect_outline(rect, Color::rgba(255, 140, 0), 2.0f);
                break;
            }
        }
    }
    if (show_blocks_) draw_block_outlines(root_, snap);
    if (popup_owner() != 0) tooltip_ = tooltip_dismissed(tooltip_);   // e.g. a dialog the app opened
    if (shortcut_started() && popup_owner() == 0) {
        const Point bottom{X{snap.viewport.w.raw() / 2.f}, Y{snap.viewport.h.raw()}};
        draw_tooltip(snap.overlay, shortcut_text(shortcut_start_) + ", then…", bottom, snap.viewport, theme_);
    }
    if (tooltip_.shown) {
        if (auto hit = tooltip_resolve(tooltip_.target, tooltip_.pointer); hit && !hit->text.empty() && hit->text == tooltip_text_)
            draw_tooltip(snap.overlay, hit->text, tooltip_.pointer, snap.viewport, theme_);
    }
    if (dragging()) draw_drag(snap);
}

namespace {
// Whether to tell `width`: it changed, and is not the other end of a swing its own telling keeps going, frame after frame.
bool news(WidthWatch& w, float width) {
    constexpr int most_swings = 6;
    if (width == w.told) {
        w.swings = 0;
        return false;
    }
    w.swings = width == w.before ? w.swings + 1 : 0;
    if (w.swings > most_swings) return false;
    w.before = std::exchange(w.told, width);
    return true;
}
} // namespace

// Still inside the build: what the callbacks change is dirty for the next frame, not for this one.
void WidgetTree::tell_widths() {
    for (const WidgetId id : std::vector<WidgetId>{width_watched_}) {
        const auto it = index_.find(id);
        if (it == index_.end() || is_hidden(*it->second)) continue;
        const auto watch = it->second->width_watch;   // a copy: the callback may rebuild what holds it
        const float width = std::round(it->second->arranged_extent.w.raw());
        if (width > 0.f && news(*watch, width)) watch->tell(width);
    }
}

void WidgetTree::collect_drains(const Node& node) {
    if (node.drain_fn)
        drain_callbacks_.push_back(node.drain_fn);
    if (node.bind_waker_fn)
        waker_binders_.push_back(node.bind_waker_fn);
    for (const auto& child : node.children)
        collect_drains(child);
}

namespace {
// The action is run from a copy: it may rebuild what holds it.
ShortcutMatch run_key_action(const std::vector<KeyAction>& actions, Shortcut pressed) {
    const auto matched = [&](ShortcutMatch wanted) {
        return std::ranges::find(actions, wanted, [&](const KeyAction& a) { return match(a.keys, pressed); });
    };
    if (const auto whole = matched(ShortcutMatch::Whole); whole != actions.end()) {
        const auto run = whole->run;
        if (run) run();
        return ShortcutMatch::Whole;
    }
    return matched(ShortcutMatch::Started) != actions.end() ? ShortcutMatch::Started : ShortcutMatch::None;
}
} // namespace

void WidgetTree::show(Node& described, Edges edges) {
    collect_drains(described);
    if (edges == Edges::page && page_of_controls(described)) described.frame = Framing{.look = FrameLook::Page};
    build_widget_node(described, root_);
    propagate_theme(root_);
    connect_dirty(described, root_);
    build_index(root_);
    for (auto& c : root_.children) adopt(root_, c);
    clear_dirty();
}

std::optional<Rect> WidgetTree::rect_of(const void* shown) const {
    for (const auto& [id, wn] : index_)
        if (wn->shows == shown)
            if (auto r = rects_.find(id); r != rects_.end()) return r->second;
    return std::nullopt;
}

void WidgetTree::build_widget_node(Node& node, WidgetNode& wn) {
    if (auto kept = parked_.find(node.keep_key); !node.keep_key.empty() && kept != parked_.end()) {
        wn = std::move(kept->second);   // the widgets built before, state and all
        parked_.erase(kept);
        wn.reused = true;
        mark_all_dirty_impl(wn);   // redrawn at their new size
        return;
    }
    wn.id = node.id;
    wn.layout_kind = node.layout_kind;
    wn.spacer_size = node.spacer_size;
    wn.theme = &theme_;
    wn.name = node.name;
    wn.tooltip = node.tooltip;
    wn.tooltip_live = node.tooltip_live;
    wn.in_code = node.in_code;
    wn.shows = node.shows;
    wn.flows_through = node.flows_through;
    wn.frame = node.frame;
    wn.frame_now = node.frame_now;
    wn.flush = node.flush;
    wn.menu_bar = node.menu_bar;
    if (node.menu_bar) {
        std::erase_if(menu_bars_, [this](WidgetId id) { return !index_.contains(id); });   // rebuilt since
        menu_bars_.push_back(node.id);
    }
    wn.in_system_bar = node.menu_bar && system_menu_bar_;
    wn.form = node.form;
    wn.focus_on_open = node.focus_on_open;
    wn.popup_builder = node.popup_builder;
    wn.drag = node.drag;
    wn.row_drag = node.row_drag;
    wn.build_content = node.build_content;
    wn.content_stale = node.content_stale;
    wn.layer_places = node.layer_places;
    wn.layers_at = node.layers_at;
    wn.board_places = node.board_places;
    wn.board_under = node.board_under;
    wn.board_scale = node.board_scale;
    wn.claims = node.claims;
    wn.on_outside = node.on_outside;
    wn.on_rest = node.on_rest;
    wn.on_press = node.on_press;
    if (node.on_width) {
        wn.width_watch = std::make_shared<WidthWatch>(node.on_width);
        std::erase_if(width_watched_, [this](WidgetId id) { return !index_.contains(id); });   // rebuilt since
        width_watched_.push_back(node.id);
    }
    if (node.key_actions) {
        wn.shortcuts_need_focus = true;
        wn.try_shortcut = [actions = node.key_actions](Shortcut pressed, WidgetNode&) { return run_key_action(actions(), pressed); };
    }
    wn.board_over = node.board_over;
    wn.keep_key = node.keep_key;
    wn.when_empty = node.when_empty;
#ifdef PRISM_DEBUG_TOOLS_ENABLED
    wn.debug_name = node.debug_name;
#endif
    wn.block = node.block;
    build_widget_kind(node, wn);
    if (!node.enablers.empty()) make_disableable(wn, node.enablers);
    if (!node.visibles.empty()) make_visible_while(wn, node.visibles);
    if (node.split_get) restore_split(node, wn);
}

void WidgetTree::restore_split(const Node& node, WidgetNode& wn) {
    wn.split_changed = node.split_set;
    auto sizes = node.split_get();
    auto panes = std::ranges::count_if(node.children, [](const Node& c) { return c.layout_kind != LayoutKind::Handle; });
    bool usable = std::ssize(sizes) == panes && std::ranges::all_of(sizes, [](float s) { return s > 0.f; });
    if (usable) wn.set_state(SplitState{.engaged = true, .pane_sizes = std::move(sizes)});
}

void WidgetTree::build_widget_kind(Node& node, WidgetNode& wn) {
    if (node.is_leaf) {
        wn.is_container = false;
        if (node.build_widget)
            node.build_widget(wn);
        if (node.layout_kind == LayoutKind::Canvas) {
            wn.canvas_min_width = node.canvas_min_width;
            wn.canvas_min_height = node.canvas_min_height;
            wn.canvas_text_height = node.canvas_text_height;
        }
    } else {
        wn.is_container = true;
        wn.canvas_min_width = node.canvas_min_width;
        wn.canvas_min_height = node.canvas_min_height;
        if (node.layout_kind == LayoutKind::Scroll) {
            ScrollState ss;
            ss.scrollbar = node.scroll_bar_policy;
            ss.event_policy = node.scroll_event_policy;
            ss.max_height = node.scroll_max_height;
            wn.set_state(ss);
            if (node.build_widget)
                node.build_widget(wn);  // Field<ScrollArea> overrides
        } else if (node.layout_kind == LayoutKind::VirtualList) {
            auto vls = std::make_shared<VirtualListState>();
            vls->item_count = ItemCount{node.vlist_item_count};
            vls->event_policy = node.scroll_event_policy;
            vls->follow_tail = node.vlist_follow_tail;
            vls->fit_rows = node.vlist_fit_rows;
            if (node.vlist_bind_row) vls->bind_row = node.vlist_bind_row;
            if (node.vlist_unbind_row) vls->unbind_row = node.vlist_unbind_row;
            wn.set_state(vls);
            // Opt-in: vb.tree() and vb.list(...).selection() make the container itself take
            // the focus and the keys.
            if (node.build_widget)
                node.build_widget(wn);
        } else if (node.layout_kind == LayoutKind::Table && node.table_state) {
            node.table_state->event_policy = node.scroll_event_policy;
            wn.set_state(node.table_state);
            wn.focus_policy = FocusPolicy::tab_and_click;
        } else if (node.layout_kind == LayoutKind::Tabs && node.tabs_state) {
            wn.set_state(node.tabs_state);
        }
        if (node.layout_kind != LayoutKind::VirtualList
            && node.layout_kind != LayoutKind::Table) {
            for (auto& child : node.children)
                build_widget_node(child, wn.children.emplace_back());
        }
    }
}

void WidgetTree::connect_set_dirty(WidgetNode& wn, const std::function<Connection(std::function<void()>)>& source) {
    if (!source) return;
    wn.connections.push_back(source([this, id = wn.id] { set_dirty(id); }));
}

void WidgetTree::draw_drag(SceneSnapshot& snap) const {
    const auto source = index_.find(drag_->source);
    if (source != index_.end() && source->second->drag.hint_targets) draw_drop_hints(snap);
    auto place = drag_->target ? input::find_widget_place(snap, drag_->target) : std::nullopt;
    if (const DropArea* area = drag_->target && !place ? drop_area(drag_->target) : nullptr) place = area->place();
    const std::optional<Rect> target_rect = place ? std::optional{place->rect} : std::nullopt;
    auto target = index_.find(drag_->target);
    if (place && target != index_.end()) {
        const auto& role = target->second->drag;
        if (!role.slot) {
            drag_draw::drop_marker(snap.overlay, place->rect, drag_->pointer, role, theme_.accent);
        } else {
            const Point local = drop_place_in(*place, drag_->pointer).at;
            const Rect marker = role.slot_marker(*target->second, role.slot(*target->second, local));
            snap.overlay.filled_rect(place->to_window(marker), theme_.accent);
        }
    }
    if (source != index_.end()) draw_dragged(snap, *source->second);
    if (target_rect && target != index_.end() && target->second->drag.zones)
        drag_draw::drop_guide(snap.overlay, *target_rect, drag_->pointer, target->second->drag, theme_.accent);
    else if (auto guide = guide_under_pointer())   // a group taking this only on its guide: show it
        drag_draw::drop_guide(snap.overlay, guide->second, drag_->pointer, index_.at(guide->first)->drag, theme_.accent,
                              /*buttons_only=*/true);
    if (auto* outer = edge_drop_container())
        if (auto rect = drop_area_rect(outer->id))
            drag_draw::edge_guide(snap.overlay, *rect, drag_->pointer, theme_.accent);
}

// What follows the pointer: the source's trail, or else the source (or the part dragged) faded.
void WidgetTree::draw_dragged(SceneSnapshot& snap, const WidgetNode& source) const {
    if (source.drag.trail) return source.drag.trail(snap.overlay, drag_->value, drag_->pointer);
    Point press{X{drag_->grab.dx.raw()}, Y{drag_->grab.dy.raw()}};
    auto area = source.drag.ghost_area ? source.drag.ghost_area(source, press) : std::nullopt;
    auto ghost = drag_draw::ghost(source.draws, area, drag_->pointer - drag_->grab);
    snap.overlay.commands.insert(snap.overlay.commands.end(), ghost.commands.begin(), ghost.commands.end());
}

// Every widget and drop area taking the dragged value, softly marked; not one taking it only
// at some places in it (DragRole::takes_at), which would be marked whole. Only their visible
// parts: the overlay is not clipped.
void WidgetTree::draw_drop_hints(SceneSnapshot& snap) const {
    const auto hinted = [&](WidgetId id) { return takes(id, drag_->value) && !index_.at(id)->drag.takes_at; };
    for (std::size_t i = 0; i < snap.geometry.size(); ++i)
        if (const WidgetId id = snap.geometry[i].first; id != 0 && hinted(id))
            if (const Rect seen = input::hit_area(snap, i); seen.extent.w.raw() > 0 && seen.extent.h.raw() > 0)
                drag_draw::hint(snap.overlay, seen, theme_.accent);
    for (auto& a : drop_areas_)
        if (hinted(a.id)) drag_draw::hint(snap.overlay, a.visible, theme_.accent);
}

// The innermost dock group under the pointer that takes the dragged value, but elsewhere in it
// (a floating card: on its guide only), so the guide shows where.
[[nodiscard]] std::optional<std::pair<WidgetId, Rect>> WidgetTree::guide_under_pointer() const {
    for (auto it = drop_areas_.rbegin(); it != drop_areas_.rend(); ++it) {
        auto n = index_.find(it->id);
        if (n != index_.end() && n->second->drag.zones && it->visible.contains(drag_->pointer) && takes(it->id, drag_->value)
            && !takes_at(it->id, drag_->value, drag_->pointer))
            return std::pair{it->id, it->rect};
    }
    return std::nullopt;
}

[[nodiscard]] const WidgetNode* WidgetTree::edge_drop_container() const {
    for (WidgetId id = drag_->target; id != 0;) {
        auto it = index_.find(id);
        if (it == index_.end()) return nullptr;
        if (it->second->drag.edge_zones) return it->second;
        auto up = parent_map_.find(id);
        id = up == parent_map_.end() ? 0 : up->second;
    }
    return nullptr;
}

void WidgetTree::redraw_all(WidgetNode& node) {
    widget_detail::for_each_node(node, [this](WidgetNode& n) {
        n.dirty = true;
        if (building_) changed_while_building_.push_back(n.id);
    });
}

void WidgetTree::connect_enablers(Node& node, WidgetNode& wn) {
    for (auto& e : node.enablers)
        wn.connections.push_back(e.subscribe([this, id = wn.id] {
            auto it = index_.find(id);
            if (it == index_.end()) return;
            // Its rows (a list's, a table's) draw with it: all of them redraw.
            redraw_all(*it->second);
            if (!enabled(id)) release_disabled(*it->second);
        }));
}

void WidgetTree::connect_visibles(Node& node, WidgetNode& wn) {
    for (auto& e : node.visibles)
        wn.connections.push_back(e.subscribe([this, id = wn.id] {
            auto it = index_.find(id);
            if (it == index_.end()) return;
            redraw_all(*it->second);
            if (is_hidden(*it->second)) release_disabled(*it->second);
        }));
}

void WidgetTree::connect_frame(Node& node, WidgetNode& wn) {
    for (auto& subscribe : node.frame_follows)
        wn.connections.push_back(subscribe([this, id = wn.id] {
            auto it = index_.find(id);
            if (it == index_.end()) return;
            it->second->dirty = true;
            if (building_) changed_while_building_.push_back(id);
        }));
    for (auto& subscribe : node.brings)
        wn.connections.push_back(subscribe([this, id = wn.id] {
            auto it = index_.find(id);
            if (it == index_.end()) return;
            const auto now = std::chrono::steady_clock::now();
            it->second->bring_until = now + brings_for;
            it->second->redraw_at = now + brings_every;
            it->second->dirty = true;
            if (building_) changed_while_building_.push_back(id);
        }));
}

void WidgetTree::release_disabled(WidgetNode& w) {
    widget_detail::for_each_node(w, [this](WidgetNode& n) {
        if (focused_id_ == n.id) clear_focus();
        if (captured_id_ == n.id) captured_id_ = 0;
        if (tooltip_.target == n.id) dismiss_tooltip();
        if (drag_ && drag_->source == n.id) end_drag(std::nullopt);
        if (split_drag_.container_id == n.id) split_drag_ = {};
        if (scrollbar_drag_.scroll_id == n.id) scrollbar_drag_ = {};
        n.visual_state.hovered = n.visual_state.pressed = false;
        while (std::ranges::find(popup_stack_, n.id) != popup_stack_.end()) close_popup();
    });
}

// The shortcuts of the parts of the window holding the focus (ViewBuilder::shortcuts), the innermost first.
ShortcutMatch WidgetTree::trigger_shortcut_around_focus(Shortcut pressed) {
    for (auto at = parent_of(focused_id_); at && *at != popup_owner(); at = parent_of(*at)) {
        const auto it = index_.find(*at);
        if (it == index_.end() || !it->second->shortcuts_need_focus) continue;
        const auto found = it->second->try_shortcut(pressed, *it->second);
        if (found != ShortcutMatch::None) return found;
    }
    return ShortcutMatch::None;
}

ShortcutMatch WidgetTree::trigger_shortcut_of(Shortcut pressed) {
    const auto near = trigger_shortcut_around_focus(pressed);
    return near != ShortcutMatch::None ? near : trigger_shortcut_in(root_, pressed);
}

// A shortcut pressed whole wins over one only started.
ShortcutMatch WidgetTree::trigger_shortcut_in(WidgetNode& n, Shortcut pressed) {
    if (!is_enabled(n) || (is_hidden(n) && !n.in_system_bar)) return ShortcutMatch::None;
    auto found = n.try_shortcut && !n.shortcuts_need_focus ? n.try_shortcut(pressed, n) : ShortcutMatch::None;
    for (auto& c : n.children) {
        if (found == ShortcutMatch::Whole) break;
        found = std::max(found, trigger_shortcut_in(c, pressed));
    }
    return found;
}

[[nodiscard]] bool WidgetTree::edits_text(const WidgetNode& n) {
    if (!n.access) return false;
    switch (n.access().role) {
    case Role::TextInput: case Role::MultilineTextInput: case Role::PasswordInput:
    case Role::ComboBox: case Role::SpinButton:
        return true;
    default:
        return false;
    }
}

void WidgetTree::connect_dirty(Node& node, WidgetNode& wn) {
    if (std::exchange(wn.reused, false)) return;   // put back: its subscriptions came with it
    connect_enablers(node, wn);
    connect_visibles(node, wn);
    connect_frame(node, wn);
    if (node.is_leaf) {
        connect_set_dirty(wn, node.on_change);
        for (auto& dep : node.dependencies) connect_set_dirty(wn, dep);
        if (node.on_focus_request)
            wn.connections.push_back(node.on_focus_request([this, id = wn.id](FocusAsk ask) { focus_asked(id, ask); }));
        if (node.on_drop_request)
            wn.connections.push_back(node.on_drop_request([this, id = wn.id](const std::vector<std::string>& paths) {
                if (index_.contains(id)) dispatch(id, FileDrop{Point{X{0}, Y{0}}, paths});
            }));
    } else {
        // Scroll containers with Field<ScrollArea> have their own on_change
        connect_set_dirty(wn, node.on_change);

        // Table: connect List<T> signals (RowStorage) and depends_on (ColumnStorage)
        if (node.layout_kind == LayoutKind::Table) {
            auto id = wn.id;
            // Rows move on a removal, or on any change while sorted (it may re-sort); a cell
            // update or an append to an unsorted table moves none, and a live feed updating
            // every frame must not make every click stale. A table tracking its rows knows
            // which changed (TableState::rows_tracked): only a removal makes it re-sort all.
            auto changed = [this, id, ts = node.table_state.get()](bool removal) {
                close_table_choice(id);
                if (ts) {
                    ts->choice_cells.clear();
                    if (removal || !ts->rows_tracked) ts->order_stale = true;
                    if (removal || ts->sort.get()) ts->shifted_at = next_frame_version();
                }
                set_dirty(id);
            };
            auto data_changed = [changed] { changed(false); };
            if (node.vlist_on_insert) wn.connections.push_back(node.vlist_on_insert(0, data_changed));
            if (node.vlist_on_update) wn.connections.push_back(node.vlist_on_update(0, data_changed));
            if (node.vlist_on_remove) wn.connections.push_back(node.vlist_on_remove(0, [changed] { changed(true); }));
            for (auto& dep : node.dependencies)
                wn.connections.push_back(dep(data_changed));
            for (auto& dep : node.view_dependencies)
                wn.connections.push_back(dep([this, id] {
                    close_table_choice(id);
                    set_dirty(id);
                }));
            return;
        }

        // Virtual list: connect List<T> signals
        if (node.layout_kind == LayoutKind::VirtualList) {
            // By its state, not its id: a list kept while another tab is shown is in no index, and still counts.
            auto counted = [this, id = wn.id, vls = get_vlist_state(wn)](int change) {
                return [this, id, vls, change] {
                    if (vls) vls->item_count = ItemCount{vls->item_count.raw() + static_cast<size_t>(change)};
                    set_dirty(id);
                };
            };
            if (node.vlist_on_insert) wn.connections.push_back(node.vlist_on_insert(0, counted(1)));
            if (node.vlist_on_remove) wn.connections.push_back(node.vlist_on_remove(0, counted(-1)));
            if (node.vlist_on_update) wn.connections.push_back(node.vlist_on_update(0, counted(0)));
            return; // no child nodes to recurse into
        }

        if (node.layout_kind == LayoutKind::Tabs) {
            if (node.children.size() >= 1 && wn.children.size() >= 1)
                connect_dirty(node.children[0], wn.children[0]);
            if (node.children.size() >= 1) connect_set_dirty(wn, node.children[0].on_change);
            return;
        }

        // A container whose content is built from a dependency (list-backed tabs, a board's cards)
        // is only rebuilt when it is dirty: a model change that marks nothing would leave its
        // content as it was, since no publish is asked for.
        for (auto& dep : node.dependencies) connect_set_dirty(wn, dep);

        assert(node.children.size() == wn.children.size());
        for (size_t i = 0; i < node.children.size(); ++i)
            connect_dirty(node.children[i], wn.children[i]);
    }
}

void WidgetTree::build_index(WidgetNode& node) {
    index_[node.id] = &node;
    if (node.wire) {
        node.wire(node);
        node.wire = nullptr;
    }
    if (node.focus_policy != FocusPolicy::none &&
        (!node.is_container || node.layout_kind == LayoutKind::Table ||
         node.layout_kind == LayoutKind::VirtualList))
        focus_order_.push_back(node.id);
    for (auto& c : node.children) {
        parent_map_[c.id] = node.id;
        build_index(c);
    }
}

void WidgetTree::unindex_node(WidgetId id) {
    index_.erase(id);
    parent_map_.erase(id);
    std::erase(focus_order_, id);
}

void WidgetTree::park_kept(WidgetNode& node) {
    if (!node.keep_key.empty()) {
        unindex_ids(node);
        node.mark->up = nullptr;   // parked: its changes flag nothing until it is put back
        auto key = node.keep_key;
        parked_.insert_or_assign(std::move(key), std::move(node));
        return;
    }
    for (auto& c : node.children) park_kept(c);
}

void WidgetTree::unindex_subtree(WidgetNode& node) {
    unindex_node(node.id);
    node.connections.clear();
    for (auto& c : node.children)
        unindex_subtree(c);
}

void WidgetTree::materialize_popup(WidgetNode& node) {
    bool built = !node.children.empty();
    bool rebuild = std::exchange(node.popup_rebuild, false);   // consumed even when not built yet
    if (built && node.popup_content_open && rebuild) {
        close_popup_content(node);
        built = false;
    }
    if (node.popup_content_open && !built) open_popup_content(node);
    else if (!node.popup_content_open && built) close_popup_content(node);
}

std::unique_ptr<Node> WidgetTree::described_column() {
    auto column = std::make_unique<Node>();
    column->id = next_id_++;
    column->is_leaf = false;
    column->layout_kind = LayoutKind::Column;
    return column;
}

void WidgetTree::build_child(WidgetNode& parent, Node& described) {
    auto& child = parent.children.emplace_back();
    build_widget_node(described, child);
    propagate_theme(child);
    connect_dirty(described, child);
    parent_map_[child.id] = parent.id;
}

void WidgetTree::open_popup_content(WidgetNode& node) {
    const auto content = described_column();
    node.popup_builder(*content);
    build_child(node, *content);
    adopt(node, node.children.back());
    build_index(node.children.back());
    widget_detail::refresh_dirty(node.children.back());
    node.focus_before_popup = focused_id_;
    auto inside = [&](WidgetId id) { return within(id, node.id); };
    auto asks = [&](WidgetId id) { auto it = index_.find(id); return it != index_.end() && it->second->focus_on_open; };
    if (auto it = std::ranges::find_if(focus_order_, [&](WidgetId id) { return inside(id) && asks(id); });
        it != focus_order_.end()) return set_focused(*it);
    for (WidgetId id : focus_order_)
        if (inside(id)) return set_focused(id);
    if (node.popup_modal) clear_focus();   // nothing to focus inside: keys reach nothing behind
}

void WidgetTree::close_popup_content(WidgetNode& node) {
    for (auto& c : node.children) unindex_subtree(c);
    node.children.clear();
    node.popup_area.reset();
    const WidgetId before = std::exchange(node.focus_before_popup, 0);
    if (index_.contains(focused_id_)) return;   // the app put it elsewhere while the popup was open
    focused_id_ = 0;   // it was inside the popup
    set_focused(before);
}

void WidgetTree::materialize_tabs(WidgetNode& node) {
    auto* ts = get_tabs_state_ptr(node);
    if (!ts || !ts->get_selected) return;
    if (node.children.size() < 2) return;

    size_t selected = ts->get_selected();
    if (selected == ts->active_tab) return;
    ts->active_tab = selected;

    auto& content_wn = node.children[1];

    for (auto& c : content_wn.children) park_kept(c);
    for (auto& c : content_wn.children)
        unindex_subtree(c);
    content_wn.children.clear();

    if (selected < ts->tab_node_builders.size()) {
        const auto page = described_column();
        ts->tab_node_builders[selected](*page);
        for (auto& child : page->children) build_child(content_wn, child);

        for (auto& c : content_wn.children) {
            adopt(content_wn, c);
            build_index(c);
        }
    }
    content_wn.dirty = true;
}

void WidgetTree::materialize_virtual_list(WidgetNode& node) {
    auto* vls = get_vlist_state(node);
    if (!vls || !vls->bind_row) return;

    // Measure item height from first item if not yet known
    if (vls->item_height.raw() <= 0.f && vls->item_count.raw() > 0) {
        const auto probe = std::make_unique<WidgetNode>();
        probe->id = next_id_++;
        probe->theme = &theme_;
        vls->bind_row(*probe, 0);
        vls->item_height = probe->draws.bounding_box().extent.h;
        if (vls->unbind_row) vls->unbind_row(*probe);
    }

    if (vls->row_wanted && vls->viewport_h.raw() > 0.f)
        scroll_row_into_view(node.id, *std::exchange(vls->row_wanted, std::nullopt), vls->item_height);

    auto [new_start, new_end] = compute_visible_range(
        vls->item_count, vls->item_height, vls->scroll_offset,
        vls->viewport_h, vls->overscan);

    // Unbind all current children -> pool
    for (auto it = node.children.rbegin(); it != node.children.rend(); ++it) {
        unindex_node(it->id);
        if (vls->unbind_row) vls->unbind_row(*it);
        vls->pool.push_back(std::move(*it));
    }
    node.children.clear();

    // Bind children for visible range (wire after push to avoid dangling SenderHub pointers)
    size_t range_size = new_end.raw() - new_start.raw();
    node.children.reserve(range_size);
    for (size_t i = new_start.raw(); i < new_end.raw(); ++i) {
        WidgetNode& wn = vls->pool.empty() ? node.children.emplace_back() : node.children.emplace_back(std::move(vls->pool.back()));
        if (vls->pool.empty()) wn.id = next_id_++;
        else vls->pool.pop_back();
        wn.theme = &theme_;
        vls->bind_row(wn, i);
        if (node.enabled) make_disableable(wn, node.enabled);   // rows follow the list's flag
        wn.drag = node.row_drag ? node.row_drag(i) : DragRole{};
        parent_map_[wn.id] = node.id;
        if (wn.focus_policy != FocusPolicy::none)
            focus_order_.push_back(wn.id);
    }

    // Wire and fix index pointers after all children are in final positions
    for (auto& c : node.children) {
        if (c.wire) {
            c.wire(c);
            c.wire = nullptr;
        }
        adopt(node, c);
        index_[c.id] = &c;
    }

    vls->visible_start = new_start;
    vls->visible_end = new_end;
}

void WidgetTree::recycle_table_rows(WidgetNode& node, TableState& ts) {
    for (auto it = node.children.rbegin(); it != node.children.rend(); ++it) {
        unindex_node(it->id);
        ts.pool.push_back(std::move(*it));
    }
    node.children.clear();
}

void WidgetTree::wire_table_input(WidgetNode& node, TableState* ts) {
    if (node.table_input_wired) return;
    node.table_input_wired = true;
    auto node_id = node.id;
    // Sorting and filtering move the rows, whether the user or the app does it.
    const auto rows_move = [ts, this](const auto&) { ts->shifted_at = next_frame_version(); };
    node.connections.push_back(ts->sort.on_change().connect(rows_move));
    node.connections.push_back(filter_field(*ts).on_change().connect(rows_move));
    node.connections.push_back(fuzzy_field(*ts).on_change().connect(rows_move));
    node.tooltip_at = [ts, this](const WidgetNode&, Point p) { return cell_tip(*ts, p, theme_); };
    node.keeps_keys = [ts](const KeyPress&) { return ts->editing.has_value() || ts->choosing.has_value(); };
    node.key_is_command = [ts](const KeyPress& kp) {
        return ts->filter_edit && kp.key == keys::z && (kp.mods & mods::alt) && !(kp.mods & mods::ctrl);
    };
    // Columns shown or moved, by a header drag or by the app.
    node.connections.push_back(columns_field(*ts).on_change().connect([this, node_id](const auto&) { set_dirty(node_id); }));
    node.connections.push_back(
        node.on_input.connect([ts, node_id, this](const InputEvent& ev) {
            auto it = index_.find(node_id);
            if (it == index_.end()) return;
            if (stale_body_press(*ts, ev)) return;
            if (ts->choosing && it->second->popup_area) ts->choosing->area = *it->second->popup_area;
            auto result = handle_table_input(*ts, ev);
            sync_choice_popup(*it->second, *ts);
            if (result.cursor) it->second->visual_state.cursor = *result.cursor;
            if (result.repaint) it->second->dirty = true;
            // Last, from a copy: what the app does may rebuild this table.
            if (const auto open = ts->on_activate; result.activated && open) open(*result.activated);
            else if (const auto click = ts->on_cell_click; result.clicked && click) click(*result.clicked);
        })
    );
}

void WidgetTree::materialize_table(WidgetNode& node) {
    auto* ts = get_table_state(node);
    if (!ts || !ts->source.row_count) return;

    if (ts->row_height.raw() <= 0.f)
        ts->row_height = Height{24.f};

    if (ts->choosing && ts->choosing->row >= ts->row_count()) close_table_choice(node.id);   // its row went away
    if (ts->reading) ts->shifted_at = last_built_version_;   // more rows come between those shown
    refresh_order(*ts);
    if (ts->reading) node.redraw_at = now();   // the rest of a slow source, in the next frame
    auto shown = static_cast<float>(shown_columns(*ts).size());
    ts->auto_column_w = shown > 0 && !ts->stretch_column ? std::max(120.f, ts->viewport_w.raw() / shown) : 120.f;
    ts->scroll_x = DX{std::min(ts->scroll_x.raw(), max_scroll_x(*ts))};
    ts->scroll_y = DY{std::min(ts->scroll_y.raw(), table_input_detail::max_scroll_y(*ts).raw())};   // a filter may have narrowed it
    table_input_detail::reveal_asked(*ts);
    auto edges = column_edges(*ts);

    size_t total_rows = view_count(*ts);
    auto [new_start, new_end] = compute_visible_range(
        ItemCount{total_rows}, ts->row_height, ts->scroll_y,
        ts->viewport_h, ts->overscan);

    recycle_table_rows(node, *ts);

    node.children.reserve(new_end.raw() - new_start.raw());
    ts->painted_at = std::chrono::duration<double>(now().time_since_epoch()).count();
    ts->pulsing = false;
    for (size_t i = new_start.raw(); i < new_end.raw(); ++i) {
        // id=0 is shared by every row (hit-test transparent, see paint_table_row);
        // registering it in index_/parent_map_ would alias to whichever
        // row was inserted last, so it's deliberately skipped here.
        node.children.push_back(paint_table_row(*ts, i, edges, theme_));
    }
    for (auto& c : node.children) adopt(node, c);

    ts->visible_start = new_start;
    ts->visible_end = new_end;
    // simplify: PRISM knows no reduced-motion setting yet; a pulsing dot animates whatever the system says.
    if (ts->pulsing) {   // its halo grows: the next frame in a thirtieth of a second
        const auto next = now() + std::chrono::milliseconds(33);
        node.redraw_at = node.redraw_at ? std::min(*node.redraw_at, next) : next;
    }

    ts->fuzzy_button_w = Width{fuzzy_button_width(theme_.measurer)};
    ts->measurer = theme_.measurer;
    render_table_header(node, *ts, edges, theme_);
    wire_table_input(node, ts);
}

void WidgetTree::materialize_content(WidgetNode& node) {
    if (node.content_built && !(node.content_stale && node.content_stale())) return;
    node.content_built = true;
    for (auto& c : node.children) park_kept(c);
    for (auto& c : node.children) unindex_subtree(c);
    node.children.clear();
    const auto content = described_column();
    node.build_content(*content);
    for (auto& child : content->children) build_child(node, child);
    for (auto& c : node.children) {
        adopt(node, c);
        build_index(c);
    }
    node.dirty = true;
}

void WidgetTree::materialize_all_virtual_lists(WidgetNode& node) {
    if (!node.mark->builds && !builds_children(node)) return;   // nothing below builds children
    if (node.build_content) materialize_content(node);
    if (node.popup_builder) materialize_popup(node);
    if (node.layout_kind == LayoutKind::VirtualList)
        materialize_virtual_list(node);
    else if (node.layout_kind == LayoutKind::Table)
        materialize_table(node);
    else if (node.layout_kind == LayoutKind::Tabs)
        materialize_tabs(node);
    for (auto& c : node.children)
        materialize_all_virtual_lists(c);
}

} // namespace prism::app

namespace prism::app {

std::vector<WidgetId> WidgetTree::clear_dirty() {
    tooltip_dirty_ = false;
    clear_dirty_impl(root_);
    auto changed = std::exchange(changed_while_building_, {});
    for (WidgetId id : changed) set_dirty(id);
    return changed;
}

void WidgetTree::attach_blocks(AppContext& ctx) {
    auto due = std::exchange(unattached_, {});   // an attach() may build more blocks
    for (auto& [key, attach] : due) attach(ctx);
}

void WidgetTree::drain_shared() {
    for (auto& fn : drain_callbacks_)
        fn();
}

void WidgetTree::bind_waker(const std::function<void()>& waker) {
    for (auto& bind : waker_binders_)
        bind(waker);
}

void WidgetTree::keep_rects(bool on) {
    if (on && !keep_rects_ && !index_.empty()) set_dirty(index_.begin()->first);   // a frame, to fill them in
    keep_rects_ = on;
}

std::vector<WidgetId> WidgetTree::leaf_ids() const {
    std::vector<WidgetId> ids;
    collect_leaf_ids(root_, ids);
    return ids;
}

const WidgetNode* WidgetTree::popup_node() const {
    auto it = index_.find(popup_owner());
    return it != index_.end() ? it->second : nullptr;
}

bool WidgetTree::opens_menu(WidgetId id) const {
    auto it = index_.find(id);
    return it != index_.end() && it->second->opens_menu;
}

void WidgetTree::move_popup(Rect area) {
    if (auto it = index_.find(popup_owner()); it != index_.end() && it->second->popup_area) {
        it->second->popup_area = area;
        it->second->dirty = true;
    }
}

void WidgetTree::switch_menu(WidgetId to) {
    close_popup();
    set_focused(to);
    dispatch(to, KeyPress{keys::down, 0});
}

void WidgetTree::adopt_popup(WidgetNode& node) {
    drop_closed_popups();
    adopt_popup_in(node);
}

bool WidgetTree::adopts(const WidgetNode& node) const {
    const WidgetNode* top = popup_node();
    return !top || nested_in_top(node.id) || (node.popup_modal && !top->popup_modal);
}

bool WidgetTree::in_popup_stack(WidgetId id) const {
    return std::ranges::find(popup_stack_, id) != popup_stack_.end();
}

std::string WidgetTree::tooltip_of(WidgetId id) const {
    auto it = index_.find(id);
    if (it == index_.end()) return {};
    return it->second->tooltip_live ? it->second->tooltip_live() : it->second->tooltip;
}

void WidgetTree::hover_tooltip(WidgetId id, Point at, TooltipState::clock::time_point now) {
    auto hit = tooltip_resolve(id, at);
    if (hit && hit->node == tooltip_.target && hit->text != tooltip_text_) set_tooltip({});
    set_tooltip(tooltip_hovered(tooltip_, hit ? hit->node : 0, hit.has_value(), at, now));
    tooltip_text_ = hit ? std::move(hit->text) : std::string{};
}

void WidgetTree::redraw_at(WidgetId id, TooltipState::clock::time_point at) {
    const auto it = index_.find(id);
    if (it == index_.end()) return;
    auto& due = it->second->redraw_at;
    due = due ? std::min(*due, at) : at;
}

void WidgetTree::set_pressed(WidgetId id, bool pressed, std::uint8_t button) {
    flip_visual_flag(id, &WidgetVisualState::pressed, pressed);
    captured_id_ = pressed && enabled(id) ? id : 0;
    captured_button_ = button;
}

Connection WidgetTree::connect_input(WidgetId id, std::function<void(const InputEvent&)> cb) {
    if (auto it = index_.find(id); it != index_.end())
        return it->second->on_input.connect(std::move(cb));
    return {};
}

void WidgetTree::clear_focus() {
    flip_visual_flag(focused_id_, &WidgetVisualState::focused, false);
    flip_visual_flag(focused_id_, &WidgetVisualState::focus_visible, false);
    focused_id_ = 0;
}

bool WidgetTree::enabled(WidgetId id) const {
    auto it = index_.find(id);
    return it == index_.end() || is_enabled(*it->second);
}

void WidgetTree::set_window_opener(WindowOpener open, std::function<void(WindowId)> close) {
    window_opener_ = std::move(open);
    window_closer_ = std::move(close);
}

void WidgetTree::request_window(WindowRequest r) {
    if (window_opener_) window_opener_(std::move(r));
    else if (r.on_opened) r.on_opened(0);
}

void WidgetTree::arm_drag(WidgetId id, Point at, const input::Placed& source) {
    auto it = index_.find(id);
    if (it == index_.end() || !it->second->drag.source || !is_enabled(*it->second)) return;
    drag_ = DragState{.source = id, .press = at, .grab = source.to_local(at) - Point{},
                      .value = {}, .pointer = at, .target = 0};
}

WidgetId WidgetTree::drop_area_at(Point p, const std::any& value) const {
    for (auto it = drop_areas_.rbegin(); it != drop_areas_.rend(); ++it)
        if (it->visible.contains(p) && takes(it->id, value) && takes_at(it->id, value, p)) return it->id;
    return 0;
}

std::optional<Rect> WidgetTree::drop_area_rect(WidgetId id) const {
    const DropArea* a = drop_area(id);
    return a ? std::optional{a->rect} : std::nullopt;
}

const DropArea* WidgetTree::drop_area(WidgetId id) const {
    for (auto& a : drop_areas_)
        if (a.id == id) return &a;
    return nullptr;
}

void WidgetTree::move_drag(Point p, WidgetId target) {
    drag_->pointer = p;
    drag_->target = target;
    tooltip_dirty_ = true;   // the ghost and the outline are redrawn
}

bool WidgetTree::focused_keeps(const KeyPress& kp) const {
    auto it = index_.find(focused_id_);
    return it != index_.end() && it->second->keeps_keys && it->second->keeps_keys(kp);
}

bool WidgetTree::taken_first(const InputEvent& ev) const {
    auto it = index_.find(focused_id_);
    return popup_owner() == 0 && it != index_.end() && it->second->first_refusal && it->second->first_refusal(ev);
}

bool WidgetTree::keeps_wheel(WidgetId id, const input::MouseScroll& ms) const {
    auto it = index_.find(id);
    return it != index_.end() && it->second->keeps_wheel && it->second->keeps_wheel(ms);
}

bool WidgetTree::focused_runs_command(const KeyPress& kp) const {
    auto it = index_.find(focused_id_);
    return it != index_.end() && it->second->key_is_command && it->second->key_is_command(kp);
}

bool WidgetTree::trigger_shortcut(const KeyPress& kp) {
    if (focused_edits_text() && text_widget_keeps(kp)) return false;
    const Shortcut pressed{kp.key, kp.mods};
    if (popup_owner() != 0) return trigger_shortcut_around_focus(pressed) == ShortcutMatch::Whole;
    const auto found = trigger_shortcut_of(pressed);
    if (found == ShortcutMatch::Started) set_shortcut_start(pressed);
    return found != ShortcutMatch::None;
}

void WidgetTree::finish_shortcut(const KeyPress& kp) {
    const auto start = shortcut_start_;
    cancel_shortcut();
    trigger_shortcut_of({start.key, start.mods, kp.key, kp.mods});
}

bool WidgetTree::has_open_overlay(WidgetId id) const {
    auto it = index_.find(id);
    return it != index_.end() && widget_detail::has_open_overlay(*it->second);
}

std::optional<WidgetId> WidgetTree::parent_of(WidgetId id) const {
    auto it = parent_map_.find(id);
    return it != parent_map_.end() ? std::optional{it->second} : std::nullopt;
}

std::optional<Rect> WidgetTree::laid_out_at(WidgetId id) const {
    auto it = index_.find(id);
    if (it == index_.end()) return std::nullopt;
    return laid_out_rect(*it->second);
}

std::optional<Size> WidgetTree::arranged_extent(WidgetId id) const {
    auto it = index_.find(id);
    return it == index_.end() ? std::nullopt : std::optional{it->second->arranged_extent};
}

void WidgetTree::set_debug_highlight(std::optional<WidgetId> id) {
    highlight_id_ = id;
    mark_dirty_by_id(root_.id);
}

void WidgetTree::set_shortcut_start(Shortcut s) {
    if (s != shortcut_start_) tooltip_dirty_ = true;   // the hint is drawn as a tooltip
    shortcut_start_ = s;
}

void WidgetTree::set_tooltip(TooltipState s) {
    if (s.shown != tooltip_.shown) tooltip_dirty_ = true;
    tooltip_ = s;
}

bool WidgetTree::focused_edits_text() const {
    auto it = index_.find(focused_id_);
    return it != index_.end() && edits_text(*it->second);
}

void WidgetTree::propagate_theme(WidgetNode& node) {
    node.theme = &theme_;
    for (auto& child : node.children)
        propagate_theme(child);
}

void WidgetTree::unindex_ids(WidgetNode& node) {
    unindex_node(node.id);
    for (auto& c : node.children) unindex_ids(c);
}

bool WidgetTree::stale_body_press(const TableState& ts, const InputEvent& ev) const {
    auto* mb = std::get_if<MouseButton>(&ev);
    return mb && mb->pressed && table_input_detail::in_body(ts, mb->position) && input_frame() < ts.shifted_at;
}

} // namespace prism::app
