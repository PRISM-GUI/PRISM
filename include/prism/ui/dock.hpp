#pragma once

#include <prism/ui/node.hpp>
#include <prism/ui/tone.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Docking (doc/design/drag-and-docking.md, part 2): the layout is a value the app owns, saved
// with its settings, built into splits and tab groups by ViewBuilder::dock.
namespace prism::ui {

// One part of a dock: a group of panels shown as tabs, or a split of two or more parts.
struct DockNode {
    std::vector<std::string> panels{};   // a group: its panels' names, in tab order (empty: a split)
    std::size_t active = 0;              // a group: the panel shown
    bool vertical = false;               // a split: parts above one another (otherwise side by side)
    std::vector<float> sizes{};          // a split: the parts' sizes along its axis (empty: equal)
    std::vector<DockNode> parts{};       // a split's parts
    bool operator==(const DockNode&) const = default;
};

// Where a floating panel's card sits over the dock, where no window can open (the browser): in
// the dock's coordinates.
struct PanelPlace {
    std::string name;
    float x = 0.f, y = 0.f;
    float width = 320.f, height = 240.f;
    bool operator==(const PanelPlace&) const = default;
};

// An edge of the dock, where auto-hidden panels wait as tabs on a side bar.
enum class DockSide : std::uint8_t { Left, Right, Top, Bottom };

// A panel out of the dock, a tab on the side bar of `side`; shown over the dock when opened, `size`
// across (0: the default for its side). `mates` shared its group: it docks back beside them.
// Alone in its group, it docks back on its side of `beside`, a panel of the group next to it.
struct AutoHidden {
    std::string name;
    DockSide side = DockSide::Left;
    float size = 0.f;
    std::vector<std::string> mates{};
    std::string beside{};
    bool operator==(const AutoHidden&) const = default;
};

struct DockLayout {
    DockNode root{};
    std::vector<std::string> floating{};   // panels in windows of their own (cards in the browser)
    std::vector<std::string> closed{};     // panels the user closed: shown again with show_panel
    std::vector<PanelPlace> places{};      // floating panels' cards, once moved
    std::vector<AutoHidden> auto_hidden{}; // panels on the side bars
    std::string auto_open{};               // the auto-hidden panel shown over the dock, if any
    std::vector<std::string> news{};       // panels with something the user has not seen: a dot on their tab
    std::map<std::string, std::string> news_says{};   // by panel: what the pointer resting on its tab reads while it has the dot
    std::map<std::string, std::string> tooltips{};    // by panel: what it reads otherwise; without one, the panel's own tooltip
    std::vector<std::string> busy{};       // panels where something is at work, as a build: a ring turns on their tab until the app takes it off
    std::vector<std::string> marked{};     // panels with a dot on their tab until the app takes it off: a file not saved
    // By panel, its tab as the app changes it often (an agent's state): only the tab is drawn again, not the panel.
    std::map<std::string, std::string> titles{};   // instead of the panel's title
    std::map<std::string, std::string> icons{};    // a glyph before the title
    std::map<std::string, Tone> tones{};           // the icon's colour, or the title's without one
    bool operator==(const DockLayout&) const = default;
};

inline DockNode dock_group(std::vector<std::string> panels) { return {.panels = std::move(panels)}; }

inline DockNode dock_split(bool vertical, std::vector<DockNode> parts, std::vector<float> sizes = {}) {
    return {.vertical = vertical, .sizes = std::move(sizes), .parts = std::move(parts)};
}

inline bool is_group(const DockNode& n) { return n.parts.empty(); }

// The same parts with the same panels in the same order: only sizes or shown tabs differ, which
// the built dock follows without being rebuilt.
inline bool same_structure(const DockNode& a, const DockNode& b) {
    if (a.panels != b.panels || a.vertical != b.vertical || a.parts.size() != b.parts.size()) return false;
    for (std::size_t i = 0; i < a.parts.size(); ++i)
        if (!same_structure(a.parts[i], b.parts[i])) return false;
    return true;
}

namespace dock_detail {
// Drops panels not in `names` (and remembers the ones seen); then empty groups disappear and a
// split left with one part becomes that part.
inline bool prune(DockNode& n, const std::vector<std::string>& names, std::vector<std::string>& seen) {
    if (is_group(n)) {
        std::erase_if(n.panels, [&](const std::string& p) {
            bool keep = std::ranges::contains(names, p) && !std::ranges::contains(seen, p);
            if (keep) seen.push_back(p);
            return !keep;
        });
        n.active = std::min(n.active, n.panels.empty() ? 0 : n.panels.size() - 1);
        return !n.panels.empty();
    }
    std::vector<DockNode> kept;
    std::vector<float> kept_sizes;
    for (std::size_t i = 0; i < n.parts.size(); ++i)
        if (prune(n.parts[i], names, seen)) {
            kept.push_back(std::move(n.parts[i]));
            if (i < n.sizes.size()) kept_sizes.push_back(n.sizes[i]);
        }
    n.parts = std::move(kept);
    n.sizes = kept_sizes.size() == n.parts.size() ? std::move(kept_sizes) : std::vector<float>{};
    if (n.parts.size() == 1) n = DockNode{std::move(n.parts.front())};
    return !n.parts.empty() || !n.panels.empty();
}

inline DockNode& first_group(DockNode& n) { return is_group(n) ? n : first_group(n.parts.front()); }
} // namespace dock_detail

// The panel is in the user's sight: its group's tab shown, open over the dock, or in its own window.
inline bool shows(const DockNode& n, const std::string& name) {
    if (is_group(n)) return n.active < n.panels.size() && n.panels[n.active] == name;
    return std::ranges::any_of(n.parts, [&](const DockNode& part) { return shows(part, name); });
}
inline bool shows(const DockLayout& layout, const std::string& name) {
    return layout.auto_open == name || std::ranges::contains(layout.floating, name) || shows(layout.root, name);
}

namespace dock_detail {
inline void add_shown(const DockNode& n, std::vector<std::string>& out) {
    if (is_group(n) && n.active < n.panels.size()) out.push_back(n.panels[n.active]);
    for (const DockNode& part : n.parts) add_shown(part, out);
}
} // namespace dock_detail

// Every panel shows() is true of.
inline std::vector<std::string> shown_panels(const DockLayout& layout) {
    std::vector<std::string> out;
    dock_detail::add_shown(layout.root, out);
    out.insert(out.end(), layout.floating.begin(), layout.floating.end());
    if (!layout.auto_open.empty()) out.push_back(layout.auto_open);
    return out;
}

// What a panel shown had to tell is no news any more.
inline void forget_seen(DockLayout& layout) {
    std::erase_if(layout.news, [&](const std::string& name) { return shows(layout, name); });
    std::erase_if(layout.news_says, [&](const auto& said) { return !std::ranges::contains(layout.news, said.first); });
}

namespace dock_detail {
// The panels of `list` the app has, not already in `taken`, once each; each kept is taken.
inline std::vector<std::string> known(const std::vector<std::string>& list, const std::vector<std::string>& names,
                                      std::vector<std::string>& taken) {
    std::vector<std::string> out;
    for (auto& p : list)
        if (std::ranges::contains(names, p) && !std::ranges::contains(taken, p)) {
            out.push_back(p);
            taken.push_back(p);
        }
    return out;
}
} // namespace dock_detail

// The layout fitted to the panels the app has now (`names`, in its order): a saved layout from
// another version always gives a working dock. Unknown panels are dropped; missing ones (not
// docked, floating or closed) join the first group.
inline DockLayout fitted(DockLayout layout, const std::vector<std::string>& names) {
    std::vector<std::string> seen;
    if (!dock_detail::prune(layout.root, names, seen)) layout.root = DockNode{};
    layout.floating = dock_detail::known(layout.floating, names, seen);
    layout.closed = dock_detail::known(layout.closed, names, seen);
    std::erase_if(layout.auto_hidden, [&](const AutoHidden& a) {
        bool keep = std::ranges::contains(names, a.name) && !std::ranges::contains(seen, a.name);
        if (keep) seen.push_back(a.name);
        return !keep;
    });
    for (auto& a : layout.auto_hidden)
        if (a.side > DockSide::Bottom) a.side = DockSide::Left;   // read from a corrupt file
    if (!std::ranges::contains(layout.auto_hidden, layout.auto_open, &AutoHidden::name)) layout.auto_open.clear();
    std::erase_if(layout.places, [&](const PanelPlace& p) { return !std::ranges::contains(layout.floating, p.name); });
    auto& first = dock_detail::first_group(layout.root);
    for (const auto& name : names)
        if (!std::ranges::contains(seen, name)) first.panels.push_back(name);
    forget_seen(layout);
    return layout;
}

// Where a panel dropped on a group goes: into it (the middle), or beside it (an edge).
enum class DockZone { Middle, Left, Right, Top, Bottom };

namespace dock_detail {
inline Rect square(Point center, float side) {
    return {Point{X{center.x.raw() - side / 2.f}, Y{center.y.raw() - side / 2.f}},
            Size{Width{side}, Height{side}}};
}

// The side of a guide button: about 32 px, and smaller in an area too small for the cross.
inline float button_side(Size area) { return std::min({32.f, area.w.raw() / 3.5f, area.h.raw() / 3.5f}); }

// The middle, or the edge the drop is nearest to within a quarter of the group's size.
inline DockZone nearest_edge(DropPlace at) {
    float x = at.at.x.raw() / std::max(1.f, at.size.w.raw()), y = at.at.y.raw() / std::max(1.f, at.size.h.raw());
    float edge = std::min({x, 1.f - x, y, 1.f - y});
    if (edge > 0.25f) return DockZone::Middle;
    if (edge == x) return DockZone::Left;
    if (edge == 1.f - x) return DockZone::Right;
    return edge == y ? DockZone::Top : DockZone::Bottom;
}
} // namespace dock_detail

// The guide a group shows while a panel is dragged over it: five buttons in a cross at its centre
// (the middle, then Left, Right, Top and Bottom), in the group's own coordinates. Dropping on one
// does what dropping on that zone of the group does.
inline std::array<std::pair<DockZone, Rect>, 5> dock_guide(Size group) {
    float b = dock_detail::button_side(group);
    float step = b + b / 8.f;
    Point c{X{group.w.raw() / 2.f}, Y{group.h.raw() / 2.f}};
    auto at = [&](float dx, float dy) { return dock_detail::square(Point{X{c.x.raw() + dx}, Y{c.y.raw() + dy}}, b); };
    return {{{DockZone::Middle, at(0.f, 0.f)},
             {DockZone::Left, at(-step, 0.f)},
             {DockZone::Right, at(step, 0.f)},
             {DockZone::Top, at(0.f, -step)},
             {DockZone::Bottom, at(0.f, step)}}};
}

// The guide a dock shows on its outer edges: four buttons at the middle of each side, inset from
// it, in the dock's own coordinates. A drop there docks the panel along that whole side.
inline std::array<std::pair<DockZone, Rect>, 4> dock_edge_guide(Size dock) {
    float b = dock_detail::button_side(dock);
    float inset = std::min(8.f, b / 4.f);
    float x0 = inset + b / 2.f, x1 = dock.w.raw() - inset - b / 2.f;
    float y0 = inset + b / 2.f, y1 = dock.h.raw() - inset - b / 2.f;
    float cx = dock.w.raw() / 2.f, cy = dock.h.raw() / 2.f;
    return {{{DockZone::Left, dock_detail::square(Point{X{x0}, Y{cy}}, b)},
             {DockZone::Right, dock_detail::square(Point{X{x1}, Y{cy}}, b)},
             {DockZone::Top, dock_detail::square(Point{X{cx}, Y{y0}}, b)},
             {DockZone::Bottom, dock_detail::square(Point{X{cx}, Y{y1}}, b)}}};
}

// Next to each edge button, one step in from it (along the edge, the top one would lie on tab
// bars), one sending the panel to that edge's side bar, auto-hidden: the way to start a side bar
// on an edge that has none.
inline std::array<std::pair<DockSide, Rect>, 4> dock_side_bar_guide(Size dock) {
    auto edges = dock_edge_guide(dock);
    float step = edges[0].second.extent.w.raw() * 9.f / 8.f;
    auto moved = [](Rect r, float dx, float dy) {
        return Rect{Point{X{r.origin.x.raw() + dx}, Y{r.origin.y.raw() + dy}}, r.extent};
    };
    return {{{DockSide::Left, moved(edges[0].second, step, 0.f)},
             {DockSide::Right, moved(edges[1].second, -step, 0.f)},
             {DockSide::Top, moved(edges[2].second, 0.f, step)},
             {DockSide::Bottom, moved(edges[3].second, 0.f, -step)}}};
}

// The side bar button of a dock at `at`, if any.
inline std::optional<DockSide> dock_side_bar_zone(DropPlace at) {
    for (auto& [side, r] : dock_side_bar_guide(at.size))
        if (r.contains(at.at)) return side;
    return std::nullopt;
}

// The edge button of a dock at `at` (a drop anywhere else on the dock is not one).
inline std::optional<DockZone> dock_edge_zone(DropPlace at) {
    for (auto& [zone, r] : dock_edge_guide(at.size))
        if (r.contains(at.at)) return zone;
    return std::nullopt;
}

// Where the drop takes the panel: a guide button under it, otherwise the group's nearest edge.
inline DockZone dock_zone(DropPlace at) {
    for (auto& [zone, r] : dock_guide(at.size))
        if (r.contains(at.at)) return zone;
    return dock_detail::nearest_edge(at);
}

namespace dock_detail {
inline DockNode* group_of(DockNode& n, const std::string& panel) {
    if (is_group(n)) return std::ranges::contains(n.panels, panel) ? &n : nullptr;
    for (auto& p : n.parts)
        if (auto* g = group_of(p, panel)) return g;
    return nullptr;
}

inline void names_in(const DockNode& n, std::vector<std::string>& out) {
    out.insert(out.end(), n.panels.begin(), n.panels.end());
    for (auto& p : n.parts) names_in(p, out);
}

// Panel `name` out of its group: the emptied group goes and a split left with one part becomes
// that part, as prune does; the root too, once nothing is docked.
inline void detach(DockLayout& layout, const std::string& name) {
    auto* from = group_of(layout.root, name);
    if (!from) return;
    std::erase(from->panels, name);
    std::vector<std::string> left, seen;
    names_in(layout.root, left);
    if (!prune(layout.root, left, seen)) layout.root = DockNode{};
}

// Panel `name` off its side bar (and closed if it was open); false if it was not auto-hidden.
inline bool drop_auto_hidden(DockLayout& layout, const std::string& name) {
    if (std::erase_if(layout.auto_hidden, [&](const AutoHidden& a) { return a.name == name; }) == 0) return false;
    if (layout.auto_open == name) layout.auto_open.clear();
    return true;
}

// Auto-hidden panel `name` put back at the end of the group holding `anchor` (else the first),
// that group's shown tab unchanged; the group, or null if it was not auto-hidden.
inline DockNode* unhide(DockLayout& layout, const std::string& name, const std::string& anchor) {
    if (!drop_auto_hidden(layout, name)) return nullptr;
    auto* to = group_of(layout.root, anchor);
    auto& group = to ? *to : first_group(layout.root);
    group.panels.push_back(name);
    return &group;
}
} // namespace dock_detail

// The layout with panel `name` moved next to panel `anchor`: into anchor's group (Middle,
// shown there), or into a new group on one side of it (an edge). Groups left empty go, and
// splits left with one part become that part.
inline DockLayout move_panel(DockLayout layout, const std::string& name, std::string anchor, DockZone zone) {
    if (auto* back = dock_detail::unhide(layout, name, anchor); back && zone == DockZone::Middle) {
        back->active = back->panels.size() - 1;
        return layout;
    }
    auto* from = dock_detail::group_of(layout.root, name);
    auto* to = dock_detail::group_of(layout.root, anchor);
    if (!from || !to) return layout;
    if (from == to) {
        if (zone == DockZone::Middle || from->panels.size() == 1) return layout;   // already there
        anchor = *std::ranges::find_if(from->panels, [&](const std::string& p) { return p != name; });
    }
    dock_detail::detach(layout, name);   // drops the emptied group, collapses its split
    auto& target = *dock_detail::group_of(layout.root, anchor);
    if (zone == DockZone::Middle) {
        target.panels.push_back(name);
        target.active = target.panels.size() - 1;
        return layout;
    }
    bool vertical = zone == DockZone::Top || zone == DockZone::Bottom;
    bool first = zone == DockZone::Left || zone == DockZone::Top;
    DockNode moved = dock_group({name});
    DockNode kept = std::move(target);
    target = first ? dock_split(vertical, {std::move(moved), std::move(kept)})
                   : dock_split(vertical, {std::move(kept), std::move(moved)});
    return layout;
}

// The layout with panel `name` put into the group holding `anchor`, before its tab `index` (its
// tab count or more: after the last), and shown there: a reorder within its own group, a move
// from another. Groups left empty go, as in move_panel.
inline DockLayout insert_panel(DockLayout layout, const std::string& name, const std::string& anchor, std::size_t index) {
    if (auto* back = dock_detail::unhide(layout, name, anchor); back && index + 1 >= back->panels.size()) {
        back->active = back->panels.size() - 1;   // put at the end: where it was dropped
        return layout;
    }
    auto* from = dock_detail::group_of(layout.root, name);
    auto* to = dock_detail::group_of(layout.root, anchor);
    if (!from || !to) return layout;
    const auto& tabs = to->panels;
    if ((index < tabs.size() && tabs[index] == name) || (index > 0 && index <= tabs.size() && tabs[index - 1] == name))
        return layout;   // where it is already
    const std::string before = index < tabs.size() ? tabs[index] : std::string{};
    auto other = std::ranges::find_if(tabs, [&](const std::string& p) { return p != name; });
    if (other == tabs.end()) return layout;
    const std::string kept = *other;   // a panel of the target group that stays in it
    dock_detail::detach(layout, name);
    auto& target = *dock_detail::group_of(layout.root, kept);
    auto at = before.empty() ? target.panels.end() : std::ranges::find(target.panels, before);
    target.active = static_cast<std::size_t>(at - target.panels.begin());
    target.panels.insert(at, name);
    return layout;
}

// The layout with panel `name` docked along the whole side `side` of the dock: out of its group
// (pruned, as a move does), into a group of its own that the root is split with.
inline DockLayout dock_panel_at_edge(DockLayout layout, const std::string& name, DockZone side) {
    dock_detail::unhide(layout, name, {});
    auto* from = dock_detail::group_of(layout.root, name);
    if (!from || side == DockZone::Middle) return layout;
    if (is_group(layout.root) && layout.root.panels.size() == 1) return layout;   // nothing to split it with
    dock_detail::detach(layout, name);   // drops the emptied group, collapses its split
    bool vertical = side == DockZone::Top || side == DockZone::Bottom;
    bool first = side == DockZone::Left || side == DockZone::Top;
    DockNode moved = dock_group({name});
    DockNode rest = std::move(layout.root);
    layout.root = first ? dock_split(vertical, {std::move(moved), std::move(rest)})
                        : dock_split(vertical, {std::move(rest), std::move(moved)});
    return layout;
}

// The layout with panel `name` taken out of its group and floating, in a window of its own.
inline DockLayout float_panel(DockLayout layout, const std::string& name) {
    auto* from = dock_detail::group_of(layout.root, name);
    if (!from || std::ranges::contains(layout.floating, name)) return layout;
    dock_detail::detach(layout, name);
    layout.floating.push_back(name);
    return layout;
}

// The layout with panel `name` closed: out of its group or its window, kept in `closed`.
inline DockLayout close_panel(DockLayout layout, const std::string& name) {
    if (dock_detail::group_of(layout.root, name)) {
        dock_detail::detach(layout, name);
    } else if (std::erase(layout.floating, name) == 0 && !dock_detail::drop_auto_hidden(layout, name)) {
        return layout;
    }
    if (!std::ranges::contains(layout.closed, name)) layout.closed.push_back(name);
    return layout;
}

// The layout with closed panel `name` shown again, in the first group.
inline DockLayout show_panel(DockLayout layout, const std::string& name) {
    if (std::erase(layout.closed, name) == 0) return layout;
    auto& group = dock_detail::first_group(layout.root);
    group.panels.push_back(name);
    group.active = group.panels.size() - 1;
    return layout;
}

// The layout with the documents of `opened` it does not hold yet (not docked, floating or
// auto-hidden)
// placed: into the group holding panel `home` (the document used last, or the start panel), else
// the first group, each shown as it joins. One kept as closed (a saved layout) opens again.
inline DockLayout open_documents(DockLayout layout, const std::vector<std::string>& opened,
                                 const std::string& home) {
    for (const auto& name : opened) {
        std::vector<std::string> held;
        dock_detail::names_in(layout.root, held);
        if (std::ranges::contains(held, name) || std::ranges::contains(layout.floating, name)
            || std::ranges::contains(layout.auto_hidden, name, &AutoHidden::name))
            continue;
        std::erase(layout.closed, name);
        auto* group = dock_detail::group_of(layout.root, home);
        auto& into = group ? *group : dock_detail::first_group(layout.root);
        into.panels.push_back(name);
        into.active = into.panels.size() - 1;
    }
    return layout;
}

// The layout with docked panel `name` shown in its group; unchanged if it is not docked.
inline DockLayout show_docked(DockLayout layout, const std::string& name) {
    if (auto* group = dock_detail::group_of(layout.root, name))
        group->active = static_cast<std::size_t>(std::ranges::find(group->panels, name) - group->panels.begin());
    return layout;
}

// Where floating panel `name`'s card sits: where it was moved, else stepped down from the
// dock's corner by its place among the floating panels, so cards do not hide one another.
inline PanelPlace card_place(const DockLayout& layout, const std::string& name) {
    if (auto it = std::ranges::find(layout.places, name, &PanelPlace::name); it != layout.places.end()) return *it;
    const auto i = static_cast<float>(std::ranges::find(layout.floating, name) - layout.floating.begin());
    return {.name = name, .x = 40.f + 28.f * i, .y = 40.f + 28.f * i};
}

// The layout with `name`'s card moved to (x, y).
inline DockLayout place_card(DockLayout layout, const std::string& name, float x, float y) {
    auto place = card_place(layout, name);
    place.x = x;
    place.y = y;
    std::erase_if(layout.places, [&](const PanelPlace& p) { return p.name == name; });
    layout.places.push_back(std::move(place));
    return layout;
}

namespace dock_detail {
// Floating panel `name` into the group holding `anchor` (else the first), shown there; false if
// it was not floating.
inline bool unfloat(DockLayout& layout, const std::string& name, const std::string& anchor) {
    if (std::erase(layout.floating, name) == 0) return false;
    std::erase_if(layout.places, [&](const PanelPlace& p) { return p.name == name; });
    auto* to = group_of(layout.root, anchor);
    auto& group = to ? *to : first_group(layout.root);
    group.panels.push_back(name);
    group.active = group.panels.size() - 1;
    return true;
}
} // namespace dock_detail

// The layout with floating panel `name` docked by `anchor`'s group: into it (Middle) or beside
// it (an edge), as move_panel puts a panel.
inline DockLayout dock_floating(DockLayout layout, const std::string& name, const std::string& anchor, DockZone zone) {
    if (!dock_detail::unfloat(layout, name, anchor)) return layout;
    return zone == DockZone::Middle ? layout : move_panel(std::move(layout), name, anchor, zone);
}

// The layout with floating panel `name` docked along the whole side `side` of the dock.
inline DockLayout dock_floating_at_edge(DockLayout layout, const std::string& name, DockZone side) {
    if (!dock_detail::unfloat(layout, name, {})) return layout;
    return dock_panel_at_edge(std::move(layout), name, side);
}

// The layout with panel `name` back in the dock (in its first group).
inline DockLayout dock_panel(DockLayout layout, const std::string& name) {
    if (std::erase(layout.floating, name) == 0) return layout;
    dock_detail::first_group(layout.root).panels.push_back(name);
    return layout;
}

// --- auto-hidden panels: tabs on the dock's side bars, shown over the dock when opened ---------

namespace dock_detail {
inline bool holds(const DockNode& n, const std::string& name) {
    return is_group(n) ? std::ranges::contains(n.panels, name)
                       : std::ranges::any_of(n.parts, [&](const DockNode& p) { return holds(p, name); });
}

inline DockZone zone_of(DockSide side) {
    constexpr std::array zones{DockZone::Left, DockZone::Right, DockZone::Top, DockZone::Bottom};
    return zones[static_cast<std::size_t>(side)];
}
} // namespace dock_detail

namespace dock_detail {
// A panel of the group next to panel `name`'s group, on the far side from `side`, when both are
// parts of one split along that side; else none.
inline std::string beside_of(const DockNode& root, const std::string& name, DockSide side) {
    const DockNode* parent = nullptr;
    for (const DockNode* n = &root; !is_group(*n);) {
        auto it = std::ranges::find_if(n->parts, [&](const DockNode& p) { return holds(p, name); });
        if (it == n->parts.end()) return {};
        parent = n;
        n = &*it;
    }
    if (!parent || parent->vertical != (side == DockSide::Top || side == DockSide::Bottom)) return {};
    auto& parts = parent->parts;
    auto at = std::ranges::find_if(parts, [&](const DockNode& p) { return holds(p, name); }) - parts.begin();
    bool toward_start = side == DockSide::Left || side == DockSide::Top;
    auto next = toward_start ? at + 1 : at - 1;
    if (toward_start ? at != 0 : at + 1 != std::ssize(parts)) return {};
    if (next < 0 || next >= std::ssize(parts) || !is_group(parts[next]) || parts[next].panels.empty()) return {};
    return parts[next].panels.front();
}
} // namespace dock_detail

// The dock edge panel `name`'s group lies along: the edges it touches (first part of every
// side-by-side split on its way: the left; last: the right; likewise top and bottom for stacked
// splits), leaving out a direction it spans end to end; the left or right first, where side
// panels go. A group touching none, or no such panel: the left.
inline DockSide nearest_side(const DockNode& root, const std::string& name) {
    bool left = true, right = true, top = true, bottom = true;
    for (const DockNode* n = &root; !is_group(*n);) {
        auto it = std::ranges::find_if(n->parts, [&](const DockNode& p) { return dock_detail::holds(p, name); });
        if (it == n->parts.end()) return DockSide::Left;
        bool first = it == n->parts.begin(), last = it + 1 == n->parts.end();
        (n->vertical ? top : left) &= first;
        (n->vertical ? bottom : right) &= last;
        n = &*it;
    }
    if (left != right) return left ? DockSide::Left : DockSide::Right;
    if (top != bottom) return top ? DockSide::Top : DockSide::Bottom;
    return DockSide::Left;
}

// How far an opened auto-hidden panel reaches over the dock: its own size, else 280 px from the
// left or right edge, 200 px from the top or bottom.
inline float auto_hide_size(const AutoHidden& a) {
    if (a.size > 0.f) return a.size;
    return a.side == DockSide::Left || a.side == DockSide::Right ? 280.f : 200.f;
}

// Every auto-hidden panel of `side` reaching as far: the user sizes the side, not one panel of it.
inline DockLayout with_side_size(DockLayout layout, DockSide side, float size) {
    for (auto& a : layout.auto_hidden)
        if (a.side == side) a.size = size;
    return layout;
}

// The auto-hidden panels on side `side`, in tab order.
inline std::vector<std::string> auto_hidden_on(const DockLayout& layout, DockSide side) {
    std::vector<std::string> out;
    for (auto& a : layout.auto_hidden)
        if (a.side == side) out.push_back(a.name);
    return out;
}

// The layout with panel `name` on a side bar: out of its group (its mates remembered), its window
// or the closed panels; on `side` (else its group's nearest edge, or the left), before that side's
// tab `index` (else last). An auto-hidden one moves there. An unknown panel: unchanged.
inline DockLayout auto_hide_panel(DockLayout layout, const std::string& name, std::optional<DockSide> side = {},
                                  std::size_t index = std::string::npos) {
    AutoHidden entry{.name = name};
    if (auto it = std::ranges::find(layout.auto_hidden, name, &AutoHidden::name); it != layout.auto_hidden.end()) {
        // `index` counts the bar still holding it: past its own slot, one less once it is out.
        auto ahead = std::ranges::count(layout.auto_hidden.begin(), it, it->side, &AutoHidden::side);
        if (side.value_or(it->side) == it->side && index != std::string::npos && static_cast<std::size_t>(ahead) < index)
            --index;
        entry = std::move(*it);
        layout.auto_hidden.erase(it);
    } else if (auto* from = dock_detail::group_of(layout.root, name)) {
        entry.side = nearest_side(layout.root, name);
        if (from->panels.size() == 1) entry.beside = dock_detail::beside_of(layout.root, name, entry.side);
        std::ranges::copy_if(from->panels, std::back_inserter(entry.mates), [&](const std::string& p) { return p != name; });
        dock_detail::detach(layout, name);
    } else if (std::erase(layout.floating, name) != 0) {
        std::erase_if(layout.places, [&](const PanelPlace& p) { return p.name == name; });
    } else if (std::erase(layout.closed, name) == 0) {
        return layout;
    }
    if (side) entry.side = *side;
    std::size_t on_side = 0;
    auto at = std::ranges::find_if(layout.auto_hidden,
                                   [&](const AutoHidden& a) { return a.side == entry.side && on_side++ == index; });
    layout.auto_hidden.insert(at, std::move(entry));
    return layout;
}

// The layout with auto-hidden panel `name` docked again: shown beside the first of its mates
// still docked, else on its side of the group holding `beside`, else along the whole side of the
// dock its side bar is on.
inline DockLayout dock_auto_hidden(DockLayout layout, const std::string& name) {
    auto it = std::ranges::find(layout.auto_hidden, name, &AutoHidden::name);
    if (it == layout.auto_hidden.end()) return layout;
    const AutoHidden entry = *it;
    dock_detail::drop_auto_hidden(layout, name);
    for (auto& mate : entry.mates)
        if (auto* group = dock_detail::group_of(layout.root, mate)) {
            group->panels.push_back(name);
            group->active = group->panels.size() - 1;
            return layout;
        }
    if (auto* next = entry.beside.empty() ? nullptr : dock_detail::group_of(layout.root, entry.beside)) {
        next->panels.push_back(name);
        return move_panel(std::move(layout), name, entry.beside, dock_detail::zone_of(entry.side));
    }
    dock_detail::first_group(layout.root).panels.push_back(name);
    return dock_panel_at_edge(std::move(layout), name, dock_detail::zone_of(entry.side));
}

// The layout with auto-hidden panel `name` shown over the dock, or hidden if it is the one shown.
inline DockLayout toggle_auto_open(DockLayout layout, const std::string& name) {
    if (layout.auto_open == name) layout.auto_open.clear();
    else if (std::ranges::contains(layout.auto_hidden, name, &AutoHidden::name)) layout.auto_open = name;
    return layout;
}

inline DockLayout close_auto_open(DockLayout layout) {
    layout.auto_open.clear();
    return layout;
}

} // namespace prism::ui
