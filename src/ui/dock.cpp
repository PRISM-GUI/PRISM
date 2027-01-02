#include <prism/ui/dock.hpp>

namespace prism::ui::dock_detail {

bool prune(DockNode& n, const std::vector<std::string>& names, std::vector<std::string>& seen) {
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

void add_shown(const DockNode& n, std::vector<std::string>& out) {
    if (is_group(n) && n.active < n.panels.size()) out.push_back(n.panels[n.active]);
    for (const DockNode& part : n.parts) add_shown(part, out);
}

std::vector<std::string> known(const std::vector<std::string>& list, const std::vector<std::string>& names,
                               std::vector<std::string>& taken) {
    std::vector<std::string> out;
    for (auto& p : list)
        if (std::ranges::contains(names, p) && !std::ranges::contains(taken, p)) {
            out.push_back(p);
            taken.push_back(p);
        }
    return out;
}

Rect square(Point center, float side) {
    return {Point{X{center.x.raw() - side / 2.f}, Y{center.y.raw() - side / 2.f}},
            Size{Width{side}, Height{side}}};
}

DockZone nearest_edge(DropPlace at) {
    float x = at.at.x.raw() / std::max(1.f, at.size.w.raw()), y = at.at.y.raw() / std::max(1.f, at.size.h.raw());
    float edge = std::min({x, 1.f - x, y, 1.f - y});
    if (edge > 0.25f) return DockZone::Middle;
    if (edge == x) return DockZone::Left;
    if (edge == 1.f - x) return DockZone::Right;
    return edge == y ? DockZone::Top : DockZone::Bottom;
}

DockNode* group_of(DockNode& n, const std::string& panel) {
    if (is_group(n)) return std::ranges::contains(n.panels, panel) ? &n : nullptr;
    for (auto& p : n.parts)
        if (auto* g = group_of(p, panel)) return g;
    return nullptr;
}

void names_in(const DockNode& n, std::vector<std::string>& out) {
    out.insert(out.end(), n.panels.begin(), n.panels.end());
    for (auto& p : n.parts) names_in(p, out);
}

void detach(DockLayout& layout, const std::string& name) {
    auto* from = group_of(layout.root, name);
    if (!from) return;
    std::erase(from->panels, name);
    std::vector<std::string> left, seen;
    names_in(layout.root, left);
    if (!prune(layout.root, left, seen)) layout.root = DockNode{};
}

bool drop_auto_hidden(DockLayout& layout, const std::string& name) {
    if (std::erase_if(layout.auto_hidden, [&](const AutoHidden& a) { return a.name == name; }) == 0) return false;
    if (layout.auto_open == name) layout.auto_open.clear();
    return true;
}

DockNode* unhide(DockLayout& layout, const std::string& name, const std::string& anchor) {
    if (!drop_auto_hidden(layout, name)) return nullptr;
    auto* to = group_of(layout.root, anchor);
    auto& group = to ? *to : first_group(layout.root);
    group.panels.push_back(name);
    return &group;
}

bool unfloat(DockLayout& layout, const std::string& name, const std::string& anchor) {
    if (std::erase(layout.floating, name) == 0) return false;
    std::erase_if(layout.places, [&](const PanelPlace& p) { return p.name == name; });
    auto* to = group_of(layout.root, anchor);
    auto& group = to ? *to : first_group(layout.root);
    group.panels.push_back(name);
    group.active = group.panels.size() - 1;
    return true;
}

bool holds(const DockNode& n, const std::string& name) {
    return is_group(n) ? std::ranges::contains(n.panels, name)
                       : std::ranges::any_of(n.parts, [&](const DockNode& p) { return holds(p, name); });
}

DockZone zone_of(DockSide side) {
    constexpr std::array zones{DockZone::Left, DockZone::Right, DockZone::Top, DockZone::Bottom};
    return zones[static_cast<std::size_t>(side)];
}

std::string beside_of(const DockNode& root, const std::string& name, DockSide side) {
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

} // namespace prism::ui::dock_detail

namespace prism::ui {

DockNode dock_group(std::vector<std::string> panels) { return {.panels = std::move(panels)}; }

DockNode dock_split(bool vertical, std::vector<DockNode> parts, std::vector<float> sizes) {
    return {.vertical = vertical, .sizes = std::move(sizes), .parts = std::move(parts)};
}

bool same_structure(const DockNode& a, const DockNode& b) {
    if (a.panels != b.panels || a.vertical != b.vertical || a.parts.size() != b.parts.size()) return false;
    for (std::size_t i = 0; i < a.parts.size(); ++i)
        if (!same_structure(a.parts[i], b.parts[i])) return false;
    return true;
}

bool shows(const DockNode& n, const std::string& name) {
    if (is_group(n)) return n.active < n.panels.size() && n.panels[n.active] == name;
    return std::ranges::any_of(n.parts, [&](const DockNode& part) { return shows(part, name); });
}

bool shows(const DockLayout& layout, const std::string& name) {
    return layout.auto_open == name || std::ranges::contains(layout.floating, name) || shows(layout.root, name);
}

std::vector<std::string> shown_panels(const DockLayout& layout) {
    std::vector<std::string> out;
    dock_detail::add_shown(layout.root, out);
    out.insert(out.end(), layout.floating.begin(), layout.floating.end());
    if (!layout.auto_open.empty()) out.push_back(layout.auto_open);
    return out;
}

void forget_seen(DockLayout& layout) {
    std::erase_if(layout.news, [&](const std::string& name) { return shows(layout, name); });
    std::erase_if(layout.news_says, [&](const auto& said) { return !std::ranges::contains(layout.news, said.first); });
}

DockLayout fitted(DockLayout layout, const std::vector<std::string>& names) {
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

std::array<std::pair<DockZone, Rect>, 5> dock_guide(Size group) {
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

std::array<std::pair<DockZone, Rect>, 4> dock_edge_guide(Size dock) {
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

std::array<std::pair<DockSide, Rect>, 4> dock_side_bar_guide(Size dock) {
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

std::optional<DockSide> dock_side_bar_zone(DropPlace at) {
    for (auto& [side, r] : dock_side_bar_guide(at.size))
        if (r.contains(at.at)) return side;
    return std::nullopt;
}

std::optional<DockZone> dock_edge_zone(DropPlace at) {
    for (auto& [zone, r] : dock_edge_guide(at.size))
        if (r.contains(at.at)) return zone;
    return std::nullopt;
}

DockZone dock_zone(DropPlace at) {
    for (auto& [zone, r] : dock_guide(at.size))
        if (r.contains(at.at)) return zone;
    return dock_detail::nearest_edge(at);
}

DockLayout move_panel(DockLayout layout, const std::string& name, std::string anchor, DockZone zone) {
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

DockLayout insert_panel(DockLayout layout, const std::string& name, const std::string& anchor, std::size_t index) {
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

DockLayout dock_panel_at_edge(DockLayout layout, const std::string& name, DockZone side) {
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

DockLayout float_panel(DockLayout layout, const std::string& name) {
    auto* from = dock_detail::group_of(layout.root, name);
    if (!from || std::ranges::contains(layout.floating, name)) return layout;
    dock_detail::detach(layout, name);
    layout.floating.push_back(name);
    return layout;
}

DockLayout close_panel(DockLayout layout, const std::string& name) {
    if (dock_detail::group_of(layout.root, name)) {
        dock_detail::detach(layout, name);
    } else if (std::erase(layout.floating, name) == 0 && !dock_detail::drop_auto_hidden(layout, name)) {
        return layout;
    }
    if (!std::ranges::contains(layout.closed, name)) layout.closed.push_back(name);
    return layout;
}

DockLayout show_panel(DockLayout layout, const std::string& name) {
    if (std::erase(layout.closed, name) == 0) return layout;
    auto& group = dock_detail::first_group(layout.root);
    group.panels.push_back(name);
    group.active = group.panels.size() - 1;
    return layout;
}

DockLayout open_documents(DockLayout layout, const std::vector<std::string>& opened,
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

DockLayout show_docked(DockLayout layout, const std::string& name) {
    if (auto* group = dock_detail::group_of(layout.root, name))
        group->active = static_cast<std::size_t>(std::ranges::find(group->panels, name) - group->panels.begin());
    return layout;
}

PanelPlace card_place(const DockLayout& layout, const std::string& name) {
    if (auto it = std::ranges::find(layout.places, name, &PanelPlace::name); it != layout.places.end()) return *it;
    const auto i = static_cast<float>(std::ranges::find(layout.floating, name) - layout.floating.begin());
    return {.name = name, .x = 40.f + 28.f * i, .y = 40.f + 28.f * i};
}

DockLayout place_card(DockLayout layout, const std::string& name, float x, float y) {
    auto place = card_place(layout, name);
    place.x = x;
    place.y = y;
    std::erase_if(layout.places, [&](const PanelPlace& p) { return p.name == name; });
    layout.places.push_back(std::move(place));
    return layout;
}

DockLayout dock_floating(DockLayout layout, const std::string& name, const std::string& anchor, DockZone zone) {
    if (!dock_detail::unfloat(layout, name, anchor)) return layout;
    return zone == DockZone::Middle ? layout : move_panel(std::move(layout), name, anchor, zone);
}

DockLayout dock_floating_at_edge(DockLayout layout, const std::string& name, DockZone side) {
    if (!dock_detail::unfloat(layout, name, {})) return layout;
    return dock_panel_at_edge(std::move(layout), name, side);
}

DockLayout dock_panel(DockLayout layout, const std::string& name) {
    if (std::erase(layout.floating, name) == 0) return layout;
    dock_detail::first_group(layout.root).panels.push_back(name);
    return layout;
}

DockSide nearest_side(const DockNode& root, const std::string& name) {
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

float auto_hide_size(const AutoHidden& a) {
    if (a.size > 0.f) return a.size;
    return a.side == DockSide::Left || a.side == DockSide::Right ? 280.f : 200.f;
}

DockLayout with_side_size(DockLayout layout, DockSide side, float size) {
    for (auto& a : layout.auto_hidden)
        if (a.side == side) a.size = size;
    return layout;
}

std::vector<std::string> auto_hidden_on(const DockLayout& layout, DockSide side) {
    std::vector<std::string> out;
    for (auto& a : layout.auto_hidden)
        if (a.side == side) out.push_back(a.name);
    return out;
}

DockLayout auto_hide_panel(DockLayout layout, const std::string& name, std::optional<DockSide> side,
                           std::size_t index) {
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

DockLayout dock_auto_hidden(DockLayout layout, const std::string& name) {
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

DockLayout toggle_auto_open(DockLayout layout, const std::string& name) {
    if (layout.auto_open == name) layout.auto_open.clear();
    else if (std::ranges::contains(layout.auto_hidden, name, &AutoHidden::name)) layout.auto_open = name;
    return layout;
}

DockLayout close_auto_open(DockLayout layout) {
    layout.auto_open.clear();
    return layout;
}

} // namespace prism::ui
