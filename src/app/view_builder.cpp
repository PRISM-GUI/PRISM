// ViewBuilder's bodies, out of the header so every translation unit that builds a view parses a
// declaration instead of ~900 lines of inline code. widget_tree.hpp includes view_builder.hpp at
// its own bottom (ViewBuilder needs WidgetTree complete), so the tree header goes first here.

#include <prism/app/widget_tree.hpp>
#include <prism/app/view_builder.hpp>

#include <prism/ui/text_metrics.hpp>
#include <prism/ui/tooltip.hpp>
#include <prism/ui/when_empty.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <any>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace prism::app {

namespace view_builder_detail {

void show_selection(WidgetNode& wn, size_t index, Field<std::optional<std::size_t>>& selected,
                    WidgetTree& tree, WidgetId list_id) {
    wn.record = [record = std::move(wn.record), index, &selected](WidgetNode& node) {
        record(node);
        if (selected.get() != index) return;
        Rect row{Point{X{0}, Y{0}}, Size{delegate_detail::widget_w(node), node.draws.bounding_box().extent.h}};
        // A rounded theme rounds the band it paints behind the row; the classic look keeps it square.
        const Theme& t = node_theme(node);
        delegate_detail::fill_box(node.draws, row, t.text_selection, std::min(t.corner_radius, row.extent.h.raw() / 2.f));
    };
    wn.record(wn);
    wn.wire = [wire = std::move(wn.wire), index, &selected, &tree, list_id](WidgetNode& node) {
        wire(node);
        node.connections.push_back(node.on_input.connect([index, &selected, &tree, list_id, &node](const InputEvent& ev) {
            auto* mb = std::get_if<MouseButton>(&ev);
            // A right press selects too: the list's context menu acts on that row.
            if (!mb || !mb->pressed || (mb->button != buttons::left && mb->button != buttons::right)) return;
            if (node.focus_policy == FocusPolicy::none) tree.set_focused(list_id);
            selected.set(index);
        }));
        node.connections.push_back(selected.on_change().connect([&node](const auto&) { node.dirty = true; }));
    };
}

std::optional<std::size_t> list_key_target(std::optional<std::size_t> selected, std::size_t count,
                                           int32_t key) {
    if (count == 0) return std::nullopt;
    std::size_t last = count - 1;
    switch (key) {
    case keys::down: return selected ? std::min(*selected + 1, last) : 0;
    case keys::up: return selected ? std::min(*selected, count) - (*selected == 0 ? 0 : 1) : 0;
    case keys::home: return 0;
    case keys::end: return last;
    default: return std::nullopt;
    }
}

void unbind_vlist_row(WidgetNode& wn) {
    wn.connections.clear();
    wn.draws.clear();
    wn.overlay_draws.clear();
    wn.edit_state.reset();
    wn.wire = nullptr;
    wn.record = nullptr;
    wn.dirty = false;
}

[[nodiscard]] std::any tree_row_value(TreeController& ctrl, std::size_t i) {
    if (ctrl.renaming()) return {};
    std::any out = ctrl.dragged(i);
    if (!ctrl.on_move) return out;
    std::any own = TreeRowDrag{&ctrl, i};
    return out.has_value() ? std::any(CarryingDrag{std::move(own), std::move(out)}) : own;
}

DragRole tree_row_drag(TreeController& ctrl, std::size_t i) {
    if (i >= ctrl.rows.size() || (!ctrl.on_move && !ctrl.drags_out())) return {};
    if (!ctrl.on_move)
        return {.source = [&ctrl, i](const WidgetNode&, Point) { return tree_row_value(ctrl, i); }};
    return {
        .source = [&ctrl, i](const WidgetNode&, Point) { return tree_row_value(ctrl, i); },
        .accepts = [&ctrl, i](const std::any& v) {
            auto* r = std::any_cast<TreeRowDrag>(&v);
            return r && r->tree == &ctrl && ctrl.can_move(r->row, i);
        },
        .drop = [&ctrl, i](const std::any& v, DropPlace at) {
            ctrl.move_row(std::any_cast<TreeRowDrag>(v).row, i,
                          TreeController::drop_zone(ctrl.rows[i], at.at.y.raw(), at.size.h.raw()));
        },
        .between = true,
        .inside_middle = ctrl.rows[i].has_children,
    };
}

void DialogParts::sync(Field<Dialog>& d, const TextMeasurer* m) {
    syncing = true;
    const Dialog& v = d.get();
    title.set({.value = v.title, .heading = true});
    auto msg = message.get();
    msg.value = v.message;
    const auto lines = ui::wrap_lines(v.message, Width{message_wrap_w}, m, 14.f, FontRole::Ui);
    float widest = 0.f;
    for (const auto& l : lines)
        widest = std::max(widest, ui::text_width(m, std::string_view(v.message).substr(l.start, l.length), 14.f, FontRole::Ui));
    // +1 px: the widest line must still fit when the text area wraps it again at this width.
    message_w = std::ceil(widest) + 1.f + 2.f * Widget<TextArea<>>::padding_x.raw();
    msg.rows = std::clamp<std::size_t>(lines.size(), 1, max_message_rows);
    message.set(msg);
    while (buttons.size() < v.buttons.size()) add_button(d);
    for (std::size_t i = 0; i < v.buttons.size(); ++i) {
        auto b = buttons[i]->get();
        b.text = v.buttons[i];
        b.primary = i == 0;   // the default one (Enter); the others are quieter
        buttons[i]->set(b);
    }
    syncing = false;
}

void DialogParts::place_message(Node& leaf) {
    leaf.build_widget = [build = std::move(leaf.build_widget), this](WidgetNode& wn) {
        build(wn);
        wn.intrinsic_width = [this](const WidgetNode&) { return message_w; };
    };
}

void DialogParts::add_button(Field<Dialog>& d) {
    std::size_t i = buttons.size();
    buttons.push_back(std::make_unique<Field<Button>>(Button{}));
    clicks.push_back(buttons.back()->on_change().connect([this, &d, i](const Button&) {
        if (syncing || !d.get().open) return;
        auto v = d.get();
        v.open = false;
        v.chosen = i;
        ++v.activations;
        d.set(v);
    }));
}

} // namespace view_builder_detail

