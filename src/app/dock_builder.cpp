// Builds a dock (doc/design/drag-and-docking.md) through the builder's public API (stacks, tabs,
// splits, drag roles), and defines ViewBuilder::dock, which places the container these build into.

#include <prism/app/dock_builder.hpp>

#include <prism/app/widget_tree.hpp>
#include <prism/ui/dock.hpp>
#include <prism/ui/size_grip.hpp>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <ranges>
#include <string>
#include <vector>

namespace prism::app::dock_builder {

using DockPanel = ViewBuilder::DockPanel;
using DockTabMenu = ViewBuilder::DockTabMenu;

// What a dock keeps between builds: its panels, the layout it built last, and the fields its
// tab groups and splits use, with the links writing their changes back into the layout.
struct DockState {
    std::vector<std::string> names;
    DockNode built;
    std::deque<Field<TabBar<>>> tabs;        // a deque: fields never move once made
    std::deque<Field<SplitSizes>> splits;
    std::deque<Field<SideBar>> side_bars;
    std::deque<Field<SizeGrip<Orientation::Horizontal>>> grips_across;   // open side panels' inner edges
    std::deque<Field<SizeGrip<Orientation::Vertical>>> grips_down;
    std::vector<WidgetId> side_bar_ids;           // their containers: a press there is not "outside"
    std::vector<Connection> links;
    std::vector<std::string> floating;            // as built last
    std::vector<AutoHidden> auto_hidden;          // as built last
    std::map<std::string, std::size_t> closings;  // of each document: opened again, it is another page
    std::vector<std::string> closed_keys;         // of the pages closed since it was built last
    bool opened_again = false;                    // since then too
    std::map<std::string, WindowId> windows;      // floating panels' windows (0: asked for, not open yet)
    std::function<void(const std::string&)> shown;   // a group showed this panel (the user picked its tab)
    DockTabMenu tab_menu;
    std::deque<Field<ContextMenu>> tab_menus;     // a tab group's menu, its items set on each right press
};

// What dragging a dock's tab carries: which dock, which panel.
struct PanelDrag {
    const void* dock;
    std::string name;
};

// The node at `path` (child indices from the root).
DockNode& node_at(DockNode& root, const std::vector<std::size_t>& path) {
    DockNode* n = &root;
    for (auto i : path) n = &n->parts[i];
    return *n;
}

const DockPanel& panel(const std::vector<DockPanel>& panels, const std::string& name) {
    return *std::ranges::find(panels, name, &DockPanel::name);
}

// The panel, or none: a tab built before its document closed asks until the dock rebuilds.
const DockPanel* find_panel(const std::vector<DockPanel>& panels, const std::string& name) {
    auto it = std::ranges::find(panels, name, &DockPanel::name);
    return it == panels.end() ? nullptr : &*it;
}

// Closes panel `name`: its own action (a document leaves its list), else it is kept aside in the
// layout's closed panels.
void close(const std::vector<DockPanel>& panels, DockState& state, Field<DockLayout>& layout,
                  const std::string& name) {
    auto* p = find_panel(panels, name);
    if (p && p->on_close) {
        auto action = p->on_close;   // a copy: running it replaces the panels
        action();
    } else {
        layout.set(close_panel(fitted(layout.get(), state.names), name));
    }
}

// What dragging a floating card's title bar carries: which dock, which panel, and where in the
// card it was pressed (so it lands where the pointer lets it go).
struct CardDrag {
    const void* dock;
    std::string name;
    Point grab;
};

// The key a panel's built widgets are kept under: in a group, in a card, wherever it moves. Not
// that of a closed document of the same name.
std::string panel_key(const DockState& state, const std::string& name) {
    auto closings = state.closings.find(name);
    return std::format("{}/{}/{}", static_cast<const void*>(&state), closings == state.closings.end() ? 0 : closings->second, name);
}

// Where the dock's parts write the user's changes (a shown tab, split sizes): the layout's node at
// `path`, the layout fitted first so that paths agree with what was built.
struct Place {
    DockState& state;
    const std::vector<DockPanel>& panels;
    Field<DockLayout>& layout;
    WidgetTree& tree;
    std::vector<std::size_t> path;