void ViewBuilder::remember_split(Field<SplitSizes>& sizes) {
    placed_.insert(&sizes);
    auto& c = current_parent();
    c.split_get = [&sizes] { return sizes.get().value; };
    c.split_set = [&sizes](std::vector<float> v) { sizes.set({std::move(v)}); };
}

void ViewBuilder::remember_split(std::vector<float> sizes, std::function<void(const std::vector<float>&)> changed) {
    auto now = std::make_shared<std::vector<float>>(std::move(sizes));
    auto& c = current_parent();
    c.split_get = [now] { return *now; };
    c.split_set = [now, changed = std::move(changed)](std::vector<float> v) {
        *now = std::move(v);
        if (changed) changed(*now);
    };
}

void ViewBuilder::section(Field<Expander>& state, std::function<void(ViewBuilder&)> build) {
    vstack([&] {
        widget(state);
        probe_placed(build);
        auto built_open = std::make_shared<std::optional<bool>>();
        Node& c = add_container(LayoutKind::Column);
        c.on_change = view_builder_detail::adapt_on_change(state);   // a flip: the next frame checks
        c.content_stale = [&state, built_open] { return *built_open != state.get().open; };
        c.of_controls = true;
        c.build_content = [&state, built_open, build, &tree = tree_](Node& target) {
            *built_open = state.get().open;
            if (!state.get().open) return;
            ViewBuilder vb{tree, target};
            build(vb);
        };
    });
}

Node& ViewBuilder::add_node(Node& parent, LayoutKind kind, bool leaf) {
    Node& node = parent.children.emplace_back();
    node.id = tree_.next_id_++;
    node.is_leaf = leaf;
    node.layout_kind = kind;
    return node;
}

void ViewBuilder::add_spacer(float size) {
    Node& s = add_leaf(LayoutKind::Spacer);
    s.spacer_size = size;
}

void ViewBuilder::each(List<std::string>& keys, std::function<void(ViewBuilder&, const std::string&)> build) {
    const auto now = [&keys] { return std::vector<std::string>(keys.begin(), keys.end()); };
    for (const auto& key : keys) probe_placed([&](ViewBuilder& p) { build(p, key); });
    auto built = std::make_shared<std::vector<std::string>>();
    const bool in_flow = current_parent().layout_kind == LayoutKind::Flow;
    Node& c = add_container(LayoutKind::Column);
    c.flows_through = in_flow;   // its parts side by side, wrapping, as if placed in the flow itself
    c.dependencies = view_builder_detail::list_changes(keys);
    c.content_stale = [now, built] { return *built != now(); };
    c.of_controls = true;
    c.build_content = [&tree = tree_, now, built, build, owner = std::to_string(c.id)](Node& target) {
        *built = now();
        ViewBuilder vb{tree, target};
        for (const auto& key : *built)
            vb.keep_as("each " + owner + " " + key, [&] { build(vb, key); });
    };
}

void ViewBuilder::probe_placed(const std::function<void(ViewBuilder&)>& build) {
    const auto scratch = std::make_unique<Node>();   // probes nest: not on the stack
    ViewBuilder probe{tree_, *scratch};
    build(probe);
    placed_.insert(probe.placed().begin(), probe.placed().end());
}

void ViewBuilder::draw_divider(WidgetNode& node) {
    node.draws.clear();
    auto& vs = node_vs(node);
    auto& t = node_theme(node);
    auto sz = node_allocated(node);
    const bool active = vs.pressed || vs.hovered;
    const Rect handle = ui::delegate_detail::make_rect(X{0}, Y{0}, sz.w, sz.h);
    // A rounded theme shows a resting handle as a hairline down its middle; the classic look,
    // and any handle under the pointer, fill the whole grab area.
    if (t.corner_radius <= 0.f || active) return node.draws.filled_rect(handle, active ? t.divider_hover : t.divider);
    node.draws.filled_rect(handle, Color::rgba(0, 0, 0, 0));
    const bool across = sz.w.raw() < sz.h.raw();   // a vertical handle, between side-by-side panes
    const Rect line = across ? ui::delegate_detail::make_rect(X{sz.w.raw() / 2.f - 0.5f}, Y{0}, Width{1.f}, sz.h)
                             : ui::delegate_detail::make_rect(X{0}, Y{sz.h.raw() / 2.f - 0.5f}, sz.w, Height{1.f});
    node.draws.filled_rect(line, t.divider);
}

void ViewBuilder::wire_split_handles(Node& container) {
    bool vertical = (container.layout_kind == LayoutKind::Column);
    WidgetId container_id = container.id;
    // pane_count tracks non-Handle children seen so far, matching how
    // SplitState::pane_sizes is built (one entry per non-Handle child, in
    // order) -- a handle's real "before" pane is pane_count - 1, which is
    // NOT the same as how many handles precede it whenever more than one
    // pane sits between two handles (or before the first one).
    size_t pane_count = 0;
    for (size_t i = 0; i < container.children.size(); ++i) {
        auto& child = container.children[i];
        if (child.layout_kind != LayoutKind::Handle) {
            ++pane_count;
            continue;
        }
        size_t index = pane_count - 1;

        bool has_left = (i > 0);
        bool has_right = (i + 1 < container.children.size());
        bool is_split_divider = has_left && has_right;

        child.build_widget = [&tree = tree_, container_id, index, vertical, is_split_divider](WidgetNode& wn) {
            wn.focus_policy = FocusPolicy::none;
            if (is_split_divider) {
                wn.visual_state.cursor = vertical ? CursorShape::ResizeNS : CursorShape::ResizeEW;
            }
            wn.record = &draw_divider;
            wn.wire = [&tree, container_id, index, vertical](WidgetNode& self) {
                self.connections.push_back(self.on_input.connect(
                    [&tree, container_id, index, vertical, &self](const InputEvent& ev) {
                        // Measured from the window's origin in the handle's own units (a zoomed card's):
                        // the drag is read as a difference.
                        const Point window_origin = place_of(self).to_local(Point{});
                        float origin = -(vertical ? window_origin.y.raw() : window_origin.x.raw());
                        if (auto* mb = std::get_if<MouseButton>(&ev); mb && mb->button == 1) {
                            float local = vertical ? mb->position.y.raw() : mb->position.x.raw();
                            if (mb->pressed) tree.begin_split_drag(container_id, index, local + origin);
                            else tree.end_split_drag();
                        } else if (auto* mm = std::get_if<MouseMove>(&ev); mm && node_vs(self).pressed) {
                            float local = vertical ? mm->position.y.raw() : mm->position.x.raw();
                            tree.update_split_drag(local + origin);
                        }
                    }));
            };
            wn.record(wn);
        };
    }
}

void ViewBuilder::handle() {
    Node& h = add_leaf(LayoutKind::Handle);
    h.build_widget = [](WidgetNode& wn) {
        wn.focus_policy = FocusPolicy::none;
        wn.record = &draw_divider;
        wn.record(wn);
    };
}

static bool alt_z(const KeyPress& kp) { return kp.key == keys::z && (kp.mods & mods::alt) && !(kp.mods & mods::ctrl); }

// Alt+Z while the filter box has the keys flips the tree's fuzzy filter, as in the table's box.
static void toggle_fuzzy_on_alt_z(Node& box, TreeController& ctrl) {
    box.build_widget = [build = std::move(box.build_widget), &ctrl](WidgetNode& wn) {
        build(wn);
        wn.key_is_command = alt_z;
        wn.connections.push_back(wn.on_input.connect([&ctrl](const InputEvent& ev) {
            auto* kp = std::get_if<KeyPress>(&ev);
            if (kp && alt_z(*kp)) ctrl.filter_fuzzy.set(!ctrl.filter_fuzzy.get());
        }));
    };
}

void ViewBuilder::tree(TreeController& ctrl, bool detail, bool filter) {
    if (!filter) return tree_rows(ctrl, detail);
    vstack([&] {
        hstack([&] {
            toggle_fuzzy_on_alt_z(widget(ctrl.filter).node_ref, ctrl);
            visible_if(ctrl.fuzzy_button_shown, [&] { widget(ctrl.fuzzy_button); });
        });
        tree_rows(ctrl, detail);
    });
}

namespace view_builder_detail {

void show_tab(Field<TabBar<>>& bar, std::size_t tab) {
    auto now = bar.get();
    now.selected = tab;
    bar.set(std::move(now));
}

void drop_gone_pages(WidgetTree& tree, std::vector<std::string>& known, std::vector<std::string> now) {
    for (const auto& key : known)
        if (!std::ranges::contains(now, key)) tree.drop_kept(key);
    known = std::move(now);
}

std::function<std::string()> nothing_matches(const std::shared_ptr<TableState>& table) {
    return [table = std::weak_ptr{table}] {
        const auto ts = table.lock();
        return ts && ts->source.row_count && ts->row_count() > 0 ? "Nothing matches" : std::string{};
    };
}

namespace {
// The last thing under `node` that shows rows or a text; none when it holds neither.
Node* shows_items(Node& node) {
    using enum LayoutKind;
    if (node.layout_kind == VirtualList || node.layout_kind == Table || (node.is_leaf && node.when_empty)) return &node;
    for (auto& child : node.children | std::views::reverse)
        if (Node* found = shows_items(child)) return found;
    return nullptr;
}
} // namespace

} // namespace view_builder_detail

void ViewBuilder::tooltips_from(const void* owner, std::function<std::string(const void*)> find) {
    tree_.tooltip_sources_.insert_or_assign(owner, std::move(find));
}

std::string ViewBuilder::declared_tooltip(const void* field) const { return tree_.declared_tooltip(field); }

void ViewBuilder::live_declared_tooltip(Node& leaf, const void* field) const {
    leaf.tooltip = declared_tooltip(field);
    if (tree_.tooltip_sources_.empty()) return;   // only tooltip_for's, which do not change
    leaf.tooltip_live = [this_tree = &tree_, field] { return this_tree->declared_tooltip(field); };
}

void ViewBuilder::when_empty(std::string words) {
    when_empty([words = std::move(words)] { return words; });
}

void ViewBuilder::when_empty(std::function<std::string()> words) {
    auto& siblings = current_parent().children;
    Node* shown = siblings.empty() ? nullptr : view_builder_detail::shows_items(siblings.back());
    assert(shown && "when_empty() goes right after a list, a table, a tree or a text");
    if (!shown) return;
    shown->when_empty = [filtered = std::move(shown->when_empty), words = std::move(words)] {
        std::string said = filtered ? filtered() : std::string{};
        return said.empty() ? words() : said;
    };
}