    void write_back(auto edit) const {
        auto l = fitted(layout.get(), state.names);
        edit(node_at(l.root, path));
        layout.set(std::move(l));
    }
    Place at(std::size_t part) const {
        auto sub = path;
        sub.push_back(part);
        return {state, panels, layout, tree, std::move(sub)};
    }
};

// A tab of this dock, or one of its floating cards: the panel's name; none for anything else.
const std::string* dragged_panel(const std::any& v, const void* dock_id) {
    if (auto* p = std::any_cast<PanelDrag>(&v); p && p->dock == dock_id) return &p->name;
    if (auto* c = std::any_cast<CardDrag>(&v); c && c->dock == dock_id) return &c->name;
    return nullptr;
}

bool closable_tab(const std::vector<DockPanel>& panels, const std::string& name) {
    auto* p = find_panel(panels, name);
    return p && p->closable;
}

// One item of a tab's menu, and what choosing it does (none for a separator).
struct TabMenuEntry {
    MenuItem item;
    std::function<void()> run{};
};

// Close, if the tab has a close button; Close others, if another tab of its group does.
std::vector<TabMenuEntry> built_in_tab_entries(const Place& where, const std::vector<std::string>& names,
                                                      const std::string& name) {
    std::vector<TabMenuEntry> out;
    if (closable_tab(where.panels, name))
        out.push_back({{.text = "Close"}, [where, name] { close(where.panels, where.state, where.layout, name); }});
    if (std::ranges::any_of(names, [&](const std::string& n) { return n != name && closable_tab(where.panels, n); }))
        out.push_back({{.text = "Close others"}, [where, names, name] {
            for (auto& n : names)
                if (n != name && closable_tab(where.panels, n)) close(where.panels, where.state, where.layout, n);
        }});
    return out;
}

std::vector<TabMenuEntry> app_tab_entries(const Place& where, const std::string& name) {
    auto& state = where.state;
    if (!state.tab_menu.items) return {};
    std::vector<TabMenuEntry> out;
    for (auto& item : state.tab_menu.items(name)) {
        auto run = item.separator ? std::function<void()>{}
                                  : [&state, name, text = item.text] {
                                        if (state.tab_menu.picked) state.tab_menu.picked(name, text);
                                    };
        out.push_back({item, run});
    }
    return out;
}

// The menu of tab `name`: the built-in items, a separator, then the app's.
std::vector<TabMenuEntry> tab_menu_entries(const Place& where, const std::vector<std::string>& names,
                                                  const std::string& name) {
    auto out = built_in_tab_entries(where, names, name);
    auto app = app_tab_entries(where, name);
    if (!out.empty() && !app.empty()) out.push_back({{.separator = true}});
    out.insert(out.end(), app.begin(), app.end());
    return out;
}

bool on_guide(DropPlace at) {
    return std::ranges::any_of(dock_guide(at.size), [&](const auto& b) { return b.second.contains(at.at); });
}

// A group takes a panel's tab dropped on its middle (into its tabs) or an edge (a new group beside
// it); a floating card only on its guide's buttons, which it claims over a card lying on it --
// anywhere else, a card is moved.
DragRole group_drop_role(const Place& where, std::string anchor) {
    const void* dock_id = &where.state;
    return {.accepts = [dock_id](const std::any& v) { return dragged_panel(v, dock_id) != nullptr; },
            .drop = [&state = where.state, &layout = where.layout, anchor = std::move(anchor)](const std::any& v, DropPlace at) {
                auto fit = fitted(layout.get(), state.names);
                if (auto* card = std::any_cast<CardDrag>(&v))
                    layout.set(dock_floating(std::move(fit), card->name, anchor, dock_zone(at)));
                else
                    layout.set(move_panel(std::move(fit), std::any_cast<const PanelDrag&>(v).name, anchor, dock_zone(at)));
            },
            .zones = true,
            .claims = on_guide,
            .takes_at = [](const std::any& v, DropPlace at) { return !std::any_cast<CardDrag>(&v) || on_guide(at); }};
}

// The dock's own container: four buttons at the middle of its edges dock a panel along that
// whole side of the dock (a new top-level split), and one beside each auto-hides it on that edge's
// side bar. Elsewhere on it, the group under it takes the drop: `claims` is only true over one of
// those buttons.
DragRole dock_outer_role(DockState& state, Field<DockLayout>& layout) {
    const void* dock_id = &state;
    return {.accepts = [dock_id](const std::any& v) { return dragged_panel(v, dock_id) != nullptr; },
            .drop = [&state, &layout, dock_id](const std::any& v, DropPlace at) {
                auto fit = fitted(layout.get(), state.names);
                auto& name = *dragged_panel(v, dock_id);
                if (auto bar = dock_side_bar_zone(at)) return layout.set(auto_hide_panel(std::move(fit), name, *bar));
                auto side = dock_edge_zone(at);
                if (!side) return;
                layout.set(std::any_cast<CardDrag>(&v) ? dock_floating_at_edge(std::move(fit), name, *side)
                                                        : dock_panel_at_edge(std::move(fit), name, *side));
            },
            .edge_zones = true,
            .claims = [](DropPlace at) { return dock_edge_zone(at).has_value() || dock_side_bar_zone(at).has_value(); }};
}

// The places in `names` of the panels with a dot: those that have news, and those the app marked.
std::vector<std::size_t> news_among(const DockLayout& layout, const std::vector<std::string>& names) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (std::ranges::contains(layout.news, names[i]) || std::ranges::contains(layout.marked, names[i])) out.push_back(i);
    return out;
}

// The places in `names` of the panels where something is at work.
std::vector<std::size_t> busy_among(const DockLayout& layout, const std::vector<std::string>& names) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < names.size(); ++i)
        if (std::ranges::contains(layout.busy, names[i])) out.push_back(i);
    return out;
}

// What the layout says of each of `names`: of its news, or the app's text for it.
std::vector<std::string> said_by(const DockLayout& layout, const std::vector<std::string>& names) {
    return names | std::views::transform([&](const std::string& name) {
               if (const auto it = layout.news_says.find(name); it != layout.news_says.end()) return it->second;
               const auto it = layout.tooltips.find(name);
               return it == layout.tooltips.end() ? std::string{} : it->second;
           }) | std::ranges::to<std::vector>();
}