// Without a detail pane the rows go straight into the parent: a column then gives them the height of their rows
// (TreeController::fit_rows).
void ViewBuilder::tree_rows(TreeController& ctrl, bool detail) {
    const auto rows = [&] {
        Node& container = add_container(LayoutKind::VirtualList);
        container.vlist_item_count = ctrl.rows.size();
        container.vlist_fit_rows = ctrl.fit_rows;
        container.in_code = code_name(&ctrl, CodeNames::Kind::Part);
        container.shows = &ctrl;
        container.when_empty = [&ctrl] { return ctrl.filter.get().value.empty() ? std::string{} : "Nothing matches"; };

        container.build_widget = [&ctrl, container_id = container.id, &tree = tree_](WidgetNode& wn) {
            wn.focus_policy = FocusPolicy::tab_and_click;
            wn.keeps_keys = [&ctrl](const KeyPress&) { return ctrl.renaming(); };
            wn.access = [&ctrl] { return AccessInfo{.role = Role::Tree, .row_count = ctrl.rows.size()}; };
            wn.wire = [&ctrl, container_id, &tree](WidgetNode& self) {
                self.connections.push_back(
                    self.on_input.connect([&ctrl, container_id, &tree](const InputEvent& ev) {
                        if (auto* ti = std::get_if<TextInput>(&ev)) return ctrl.on_text(ti->text);
                        if (auto* p = std::get_if<Paste>(&ev)) return ctrl.on_text(text_detail::single_line(p->text));
                        if (auto* c = std::get_if<Composition>(&ev)) return ctrl.on_composition(*c);
                        auto idx = ctrl.on_key(ev);
                        if (idx)
                            tree.scroll_row_into_view(container_id, *idx, Widget<TreeRow>::row_h);
                    })
                );
                auto show_revealed = [&ctrl, container_id, &tree] {
                    if (const auto row = ctrl.take_revealed())
                        tree.scroll_row_into_view(container_id, *row, Widget<TreeRow>::row_h);
                };
                show_revealed();
                self.connections.push_back(ctrl.reveal_row.connect([show_revealed](std::size_t) { show_revealed(); }));
            };
        };

        container.vlist_bind_row = [&ctrl, container_id = container.id, &tree = tree_](WidgetNode& wn, size_t index) {
            auto field_ptr = std::make_shared<Field<TreeRow>>(ctrl.rows[index]);
            wn.edit_state = std::shared_ptr<void>(field_ptr);   // a keep-alive, not a state
            wn.focus_policy = FocusPolicy::none; // rows never take focus; the container does
            wn.dirty = true;
            wn.is_container = false;
            wn.draws.clear();
            wn.overlay_draws.clear();
            wn.record = [field_ptr](WidgetNode& node) {
                node.draws.clear();
                node.overlay_draws.clear();
                Widget<TreeRow>::record(node.draws, *field_ptr, node);
            };
            wn.access = [field_ptr, index] {
                AccessInfo a = access_info(*field_ptr);
                a.row_index = index;
                return a;
            };
            wn.tooltip_at = [field_ptr](const WidgetNode& node, core::Point) {
                return Widget<TreeRow>::cut_words(field_ptr->get(), delegate_detail::widget_w(node), node_theme(node));
            };
            wn.record(wn);
            wn.wire = [field_ptr, &ctrl, index, container_id, &tree](WidgetNode& node) {
                node.connections.push_back(
                    node.on_input.connect([&ctrl, index, container_id, &tree, &node](const InputEvent& ev) {
                        if (ctrl.rename_mouse(index, ev, delegate_detail::widget_w(node), node_theme(node).measurer)) return;
                        if (delegate_detail::is_activation_event(ev, node) && std::holds_alternative<MouseButton>(ev)
                            && index < ctrl.rows.size()) {
                            tree.set_focused(container_id);
                            ctrl.on_row_click(index, std::get<MouseButton>(ev), delegate_detail::widget_w(node), node_theme(node).measurer, node.visual_state.hovered);
                        } else if (auto* mb = std::get_if<MouseButton>(&ev);
                                   mb && mb->pressed && mb->button == buttons::right) {
                            tree.set_focused(container_id);
                            ctrl.on_row_context(index);
                        }
                    })
                );
            };
        };

        container.vlist_unbind_row = &view_builder_detail::unbind_vlist_row;
        view_builder_detail::wire_list_signals(container, ctrl.rows);
        container.row_drag = [&ctrl](std::size_t i) { return view_builder_detail::tree_row_drag(ctrl, i); };
    };
    if (!detail) return rows();
    hstack([&] {
        rows();
        handle();
        widget(ctrl.detail);
    });
}

namespace {
// A dock, a toolbar, a group, or a part told of presses, rests or keys: it cannot be the window's root.
bool stays_itself(const Node& n) { return n.build_content || n.frame || n.on_outside || n.on_press || n.on_rest || n.key_actions || n.on_width; }
}

void ViewBuilder::finalize() {
    if (target_.children.size() > 1) {
        auto placed = std::exchange(target_.children, {});
        add_node(target_, LayoutKind::Column, false).children = std::move(placed);
    }
    // Hoist single Row/Column child: avoids an unnecessary nesting level
    // when view() produces exactly one container (the common case).
    if (target_.children.size() == 1 && !stays_itself(target_.children[0])) {
        auto lk = target_.children[0].layout_kind;
        if (lk == LayoutKind::Row || lk == LayoutKind::Column) {
            target_.layout_kind = lk;
            target_.form = target_.children[0].form;   // a hoisted form or flush stack keeps its flags
            target_.flush = target_.children[0].flush;
            // Adopt the hoisted container's own id: callers that captured it
            // (e.g. hstack()'s single-lambda overload return value) must be
            // able to look it up in the built tree afterward -- without this,
            // the id returned to a view() like
            // `container_id = vb.hstack(...)` would refer to a Node discarded
            // right here, and begin_split_drag(container_id, ...) would
            // silently fail to find it.
            target_.id = target_.children[0].id;
            target_.split_get = std::move(target_.children[0].split_get);   // vb.remember_split
            target_.split_set = std::move(target_.children[0].split_set);
            // Detach first: move-assigning a vector from a member of its own element is UB
            // (libc++ frees the old buffer, which holds the source, before reading it).
            auto grandchildren = std::move(target_.children[0].children);
            target_.children = std::move(grandchildren);
        }
    }
}