// Of each of `names`, what `by_panel` holds for it; `none` where it holds nothing.
template <typename T>
std::vector<T> by_tab(const std::map<std::string, T>& by_panel, const std::vector<std::string>& names, T none = {}) {
    return names | std::views::transform([&](const std::string& name) {
               const auto it = by_panel.find(name);
               return it == by_panel.end() ? none : it->second;
           }) | std::ranges::to<std::vector>();
}

// simplify: a group's tabs only; a floating card's, a window's and a side bar's keep the panel's own title and no icon.
TabBar<> group_tabs(const DockLayout& fit, std::size_t active, const std::vector<std::string>& names) {
    return {.selected = active, .news = news_among(fit, names), .busy = busy_among(fit, names), .says = said_by(fit, names),
            .titles = by_tab(fit.titles, names), .icons = by_tab(fit.icons, names), .tones = by_tab(fit.tones, names)};
}

// A group: its panels as tabs, every group a lone panel too, since a tab is what the user drags
// to move a panel. A panel is kept under the dock and its name, so a moved one keeps its widgets;
// a tab let go outside the window floats its panel.
void place_group(ViewBuilder& vb, const Place& where, const DockNode& node) {
    auto& bar = where.state.tabs.emplace_back(group_tabs(fitted(where.layout.get(), where.state.names), node.active, node.panels));
    auto names = node.panels;
    where.state.links.push_back(bar.on_change().connect([where, names](const TabBar<>& b) {
        auto now = fitted(where.layout.get(), where.state.names);
        if (node_at(now.root, where.path).active == b.selected) return;   // its dots only
        where.write_back([&](DockNode& n) { n.active = b.selected; });
        if (where.state.shown && b.selected < names.size()) where.state.shown(names[b.selected]);
    }));
    // The app shows a panel (the layout's active tab changed, not its structure): the tabs follow.
    where.state.links.push_back(where.layout.on_change().connect([&bar, where, names](const DockLayout& l) {
        auto fit = fitted(l, where.state.names);
        if (!same_structure(fit.root, where.state.built)) return;   // rebuilt next frame anyway
        auto active = node_at(fit.root, where.path).active;
        auto b = group_tabs(fit, active, names);
        if (bar.get() == b) return;
        bar.set(b);
    }));
    const void* dock_id = &where.state;
    auto& menu = where.state.tab_menus.emplace_back(ContextMenu{});
    auto entries = std::make_shared<std::vector<TabMenuEntry>>();   // the last right press's menu
    where.state.links.push_back(on_choice(menu, [entries](std::size_t i) {
        if (i < entries->size() && (*entries)[i].run) (*entries)[i].run();
    }));
    auto open_menu = [where, names, &menu, entries](std::optional<std::size_t> i) {
        *entries = i && *i < names.size() ? tab_menu_entries(where, names, names[*i]) : std::vector<TabMenuEntry>{};
        auto m = menu.get();
        m.items = *entries | std::views::transform(&TabMenuEntry::item) | std::ranges::to<std::vector>();
        menu.set(std::move(m));
    };
    vb.with_drag(group_drop_role(where, names.front()), [&] {
        vb.tabs(bar, [&] {
            for (auto& name : node.panels) {
                auto& p = panel(where.panels, name);
                auto key = panel_key(where.state, name);
                vb.tab(p.title, p.tooltip, [build = p.build, key](ViewBuilder& inner) {
                    inner.keep_as(key, [&] { build(inner); });
                });
            }
        }, {.source = [dock_id, names](std::size_t i, Point) {
                return i < names.size() ? std::any(PanelDrag{dock_id, names[i]}) : std::any{};
            },
            .outside = [&state = where.state, &layout = where.layout, &tree = where.tree](const std::any& v) {
                if (!tree.can_open_windows()) return;
                auto& name = std::any_cast<const PanelDrag&>(v).name;
                layout.set(float_panel(fitted(layout.get(), state.names), name));
            },
            .accepts = [dock_id](const std::any& v) {
                auto* p = std::any_cast<PanelDrag>(&v);
                return p && p->dock == dock_id;
            },
            .drop = [&state = where.state, &layout = where.layout, anchor = names.front()](const std::any& v, std::size_t i) {
                auto& name = std::any_cast<const PanelDrag&>(v).name;
                layout.set(insert_panel(fitted(layout.get(), state.names), name, anchor, i));
            },
            .closable = [names, &panels = where.panels](std::size_t i) {
                auto* p = i < names.size() ? find_panel(panels, names[i]) : nullptr;
                return p && p->closable;
            },
            .close = [names, &panels = where.panels, &state = where.state, &layout = where.layout](std::size_t i) {
                if (i < names.size()) close(panels, state, layout, names[i]);
            },
            .detach = [names, &state = where.state, &layout = where.layout](std::size_t i) {
                if (i < names.size()) layout.set(float_panel(fitted(layout.get(), state.names), names[i]));
            },
            .auto_hide = [names, &state = where.state, &layout = where.layout](std::size_t i) {
                if (i < names.size()) layout.set(auto_hide_panel(fitted(layout.get(), state.names), names[i]));
            },
            .detach_says = "Show in a window of its own",
            .auto_hide_says = "Fold away to the side",
            .menu = &menu,
            .menu_tab = open_menu});
    });
}

void place_part(ViewBuilder& vb, const Place& where, const DockNode& node);

// Where no window can open (the browser): a card's title bar dropped anywhere on the dock moves
// the card there.
DragRole card_move_role(DockState& state, Field<DockLayout>& layout) {
    const void* dock_id = &state;
    return {.accepts = [dock_id](const std::any& v) {
                auto* c = std::any_cast<CardDrag>(&v);
                return c && c->dock == dock_id;
            },
            .drop = [&state, &layout](const std::any& v, DropPlace at) {
                auto& c = std::any_cast<const CardDrag&>(v);
                layout.set(place_card(fitted(layout.get(), state.names), c.name, at.at.x.raw() - c.grab.x.raw(),
                                      at.at.y.raw() - c.grab.y.raw()));
            }};
}

constexpr const char* back_in_dock = "Put back in the dock";

// A floating panel as a card over the dock: its title on a tab bar to drag it by, with the
// button docking it back (and a close button, if it closes), over the panel itself, kept under
// the same key as in a group.
void place_card_of(ViewBuilder& vb, const Place& where, const std::string& name) {
    auto& p = panel(where.panels, name);
    auto& bar = where.state.tabs.emplace_back(TabBar<>{});
    const void* dock_id = &where.state;
    const auto inset = frame_insets(Framing{FrameLook::Card});
    auto again = [&state = where.state, &layout = where.layout, name](auto change) {
        return [&state, &layout, name, change](std::size_t) { layout.set(change(fitted(layout.get(), state.names), name)); };
    };
    vb.card([&] {
        vb.tabs(bar, [&] {
            vb.tab(p.title, p.tooltip, [build = p.build, key = panel_key(where.state, name)](ViewBuilder& inner) {
                inner.keep_as(key, [&] { build(inner); });
            });
        }, {.source = [dock_id, name, inset](std::size_t, Point at) {
                return std::any(CardDrag{dock_id, name, Point{at.x + DX{inset.left}, at.y + DY{inset.top}}});
            },
            .closable = [closable = p.closable](std::size_t) { return closable; },
            .close = [&panels = where.panels, &state = where.state, &layout = where.layout, name](std::size_t) {
                close(panels, state, layout, name);
            },
            .detach = again([](DockLayout l, const std::string& n) { return dock_panel(std::move(l), n); }),
            .detach_says = back_in_dock});
    });
}

// Where auto-hidden panel `name` lies over the dock: along its side, the whole length of it, if
// it is the one open; nowhere (an empty rect) otherwise. Layers keep a rect inside the dock, so
// "the whole length" and "the far side" are just very large.
Rect auto_open_rect(const DockLayout& l, const std::string& name) {
    constexpr float huge = 1e6f;
    auto it = std::ranges::find(l.auto_hidden, name, &AutoHidden::name);
    if (it == l.auto_hidden.end() || l.auto_open != name) return Rect{Point{X{0}, Y{0}}, Size{Width{0}, Height{0}}};
    const float s = auto_hide_size(*it);
    switch (it->side) {
    case DockSide::Left: return {Point{X{0}, Y{0}}, Size{Width{s}, Height{huge}}};
    case DockSide::Right: return {Point{X{huge}, Y{0}}, Size{Width{s}, Height{huge}}};
    case DockSide::Top: return {Point{X{0}, Y{0}}, Size{Width{huge}, Height{s}}};
    case DockSide::Bottom: break;
    }
    return {Point{X{0}, Y{huge}}, Size{Width{huge}, Height{s}}};
}

// The auto-hidden panels as built: a change of one's size alone (its grip dragged) needs no
// rebuild, which would drop the grip in the middle of its drag.
bool same_auto_hidden(const std::vector<AutoHidden>& a, const std::vector<AutoHidden>& b) {
    return std::ranges::equal(a, b, [](AutoHidden x, const AutoHidden& y) {
        x.size = y.size;
        return x == y;
    });
}

// The grip on an open auto-hidden panel's inner edge: dragging it writes the size of its side's panels
// into the layout, which lays the card out again (its layer's rect follows the size), and gives it to
// their grips.
template <Orientation O>
void place_size_grip(ViewBuilder& vb, std::deque<Field<SizeGrip<O>>>& grips, std::vector<Connection>& links,
                            Field<DockLayout>& layout, const AutoHidden& entry) {
    bool grows_forward = entry.side == DockSide::Left || entry.side == DockSide::Top;
    auto& grip = grips.emplace_back(SizeGrip<O>{.size = auto_hide_size(entry), .sign = grows_forward ? 1.f : -1.f});
    vb.widget(grip);
    links.push_back(grip.on_change().connect([&layout, name = entry.name](const SizeGrip<O>& g) {
        const auto& hidden = layout.get().auto_hidden;
        auto it = std::ranges::find(hidden, name, &AutoHidden::name);
        if (it == hidden.end() || auto_hide_size(*it) == g.size) return;
        layout.set(with_side_size(layout.get(), it->side, g.size));
    }));
    links.push_back(layout.on_change().connect([&grip, name = entry.name](const DockLayout& l) {
        auto it = std::ranges::find(l.auto_hidden, name, &AutoHidden::name);
        if (it == l.auto_hidden.end() || auto_hide_size(*it) == grip.get().size) return;
        auto g = grip.get();
        g.size = auto_hide_size(*it);
        grip.set(g);
    }));
}