namespace {
void publish_inner_scroll(WidgetNode& node, const text::View& view);
void highlight_in_idle_time(WidgetNode& node, text::View& view);

// What pops up over the editor (the completion list, the find bar) is drawn in the editor's own
// coordinates; as everything that pops up, it shows at natural size from where its corner is
// drawn in a zoomed card (in_popup).
Offset popup_shift(const WidgetNode& node, Point corner) { return in_popup(node, corner) - corner; }

void append_placed(WidgetNode& node, render::DrawList piece, Point corner) {
    const Offset by = popup_shift(node, corner);
    layout_detail::translate_draw_list(piece, by.dx, by.dy);
    auto& out = node.overlay_draws.commands;
    out.insert(out.end(), std::make_move_iterator(piece.commands.begin()), std::make_move_iterator(piece.commands.end()));
}

// The window in the widget's coordinates; the widget itself before it has a place there.
Rect window_around(const WidgetNode& node) {
    if (node.viewport_height.raw() <= 0.f) return Rect{Point{X{0}, Y{0}}, node.canvas_bounds.extent};
    const float zoom = node.view_scale;
    return Rect{Point{X{-node.absolute_x.raw() / zoom}, Y{-node.absolute_y.raw() / zoom}},
                Size{Width{node.viewport_width.raw() / zoom}, Height{node.viewport_height.raw() / zoom}}};
}

// A press on a pop-up part, in the coordinates the editor drew it in; nothing when it misses it.
std::optional<InputEvent> on_popup_part(const InputEvent& ev, const WidgetNode& node, Rect part) {
    const auto* b = std::get_if<MouseButton>(&ev);
    if (!b) return std::nullopt;
    MouseButton at = *b;
    at.position = part.origin + (in_popup(node, b->position) - in_popup(node, part.origin));
    if (!part.contains(at.position)) return std::nullopt;
    return at;
}

InputEvent on_popups(const InputEvent& ev, const WidgetNode& node, const text::Editor& editor) {
    if (editor.find_bar())
        if (auto at = on_popup_part(ev, node, editor.find_bar_rect())) return *at;
    if (editor.completing())
        for (const Rect part : {editor.completion_rect(), editor.completion_about_rect()})
            if (auto at = on_popup_part(ev, node, part)) return *at;
    return ev;
}

// A text node redraws on an edit, a language change, new marks, a refreshed completion or hover,
// and a caret moved from outside: what its view or editor shows may have changed.
std::function<Connection(std::function<void()>)> text_wakeup(text::Document& doc) {
    return [&doc](std::function<void()> dirty) {
        std::vector<Connection> links;
        links.push_back(doc.on_change().connect([dirty](const text::Change&) { dirty(); }));
        links.push_back(doc.on_language_change().connect([dirty] { dirty(); }));
        links.push_back(doc.on_marks_change().connect([dirty] { dirty(); }));
        links.push_back(doc.on_completion_refresh().connect([dirty] { dirty(); }));
        links.push_back(doc.on_completion_about_refresh().connect([dirty] { dirty(); }));
        links.push_back(doc.on_hover_refresh().connect([dirty] { dirty(); }));
        links.push_back(doc.on_caret().connect([dirty](const text::Position&) { dirty(); }));
        links.push_back(doc.on_focus_request().connect([dirty](const text::CaretHost*) { dirty(); }));
        return connected_all(std::move(links));
    };
}

// A code view's highlighting moves on past the screen a batch a frame (~3 ms), the tree's tick
// drawing it again until it is done. The light on a jump's line fades by the same tick.
void highlight_in_idle_time(WidgetNode& node, text::View& view) {
    constexpr std::size_t batch = 4000;
    const bool behind = view.highlight_ahead(batch);
    if (behind || view.glowing()) node.redraw_at = std::chrono::steady_clock::now() + std::chrono::milliseconds(16);
    else node.redraw_at.reset();
}

// The view's scrollbar: a leaf that scrolls its own content shows it like a scroll container's.
void publish_inner_scroll(WidgetNode& node, const text::View& view) {
    const float pad = view.options().padding;
    const Rect viewport{Point{X{pad}, Y{pad}}, Size{Width{node.canvas_bounds.extent.w.raw() - 2.f * pad}, view.viewport_h}};
    if (view.content_h.raw() > view.viewport_h.raw())
        node.inner_scroll = WidgetNode::InnerScroll{viewport, view.content_h, view.scroll};
    else
        node.inner_scroll.reset();
}

// An editor, or a page to read, as a leaf: its view where the tree scrolls it (an aliasing pointer into the editor),
// a text-input role so typed text and editing shortcuts reach it, the caret shown when focused.
bool has_no_text(const text::Document& doc) { return doc.size() == 1 && doc[0].text.empty(); }

Node text_editor_node(text::Document& doc, std::shared_ptr<text::Editor> editor, WidgetId& next_id) {
    Node n;
    n.id = next_id++;
    n.is_leaf = true;
    n.layout_kind = LayoutKind::Canvas;
    n.on_change = text_wakeup(doc);
    n.when_empty = [] { return std::string{}; };   // vb.when_empty finds it by this
    const bool page = editor->options().page;
    if (!page) n.on_focus_request = [&doc, host = editor.get()](FocusCallback focus) {
        if (const FocusAsk waited = doc.take_focus_wanted()) focus(waited);
        return doc.on_focus_request().connect([&doc, focus, host](const text::CaretHost* asked) {
            if (asked == host) focus(doc.focus_ask());
        });
    };
    n.build_widget = [&doc, editor, page](WidgetNode& wn) {
        wn.on_focused = [&doc] { doc.on_focus().emit(); };
        wn.set_state(std::shared_ptr<text::View>(editor, &editor->view));
        wn.focus_policy = FocusPolicy::tab_and_click;
        wn.visual_state.cursor = CursorShape::Text;
        // A page takes text only in its find bar: else Up, Down and letters are the window's.
        wn.access = [editor, page] {
            AccessInfo a;
            if (!page || editor->find_bar()) a.role = Role::MultilineTextInput;
            return a;
        };
        wn.access_parts = [editor] { return editor->view.access_parts(); };
        // Tab indents code; with the completions open, every key is theirs first (Tab takes one).
        wn.keeps_keys = [editor](const KeyPress& k) {
            const auto* bar = editor->find_bar() ? &*editor->find_bar() : nullptr;
            const bool in_box = bar && bar->focus != text::FindBar::Focus::text;
            const bool find_key = k.key == keys::enter || k.key == keys::escape || k.key == keys::f3
                                  || (in_box && k.key == keys::tab);
            const bool open_find = mods::shortcut(k.mods) && !(k.mods & mods::shift) && (k.key == keys::f || k.key == keys::h);   // before any menu's
            const bool several = editor->selections().size() > 1 && k.key == keys::escape;
            const bool selected = editor->options().page && !editor->selection().empty();
            const bool of_page = editor->options().page && !in_box && mods::shortcut(k.mods) && (k.key == keys::a || (selected && k.key == keys::c));
            const bool hinted = (editor->has_call_hint() || editor->suggesting()) && k.key == keys::escape;
            const bool filling = editor->in_snippet() && !in_box && (k.key == keys::tab || k.key == keys::escape);
            return editor->completing() || several || hinted || filling || of_page || (selected && k.key == keys::escape) || (bar && find_key) || open_find || (k.key == keys::tab && editor->options().tab_inserts)
                || (k.key == keys::space && (k.mods & mods::ctrl) && editor->has_completer());
        };
        wn.key_is_command = [editor](const KeyPress& k) { return editor->runs_find_command(k); };
        wn.keeps_wheel = [editor](const MouseScroll& ms) { return ms.dy.raw() != 0.f && (editor->hover_scrolls() || editor->completions_scroll()); };
        wn.record = [&doc, editor](WidgetNode& node) {
            static const Theme fallback{};
            const Theme& theme = node.theme ? *node.theme : fallback;
            node.draws.clear();
            if (!node.visual_state.hovered) editor->hover_clear();
            editor->show_suggestion(node.visual_state.focused);
            auto marks = editor->view.marks;
            if (!node.visual_state.focused) editor->view.marks.reset();   // no caret or selection unfocused
            editor->view.draw(node.draws, node.canvas_bounds.extent, theme);
            editor->view.marks = marks;
            if (node.when_empty && has_no_text(doc)) {
                const Width gutter{editor->view.gutter_width()};
                const Size whole = node.canvas_bounds.extent;
                draw_when_empty(node.draws, node.when_empty(), Rect{Point{X{gutter.raw()}, Y{0}}, Size{whole.w - gutter, whole.h}}, theme);
            }
            node.overlay_draws.clear();
            if (editor->find_bar()) {
                render::DrawList bar;
                editor->draw_find_bar(bar, node.canvas_bounds.extent, theme);
                append_placed(node, std::move(bar), editor->find_bar_rect().origin);
            }
            if (node.visual_state.focused) {
                render::DrawList list;
                editor->draw_completions(list, window_around(node), theme);
                append_placed(node, std::move(list), editor->completion_rect().origin);
                render::DrawList hint;
                editor->draw_call_hint(hint, node.canvas_bounds.extent, theme);
                append_placed(node, std::move(hint), editor->call_hint_rect().origin);
            } else {
                editor->close_completion();
            }
            editor->hover_tick(std::chrono::steady_clock::now());
            editor->draw_hover(node.overlay_draws, node.canvas_bounds.extent, theme);
            publish_inner_scroll(node, editor->view);
            highlight_in_idle_time(node, editor->view);
            for (const auto& wake : {editor->hover_wake(), editor->view.moves_at()})
                if (wake) node.redraw_at = node.redraw_at ? std::min(*node.redraw_at, *wake) : *wake;
            const bool grew = editor->view.whole_height_changed();
            if (grew) mark_relayout(node);
            if (node.canvas_text_height && node.visual_state.focused && !grew)
                if (const auto caret = editor->caret_to_reveal()) node.to_reveal = caret;
            if (editor->take_view_moved() || grew || node.to_reveal) node.redraw_at = std::chrono::steady_clock::now();
        };
        wn.record(wn);
        wn.wire = [editor, page](WidgetNode& node) {
            if (!page) node.first_refusal = [editor, &node](const InputEvent& ev) {
                const bool taken = editor->taken_by_application(ev);
                node.dirty = node.dirty || taken;
                return taken;
            };
            node.connections.push_back(node.on_input.connect([editor, &node](const InputEvent& ev) {
                const Theme* theme = node.theme;
                if (editor->handle(on_popups(ev, node, *editor), theme ? theme->clipboard : nullptr, theme ? theme->url_opener : nullptr))
                    node.dirty = true;
                node.visual_state.cursor = editor->cursor();
            }));
        };
    };
    return n;
}

} // namespace

ViewBuilder::TextHandle ViewBuilder::code_editor(text::Document& doc, std::string_view language, bool read_only) {
    return text_editor(doc, {.view = {.family = render::FontRole::Mono, .wrap = false,
                                      .highlighter = language.empty() ? nullptr : text::highlighter(language),
                                      .line_numbers = true, .current_line = true, .minimap = true},
                             .read_only = read_only, .tab_inserts = !read_only, .auto_indent = true, .close_pairs = !read_only, .match_brackets = true,
                             .complete = text::document_words(language.empty() ? nullptr : &text::language(language))});
}

ViewBuilder::TextHandle ViewBuilder::log_view(text::Document& doc) {
    return text_editor(doc, {.view = {.family = render::FontRole::Mono, .wrap = false, .line_numbers = false,
                                      .follow_tail = true},
                             .read_only = true});
}

ViewBuilder::TextHandle ViewBuilder::code_view(text::Document& doc, std::string_view language) {
    return text_editor(doc, {.view = {.family = render::FontRole::Mono, .wrap = false,
                                      .highlighter = language.empty() ? nullptr : text::highlighter(language)},
                             .read_only = true});
}

ViewBuilder::TextHandle ViewBuilder::text_editor(text::Document& doc, text::EditorOptions options) {
    auto editor = std::make_shared<text::Editor>(doc, std::move(options));
    current_parent().children.push_back(text_editor_node(doc, editor, tree_.next_id_));
    current_parent().children.back().in_code = code_name(&doc, CodeNames::Kind::Part);
    return {current_parent().children.back(), placed_, std::shared_ptr<text::View>(editor, &editor->view), editor};
}

ViewBuilder::TextHandle ViewBuilder::text_view(text::Document& doc, text::ViewOptions options) {
    auto page = std::make_shared<text::Editor>(doc, text::EditorOptions{.view = std::move(options), .read_only = true, .page = true});
    current_parent().children.push_back(text_editor_node(doc, page, tree_.next_id_));
    current_parent().children.back().in_code = code_name(&doc, CodeNames::Kind::Part);
    return {current_parent().children.back(), placed_, std::shared_ptr<text::View>(page, &page->view), nullptr, previewed_};
}

namespace {
// Runs `after` once the node's record has drawn it (its view's scroll is current then).
void after_record(Node& n, std::function<void(WidgetNode&)> after) {
    n.build_widget = [build = std::move(n.build_widget), after = std::move(after)](WidgetNode& wn) {
        build(wn);
        wn.record = [record = std::move(wn.record), after](WidgetNode& node) {
            record(node);
            after(node);
        };
    };
}

// The editor's top line published as it scrolls.
void publish_top(Node& editor, std::shared_ptr<EditorScroll> scroll) {
    after_record(editor, [scroll](WidgetNode&) {
        const double top = scroll->view->line_at_top();
        if (top != scroll->top.get()) scroll->top.set(top);
    });
}
} // namespace

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::follow_editor() && {
    assert(previewed && ".follow_editor() is for a text_view in a previewed_editor's preview");
    if (!previewed) return std::move(*this);
    node_ref.dependencies.push_back(view_builder_detail::adapt_on_change(previewed->top));
    auto applied = std::make_shared<double>(-1.0);   // the editor line last followed
    // Before the draw: the view scrolls to the editor's line, then draws there.
    node_ref.build_widget = [build = std::move(node_ref.build_widget), scroll = previewed, view = view,
                             applied](WidgetNode& wn) {
        build(wn);
        wn.record = [record = std::move(wn.record), scroll, view, applied](WidgetNode& node) {
            const double top = scroll->top.get();
            if (top != *applied) {
                *applied = top;
                view->scroll_to_line(text::preview_line(view->document(), top));
            }
            record(node);
        };
        wn.record(wn);
    };
    return std::move(*this);
}