// The card of an open auto-hidden panel with its grip on the side facing the dock.
void with_grip(ViewBuilder& vb, DockState& state, Field<DockLayout>& layout, const AutoHidden& entry, auto&& card) {
    auto grip_across = [&] { place_size_grip(vb, state.grips_across, state.links, layout, entry); };
    auto grip_down = [&] { place_size_grip(vb, state.grips_down, state.links, layout, entry); };
    // Flush: the grip lies on the card's border, where the pointer looks for it.
    switch (entry.side) {
    case DockSide::Left: vb.flush_hstack([&] { card(); grip_across(); }); break;
    case DockSide::Right: vb.flush_hstack([&] { grip_across(); card(); }); break;
    case DockSide::Top: vb.flush_vstack([&] { card(); grip_down(); }); break;
    case DockSide::Bottom: vb.flush_vstack([&] { grip_down(); card(); }); break;
    }
}

// An auto-hidden panel as a card over the dock, built whether open or not (a closed one has no
// room, so nothing is rebuilt as it opens and closes): its title on a bar whose button docks it
// back, over the panel itself, kept under the same key as in a group. A press outside it, the
// focus leaving it, or Escape in it closes it; its inner edge's grip resizes it.
void place_auto_hidden_card(ViewBuilder& vb, const Place& where, const std::string& name) {
    auto& p = panel(where.panels, name);
    auto& bar = where.state.tabs.emplace_back(TabBar<>{});
    auto& state = where.state;
    auto& layout = where.layout;
    vb.dismissable([&state, &layout, &tree = where.tree, name](WidgetId target) {
        // A side tab decides for itself: it closes its own panel, or opens another in its place.
        if (std::ranges::any_of(state.side_bar_ids, [&](WidgetId bar) { return target && tree.within(target, bar); })) return;
        if (layout.get().auto_open == name) layout.set(close_auto_open(fitted(layout.get(), state.names)));
    }, [&] {
        auto entry = *std::ranges::find(layout.get().auto_hidden, name, &AutoHidden::name);
        with_grip(vb, state, layout, entry, [&] { vb.card([&] {
            vb.tabs(bar, [&] {
                vb.tab(p.title, p.tooltip, [build = p.build, key = panel_key(where.state, name)](ViewBuilder& inner) {
                    inner.keep_as(key, [&] { build(inner); });
                });
            }, {.closable = [closable = p.closable](std::size_t) { return closable; },
                .close = [&panels = where.panels, &state, &layout, name](std::size_t) { close(panels, state, layout, name); },
                .detach = [&state, &layout, name](std::size_t) {
                    layout.set(dock_auto_hidden(fitted(layout.get(), state.names), name));
                }});
        }); });
    });
}

// The dock's layers: the docked panels, then the floating cards (`floating`: in the browser) and
// the auto-hidden panels over them.
void place_layers(ViewBuilder& vb, const Place& where, const DockNode& root,
                         const std::vector<std::string>& floating, const std::vector<std::string>& hidden) {
    vb.layers([&layout = where.layout, floating, hidden] {
        std::vector<Rect> out;
        const auto& l = layout.get();
        for (auto& name : floating) {
            auto p = card_place(l, name);
            out.push_back(Rect{Point{X{p.x}, Y{p.y}}, Size{Width{p.width}, Height{p.height}}});
        }
        for (auto& name : hidden) out.push_back(auto_open_rect(l, name));
        return out;
    }, [&] {
        place_part(vb, where, root);
        for (auto& name : floating) place_card_of(vb, where, name);
        for (auto& name : hidden) place_auto_hidden_card(vb, where, name);
    });
}

// The dock with its floating panels as cards over it, each where its place says.
void place_with_cards(ViewBuilder& vb, const Place& where, const DockNode& root,
                             const std::vector<std::string>& floating, const std::vector<std::string>& hidden) {
    vb.with_drag(card_move_role(where.state, where.layout), [&] { place_layers(vb, where, root, floating, hidden); });
}