void ViewBuilder::previewed_editor(text::Document& doc, std::string_view language, Field<bool>& shown,
                                   std::function<void(ViewBuilder&)> preview, std::string_view button) {
    struct State {
        std::shared_ptr<EditorScroll> scroll = std::make_shared<EditorScroll>();
        Field<Button> toggle;
        std::vector<Connection> links;
        bool built = false;
    };
    auto state = std::make_shared<State>();
    state->toggle.set(Button{.text = std::string(button), .primary = false, .checked = shown.get()});
    state->links.push_back(state->toggle.on_change().connect([&shown](const Button& b) {
        if (b.checked && *b.checked != shown.get()) shown.set(*b.checked);
    }));
    state->links.push_back(shown.on_change().connect([weak = std::weak_ptr<State>(state)](const bool& on) {
        auto state = weak.lock();
        if (!state) return;
        auto b = state->toggle.get();
        if (b.checked == on) return;
        b.checked = on;
        state->toggle.set(b);
    }));
    placed_.insert(&shown);
    auto built_shown = std::make_shared<std::optional<bool>>();
    const std::string key = "previewed_editor:" + std::to_string(reinterpret_cast<std::uintptr_t>(state.get()));
    Node& c = add_container(LayoutKind::Column);
    c.on_change = view_builder_detail::adapt_on_change(shown);
    c.content_stale = [&shown, built_shown] { return *built_shown != shown.get(); };
    c.build_content = [&tree = tree_, &doc, lang = std::string(language), &shown, preview = std::move(preview), state,
                       built_shown, key, has_button = !button.empty()](Node& target) {
        *built_shown = shown.get();
        ViewBuilder vb{tree, target};
        // The button lies over the editor's top, left of its minimap; the preview begins under it.
        const float button_row = has_button ? 34.f : 0.f;
        vb.layers([button_row] { return std::vector<Rect>{Rect{Point{X{0}, Y{0}}, Size{Width{1e6f}, Height{button_row}}}}; }, [&] {
            vb.hstack([&] {
                vb.keep_as(key, [&] {
                    auto editor = vb.code_editor(doc, lang);
                    if (!state->scroll->view) {   // the first build's editor is the one kept
                        state->scroll->view = editor.view;
                        publish_top(editor.node_ref, state->scroll);
                    }
                });
                if (shown.get()) {
                    vb.handle();
                    vb.previewed_ = state->scroll;
                    vb.vstack([&] {
                        if (has_button) vb.gap(button_row);
                        preview(vb);
                    });
                    vb.previewed_.reset();
                }
            });
            vb.hstack([&] {
                if (!has_button) return;
                vb.spacer();
                vb.widget(state->toggle);
                vb.gap(shown.get() ? 8.f : 100.f);   // clear of the minimap, when it is at the right edge
            });
        });
    };
}
} // namespace prism::app

namespace prism::app::view_builder_detail {

void wire_list_signals(Node& container, core::hub_detail::ReceiverList& inserted,
                       core::hub_detail::ReceiverList& removed, core::hub_detail::ReceiverList& updated) {
    const auto follow = [](core::hub_detail::ReceiverList& changed) {
        return [&changed](size_t, std::function<void()> cb) { return changed.connect_any(std::move(cb)); };
    };
    container.vlist_on_insert = follow(inserted);
    container.vlist_on_remove = follow(removed);
    container.vlist_on_update = follow(updated);
}

std::function<Connection(std::function<void()>)> connector_of(core::hub_detail::ReceiverList& changed) {
    return [&changed](std::function<void()> cb) { return changed.connect_any(std::move(cb)); };
}

void add_enabler(Node& node, const Enabler& e) {
    node.enablers.push_back(e);
    for (auto& c : node.children) add_enabler(c, e);
}

Node bar_with_menu(Node bar, Field<ContextMenu>& menu, WidgetId& next_id) {
    Node column;
    column.id = next_id++;
    column.is_leaf = false;
    column.layout_kind = LayoutKind::Column;
    column.children.push_back(std::move(bar));
    column.children.push_back(node_leaf(menu, next_id));
    return column;
}

} // namespace prism::app::view_builder_detail

namespace prism::app {

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::headers(std::vector<std::string> hdrs) {
    if (node_ref.table_state)
        node_ref.table_state->header_overrides = std::move(hdrs);
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::columns(Field<std::vector<size_t>>& shown) {
    placed_ref.insert(&shown);
    if (node_ref.table_state) node_ref.table_state->app_columns = &shown;
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::selection(Field<std::vector<size_t>>& rows) {
    placed_ref.insert(&rows);
    node_ref.view_dependencies.push_back(view_builder_detail::adapt_on_change(rows));
    if (auto ts = node_ref.table_state) {
        ts->app_selection = &rows;
        ts->app_selection_watch = rows.on_change().connect([raw = ts.get()](const std::vector<size_t>& r) {
            if (raw->selected_row.get() && !std::ranges::binary_search(r, *raw->selected_row.get()))
                raw->selected_row.set(r.empty() ? std::nullopt : std::optional{r.front()});
            if (raw->anchor_row && !std::ranges::binary_search(r, *raw->anchor_row)) raw->anchor_row.reset();
        });
        if (ts->follow_rows) ts->row_shift_watch = ts->follow_rows(rows);
    }
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::filter(bool fuzzy) {
    if (auto ts = node_ref.table_state) {
        ts->filter_shown = true;
        ts->filter_fuzzy.set(fuzzy);
    }
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::filter(Field<std::string>& text, bool fuzzy) {
    placed_ref.insert(&text);
    node_ref.view_dependencies.push_back(view_builder_detail::adapt_on_change(text));
    if (auto ts = node_ref.table_state) {
        ts->filter_shown = true;
        ts->app_filter = &text;
        ts->filter_fuzzy.set(fuzzy);
    }
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::fuzzy(Field<bool>& on) {
    placed_ref.insert(&on);
    node_ref.view_dependencies.push_back(view_builder_detail::adapt_on_change(on));
    if (auto ts = node_ref.table_state) ts->app_fuzzy = &on;
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::sort(size_t column, bool descending) {
    if (node_ref.table_state)
        node_ref.table_state->sort.set(SortSpec{column, descending});
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::sort(Field<std::optional<SortSpec>>& spec) {
    placed_ref.insert(&spec);
    node_ref.view_dependencies.push_back(view_builder_detail::adapt_on_change(spec));
    if (auto ts = node_ref.table_state) {
        ts->sort.set(spec.get());
        ts->app_sort_watch = spec.on_change().connect([raw = ts.get()](const auto& s) { raw->sort.set(s); });
        ts->app_sort_report = ts->sort.on_change().connect([&spec](const auto& s) { spec.set(s); });
    }
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::on_activate(std::function<void(size_t)> open) {
    if (node_ref.table_state) node_ref.table_state->on_activate = std::move(open);
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::on_cell_click(std::function<void(CellPlace)> clicked) {
    if (node_ref.table_state) node_ref.table_state->on_cell_click = std::move(clicked);
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::reveal(Field<std::optional<size_t>>& row) {
    placed_ref.insert(&row);
    node_ref.view_dependencies.push_back(view_builder_detail::adapt_on_change(row));
    if (node_ref.table_state) node_ref.table_state->app_reveal = &row;
    return *this;
}

ViewBuilder::TableBuilder& ViewBuilder::TableBuilder::stretch(size_t column) {
    if (node_ref.table_state) node_ref.table_state->stretch_column = column;
    return *this;
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::minimap(bool on) && {   // code_editor has one
    view->show_minimap(on);
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::line_numbers(bool on) && {   // code_editor has them; without, no gutter either
    view->number_lines(on);
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::tinted() && {
    view->tint(true);
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::rows(int n) && {
    node_ref.canvas_text_height = [view = view, n](const Theme& t) { return view->height_of_rows(n, t); };
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::grows() && {
    view->show_minimap(false);
    node_ref.canvas_text_height = [view = view](const Theme&) { return view->ask_whole_height(); };
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::tooltip(std::string text) && {
    node_ref.tooltip = std::move(text);
    node_ref.tooltip_live = nullptr;
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::tooltip(std::function<std::string()> says) && {
    node_ref.tooltip = says();
    node_ref.tooltip_live = std::move(says);
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::highlights(Field<std::vector<text::Range>>& ranges) && {
    placed_ref.insert(&ranges);
    node_ref.dependencies.push_back(view_builder_detail::adapt_on_change(ranges));
    view->decorations = &ranges;
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::caret(Field<text::Range>& selection) && {
    assert(editor && ".caret() is for an editor, not a text_view");
    if (editor) editor->publish_caret(selection);
    placed_ref.insert(&selection);
    node_ref.dependencies.push_back(view_builder_detail::adapt_on_change(selection));
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::peers(Field<std::vector<text::PeerMark>>& marks) && {
    placed_ref.insert(&marks);
    node_ref.dependencies.push_back(view_builder_detail::adapt_on_change(marks));
    view->peers = &marks;
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::find(text::FindOptions options) && {
    assert(editor && ".find() is for an editor, not a text_view");
    if (editor) editor->set_find_options(options);
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::focus_on_open() && { node_ref.focus_on_open = true; return std::move(*this); }

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::complete(text::Completer source) && {
    assert(editor && ".complete() is for an editor, not a text_view");
    if (editor) editor->set_completer(std::move(source));
    return std::move(*this);
}

ViewBuilder::TextHandle&& ViewBuilder::TextHandle::complete(std::vector<std::string> words) && {
    return std::move(*this).complete(text::from_list(std::move(words)));
}

ViewBuilder::LeafHandle&& ViewBuilder::LeafHandle::tooltip(std::string text) && {
    node_ref.tooltip = std::move(text);
    node_ref.tooltip_live = nullptr;
    return std::move(*this);
}

ViewBuilder::LeafHandle&& ViewBuilder::LeafHandle::tooltip(std::function<std::string()> says) && {
    node_ref.tooltip = says();
    node_ref.tooltip_live = std::move(says);
    return std::move(*this);
}

ViewBuilder::LeafHandle&& ViewBuilder::LeafHandle::tooltip(Field<std::string>& says) && {
    return std::move(*this).tooltip([&says] { return says.get(); });
}

ViewBuilder::LeafHandle&& ViewBuilder::LeafHandle::focus_on_open() && { node_ref.focus_on_open = true; return std::move(*this); }

Node ViewBuilder::form_label(const std::string& label) {
    auto label_field = std::make_shared<Field<Label<std::string>>>(Label<std::string>{.value = label});
    auto leaf = node_leaf(*label_field, tree_.next_id_);
    leaf.build_widget = [label_field, build = std::move(leaf.build_widget)](WidgetNode& wn) mutable {
        wn.edit_state = std::shared_ptr<void>(label_field);
        build(wn);
    };
    return leaf;
}

ViewBuilder::PartHandle&& ViewBuilder::PartHandle::on_press(std::function<void(int clicks)> told) && {
    node_ref.on_press = std::move(told);
    return std::move(*this);
}

void ViewBuilder::previewed_editor(text::Document& doc, std::string_view language, bool shown,
                                   std::function<void(ViewBuilder&)> preview, std::string_view button) {
    auto own = std::make_shared<Field<bool>>(shown);
    previewed_editor(doc, language, *own, [own, preview = std::move(preview)](ViewBuilder& vb) { preview(vb); }, button);
}

ViewBuilder::ListTabsHandle&& ViewBuilder::ListTabsHandle::closable(std::function<bool(std::size_t)> can_close) && {
    options->closable = can_close ? std::move(can_close) : [](std::size_t) { return true; };
    return std::move(*this);
}

ViewBuilder::ListTabsHandle&& ViewBuilder::ListTabsHandle::reorderable() && {
    options->reorderable = true;
    return std::move(*this);
}

void ViewBuilder::context_menu(Field<ContextMenu>& menu) { widget(menu); }

void ViewBuilder::dialog(Field<Dialog>& d) { dialog(d, [](ViewBuilder&) {}); }

} // namespace prism::app