// A side bar takes a tab or a card dropped on it: that panel goes there, between its tabs.
DragRole side_bar_role(const Place& where, Field<SideBar>& bar, DockSide side, std::vector<std::string> names) {
    const void* dock_id = &where.state;
    return {.source = [&bar, dock_id, names](const WidgetNode& self, Point at) {
                auto i = side_tab_at(bar.get(), *self.theme, at);
                return i && *i < names.size() ? std::any(PanelDrag{dock_id, names[*i]}) : std::any{};
            },
            .accepts = [dock_id](const std::any& v) { return dragged_panel(v, dock_id) != nullptr; },
            .drop = [&state = where.state, &layout = where.layout, dock_id, side](const std::any& v, DropPlace at) {
                layout.set(auto_hide_panel(fitted(layout.get(), state.names), *dragged_panel(v, dock_id), side, at.slot));
            },
            .slot = [&bar](const WidgetNode& self, Point at) { return side_tab_slot(bar.get(), *self.theme, at); },
            .slot_marker = [&bar](const WidgetNode& self, std::size_t slot) {
                return side_tab_marker(bar.get(), *self.theme, slot);
            }};
}

// The tabs of side `side`'s auto-hidden panels: a press opens one (or closes it, if open), as does
// the pointer resting on it; each is dragged like a group's tab. The bar follows the layout's
// open panel, and writes the user's choice back into it.
void place_side_bar(ViewBuilder& vb, const Place& where, DockSide side, std::vector<std::string> names) {
    auto& state = where.state;
    auto& layout = where.layout;
    auto open_of = [names](const DockLayout& l) -> std::optional<std::size_t> {
        auto it = std::ranges::find(names, l.auto_open);
        return it == names.end() ? std::nullopt : std::optional{static_cast<std::size_t>(it - names.begin())};
    };
    std::vector<std::string> titles, icons, own_tips;
    for (auto& name : names) {
        own_tips.push_back(panel(where.panels, name).tooltip);
        titles.push_back(panel(where.panels, name).title);
        icons.push_back(panel(where.panels, name).icon);
    }
    auto says = [names, own_tips](const DockLayout& fit) {
        auto out = said_by(fit, names);
        for (std::size_t i = 0; i < out.size(); ++i)
            if (out[i].empty()) out[i] = own_tips[i];
        return out;
    };
    const auto now = fitted(layout.get(), state.names);
    auto& bar = state.side_bars.emplace_back(SideBar{.titles = std::move(titles), .icons = std::move(icons), .side = side, .open = open_of(layout.get()), .news = news_among(now, names), .busy = busy_among(now, names), .says = says(now)});
    auto open = [&state, &layout](std::string name) {
        auto l = fitted(layout.get(), state.names);
        if (l.auto_open == name) return;
        l.auto_open = std::move(name);
        layout.set(std::move(l));
    };
    state.links.push_back(bar.on_change().connect([names, open, &layout](const SideBar& b) {
        bool mine = std::ranges::contains(names, layout.get().auto_open);
        if (b.open) open(names[*b.open]);
        else if (mine) open({});   // its own tab closed it (not a hover, nor another side's panel)
    }));
    state.links.push_back(layout.on_change().connect([&bar, &state, names, open_of, says](const DockLayout& l) {
        const auto fit = fitted(l, state.names);
        auto b = bar.get();
        b.open = open_of(l);
        b.news = news_among(fit, names);
        b.busy = busy_among(fit, names);
        b.says = says(fit);
        if (bar.get() == b) return;
        bar.set(std::move(b));
    }));
    state.side_bar_ids.push_back(vb.rests([&bar, names, open] {
        if (auto at = bar.get().hovered; at && *at < names.size()) open(names[*at]);
    }, [&] { vb.with_drag(side_bar_role(where, bar, side, names), [&] { vb.widget(bar); }); }));
}

// The side bars on the dock's edges holding auto-hidden panels, around `body`.
void place_with_side_bars(ViewBuilder& vb, const Place& where, const DockLayout& fit, auto&& body) {
    auto side = [&](DockSide s) {
        if (auto names = auto_hidden_on(fit, s); !names.empty()) place_side_bar(vb, where, s, std::move(names));
    };
    vb.vstack([&] {
        side(DockSide::Top);
        vb.hstack([&] {
            side(DockSide::Left);
            body();
            side(DockSide::Right);
        });
        side(DockSide::Bottom);
    });
}

// A split: its parts side by side or above one another, with handles between them, the sizes
// the user drags written back.
void place_split(ViewBuilder& vb, const Place& where, const DockNode& node) {
    auto& sizes = where.state.splits.emplace_back(SplitSizes{node.sizes});
    where.state.links.push_back(sizes.on_change().connect([where](const SplitSizes& s) {
        where.write_back([&](DockNode& n) { n.sizes = s.value; });
    }));
    auto parts = [&] {
        vb.remember_split(sizes);
        for (std::size_t i = 0; i < node.parts.size(); ++i) {
            if (i > 0) vb.handle();
            place_part(vb, where.at(i), node.parts[i]);
        }
    };
    if (node.vertical) vb.vstack(parts);
    else vb.hstack(parts);
}

void place_part(ViewBuilder& vb, const Place& where, const DockNode& node) {
    if (is_group(node) && node.panels.empty()) vb.vstack([] {});   // every panel floats
    else if (is_group(node)) place_group(vb, where, node);
    else place_split(vb, where, node);
}

// The window's dock button: the panel back in the dock, which then closes the window.
std::function<void(std::size_t)> dock_from_window(const std::shared_ptr<DockState>& state,
                                                         Field<DockLayout>& layout, const std::string& name) {
    return [state, &layout, name](std::size_t) { layout.set(dock_panel(fitted(layout.get(), state->names), name)); };
}

// A floating panel's window: its title on a bar with the button docking it back, as on a card,
// over the panel itself.
std::function<void(ViewBuilder&)> window_of(const DockPanel& p, std::function<void(std::size_t)> docks) {
    auto bar = std::make_shared<Field<TabBar<>>>(TabBar<>{});   // the window's tree outlives this build
    return [bar, title = p.title, build = p.build, docks = std::move(docks)](ViewBuilder& vb) {
        vb.tabs(*bar, [&] {
            vb.tab(title, [build](ViewBuilder& inner) { inner.vstack([&] { build(inner); }); });
        }, {.detach = docks, .detach_says = back_in_dock});
    };
}

// Opens a window for each floating panel that has none, and closes the windows of panels docked
// again. A window that cannot open (no opener: the browser, tests), or that the user closes,
// puts its panel back in the dock.
void float_windows(WidgetTree& tree, const std::shared_ptr<DockState>& state,
                          const std::vector<DockPanel>& panels, Field<DockLayout>& layout) {
    for (auto it = state->windows.begin(); it != state->windows.end();)
        if (std::ranges::contains(state->floating, it->first)) ++it;
        else {
            if (it->second) tree.close_window(it->second);
            it = state->windows.erase(it);
        }
    for (auto& name : state->floating) {
        if (state->windows.contains(name)) continue;
        state->windows[name] = 0;
        auto dock_again = [state, &layout, name] {
            state->windows.erase(name);
            layout.set(dock_panel(fitted(layout.get(), state->names), name));
        };
        auto& p = panel(panels, name);
        tree.request_window({.title = p.title, .build = window_of(p, dock_from_window(state, layout, name)),
                             .on_opened = [state, name, dock_again](WindowId id) {
                                 if (id == 0) dock_again();
                                 else state->windows[name] = id;
                             },
                             .on_closed = dock_again});
    }
}

using DockDocuments = ViewBuilder::DockDocuments;

DockPanel document_panel(const std::shared_ptr<DockDocuments>& docs, const std::string& name) {
    return {.name = name,
            .title = docs->title ? docs->title(name) : name,
            .build = [docs, name](ViewBuilder& vb) { docs->build(vb, name); },
            .closable = true,
            .on_close = [docs, name] {
                auto& list = *docs->names;
                auto it = std::ranges::find(list, name);
                if (it != list.end()) list.erase(static_cast<std::size_t>(it - list.begin()));
            },
            .tooltip = docs->tooltip ? docs->tooltip(name) : std::string{}};
}

// Where a new document goes: beside the one used last, else the last opened still docked, else
// in the start panel's place; none of them docked: "" (the first group).
std::string home_of(DockLayout layout, const DockDocuments& docs, const std::vector<std::string>& opened) {
    std::vector<std::string> candidates;
    if (docs.current) candidates.push_back(docs.current->get());
    candidates.insert(candidates.end(), opened.rbegin(), opened.rend());
    candidates.push_back(docs.start.name);
    for (auto& name : candidates)
        if (!name.empty() && dock_detail::group_of(layout.root, name)) return name;
    return {};
}

// After a document closed: the one its place now shows, else the last opened, else none.
std::string next_current(const DockLayout& layout, const std::vector<std::string>& opened) {
    std::vector<const DockNode*> groups{&layout.root};
    for (std::size_t i = 0; i < groups.size(); ++i)
        for (auto& part : groups[i]->parts) groups.push_back(&part);
    for (auto it = opened.rbegin(); it != opened.rend(); ++it)
        for (auto* g : groups)
            if (is_group(*g) && g->active < g->panels.size() && g->panels[g->active] == *it) return *it;
    return opened.empty() ? std::string{} : opened.back();
}

// The documents' panels follow their list: a new name gets a panel beside the document used last
// (shown, and made current), a removed one loses its panel; the start panel stands in while none
// is open. Setting `current` shows that document. The links returned are the dock node's to keep:
// they end with it (the state they hold must not hold them).
std::shared_ptr<std::vector<Connection>> follow_documents(const std::shared_ptr<DockState>& state,
                             const std::shared_ptr<std::vector<DockPanel>>& panels,
                             std::vector<DockPanel> fixed, DockDocuments documents, Field<DockLayout>& layout) {
    auto docs = std::make_shared<DockDocuments>(std::move(documents));
    auto opened = std::make_shared<std::vector<std::string>>();
    auto sync = [state, panels, fixed = std::move(fixed), docs, opened, &layout](bool first = false) {
        std::vector<std::string> now(docs->names->begin(), docs->names->end());
        auto all = fixed;
        if (now.empty() && !docs->start.name.empty()) all.push_back(docs->start);
        for (auto& name : now) all.push_back(document_panel(docs, name));
        auto home = home_of(layout.get(), *docs, *opened);
        *panels = std::move(all);
        state->names.clear();
        for (auto& p : *panels) state->names.push_back(p.name);
        std::vector<std::string> added;
        for (auto& name : now)
            if (!std::ranges::contains(*opened, name)) added.push_back(name);
        for (auto& name : *opened)
            if (!std::ranges::contains(now, name)) {
                state->closed_keys.push_back(panel_key(*state, name));
                ++state->closings[name];
            }
        for (auto& name : added) state->opened_again |= state->closings.contains(name);
        *opened = now;
        // The start panel is placed like a document: back where the last one closed.
        auto shown = now.empty() && !docs->start.name.empty() ? std::vector{docs->start.name} : now;
        auto placed = fitted(open_documents(layout.get(), shown, home), state->names);
        auto current = docs->current ? docs->current->get() : std::string{};
        const bool asked = std::ranges::contains(now, current);
        layout.set(first && asked ? show_docked(placed, current) : placed);
        if (!docs->current) return;
        if (first) {   // none was opened just now: the one the app names, else one in front
            if (!asked && !now.empty()) docs->current->set(next_current(placed, now));
        } else if (!added.empty()) docs->current->set(added.back());
        else if (!asked) docs->current->set(next_current(placed, now));
    };
    sync(true);
    auto links = std::make_shared<std::vector<Connection>>();
    auto& list = *docs->names;
    links->push_back(list.on_insert().connect([sync](std::size_t, const std::string&) { sync(); }));
    links->push_back(list.on_remove().connect([sync](std::size_t) { sync(); }));
    links->push_back(list.on_update().connect([sync](std::size_t, const std::string&) { sync(); }));
    if (!docs->current) return links;
    links->push_back(docs->current->on_change().connect([state, &layout](const std::string& name) {
        layout.set(show_docked(fitted(layout.get(), state->names), name));
    }));
    state->shown = [docs, opened](const std::string& name) {
        if (std::ranges::contains(*opened, name)) docs->current->set(name);
    };
    return links;
}

} // namespace prism::app::dock_builder

namespace prism::app {

// The layout is the app's value, kept in its settings; the user's split sizes and tab choices are
// written back into it. Panels the layout does not name join its first group, names with no
// panel are dropped. The content is built when the layout's structure changes (build_content).
void ViewBuilder::dock(Field<DockLayout>& layout, std::vector<DockPanel> panels) {
    dock(layout, std::move(panels), DockDocuments{});
}

void ViewBuilder::dock(Field<DockLayout>& layout, std::vector<DockPanel> panels, DockDocuments documents) {
    dock(layout, std::move(panels), std::move(documents), DockTabMenu{});
}

void ViewBuilder::dock(Field<DockLayout>& layout, std::vector<DockPanel> panels, DockDocuments documents,
                              DockTabMenu tab_menu) {
    placed_.insert(&layout);
    auto state = std::make_shared<dock_builder::DockState>();
    state->tab_menu = std::move(tab_menu);
    for (auto& p : panels) {
        state->names.push_back(p.name);
        probe_placed(p.build);
    }
    if (documents.start.build) probe_placed(documents.start.build);
    auto shared_panels = std::make_shared<std::vector<DockPanel>>(panels);
    auto documents_links = documents.names ? dock_builder::follow_documents(state, shared_panels, std::move(panels),
                                                                            std::move(documents), layout)
                                           : nullptr;
    Node& c = add_container(LayoutKind::Column);
    c.on_change = view_builder_detail::adapt_on_change(layout);   // a change: the next frame checks
    c.content_stale = [state, &layout, documents_links] {
        (void)documents_links;   // held, not used: the documents' links live as long as the dock
        auto fit = fitted(layout.get(), state->names);
        return state->opened_again || !same_structure(state->built, fit.root) || state->floating != fit.floating
            || !dock_builder::same_auto_hidden(state->auto_hidden, fit.auto_hidden);
    };
    c.build_content = [state, shared_panels, &layout, &tree = tree_](Node& target) {
        state->links.clear();
        state->tabs.clear();
        state->tab_menus.clear();
        state->splits.clear();
        state->side_bars.clear();
        state->grips_across.clear();
        state->grips_down.clear();
        state->side_bar_ids.clear();
        auto fit = fitted(layout.get(), state->names);
        state->built = fit.root;
        state->floating = fit.floating;
        state->auto_hidden = fit.auto_hidden;
        state->opened_again = false;
        for (auto& key : std::exchange(state->closed_keys, {})) tree.drop_kept(key);
        ViewBuilder vb{tree, target};
        const dock_builder::Place where{*state, *shared_panels, layout, tree, {}};
        std::vector<std::string> hidden;
        for (auto& a : fit.auto_hidden) hidden.push_back(a.name);
        auto body = [&] {
            if (!tree.can_open_windows()) {   // the browser: floating panels are cards over the dock
                dock_builder::place_with_cards(vb, where, state->built, state->floating, hidden);
                return;
            }
            if (hidden.empty()) dock_builder::place_part(vb, where, state->built);
            else dock_builder::place_layers(vb, where, state->built, {}, hidden);
            dock_builder::float_windows(tree, state, *shared_panels, layout);
        };
        if (hidden.empty()) body();
        else dock_builder::place_with_side_bars(vb, where, fit, body);
    };
    c.drag = dock_builder::dock_outer_role(*state, layout);
}

} // namespace prism::app
