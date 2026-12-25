#include "diagram_routes.hpp"

#include "node_board_parts.hpp"

#include <prism/nodes/back_route.hpp>
#include <prism/nodes/wire_route.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <ranges>
#include <utility>

namespace prism::app::node_board_detail {

namespace {

constexpr float route_margin = 12.f;   // how far a link stays from a card it goes round, at zoom 1
constexpr float loop_gap = 16.f;       // from a card to a loop's lane, at zoom 1

using Path = std::vector<core::Point>;

// What a link meets: a card, or the frame of a group (`card` 0).
struct End {
    nodes::GroupId group = 0;
    nodes::NodeId card = 0;
    bool operator==(const End&) const = default;
};

struct Placed {
    nodes::LinkRecord link;
    End from, to;
    core::Rect from_rect, to_rect;
    nodes::WireAxis axis;
};

float along(core::Point p, nodes::WireAxis axis) { return axis == nodes::WireAxis::vertical ? p.y.raw() : p.x.raw(); }
float across(core::Point p, nodes::WireAxis axis) { return axis == nodes::WireAxis::vertical ? p.x.raw() : p.y.raw(); }
core::Point point(float along, float across, nodes::WireAxis axis) {
    return axis == nodes::WireAxis::vertical ? core::Point{core::X{across}, core::Y{along}} : core::Point{core::X{along}, core::Y{across}};
}
core::Point far_corner(const core::Rect& r) { return {core::X{r.origin.x.raw() + r.extent.w.raw()}, core::Y{r.origin.y.raw() + r.extent.h.raw()}}; }

// The group a link is asked to meet, when it holds the card and not the link's other end; else the card.
End end_of(const nodes::Diagram& diagram, const std::map<nodes::GroupId, core::Rect>& frames, nodes::GroupId asked, nodes::NodeId card, nodes::NodeId other) {
    const auto holds = [&](nodes::NodeId id) { return std::ranges::contains(nodes::DiagramBoard::groups_around(diagram, id), asked); };
    return frames.contains(asked) && holds(card) && !holds(other) ? End{.group = asked} : End{.card = card};
}

std::vector<Placed> placed_links(const std::vector<nodes::LinkRecord>& links, const std::map<nodes::NodeId, core::Rect>& rects,
                                 const std::map<nodes::GroupId, core::Rect>& frames, const nodes::Diagram& diagram) {
    const auto rect_of = [&](const End& e) { return e.group ? frames.at(e.group) : rects.at(e.card); };
    std::vector<Placed> out;
    for (const auto& l : links) {
        if (!rects.contains(l.from) || !rects.contains(l.to)) continue;
        const End from = end_of(diagram, frames, l.opt.from_group, l.from, l.to), to = end_of(diagram, frames, l.opt.to_group, l.to, l.from);
        const bool down = nodes::DiagramBoard::direction_between(diagram, l.from, l.to) == nodes::TidyDirection::top_to_bottom;
        out.push_back({l, from, to, rect_of(from), rect_of(to), down ? nodes::WireAxis::vertical : nodes::WireAxis::horizontal});
    }
    return out;
}

// The point at `fraction` along a card's far edge (`far`: right or bottom) or near edge (left or top).
core::Point on_edge(core::Rect card, nodes::WireAxis axis, bool far_side, float fraction) {
    const float x = card.origin.x.raw(), y = card.origin.y.raw(), w = card.extent.w.raw(), h = card.extent.h.raw();
    if (axis == nodes::WireAxis::vertical) return {core::X{x + w * fraction}, core::Y{y + (far_side ? h : 0.f)}};
    return {core::X{x + (far_side ? w : 0.f)}, core::Y{y + h * fraction}};
}

// Where a card sits along the edges links meet: its centre y, or its centre x when they run down.
float centre_across(const core::Rect& r, nodes::WireAxis axis) { return (across(r.origin, axis) + across(far_corner(r), axis)) / 2.f; }

// `at`, on an edge of the card's rect, moved in to where a decision's slanted side is.
core::Point onto_shape(core::Point at, const core::Rect& r, ui::NodeShape shape, float scale) {
    if (shape != ui::NodeShape::decision) return at;
    const float half = r.extent.h.raw() / 2.f, in = std::min(ui::node_point * scale, r.extent.w.raw() / 3.f);
    if (half <= 0.f || in <= 0.f) return at;
    const float x0 = r.origin.x.raw(), x1 = x0 + r.extent.w.raw(), middle = r.origin.y.raw() + half;
    const float x = at.x.raw(), y = at.y.raw();
    if (x <= x0 || x >= x1) {   // on a side: towards the middle by how far it is from the point
        const float by = in * std::abs(y - middle) / half;
        return {core::X{x <= x0 ? x0 + by : x1 - by}, at.y};
    }
    const float from_side = std::min(x - x0, x1 - x);
    if (from_side >= in) return at;
    const float by = half * from_side / in;
    return {at.x, core::Y{y < middle ? middle - by : middle + by}};
}

// Where link `i` meets an edge, as a fraction of its length: the links that meet it (`end` says which) are in the order
// of `towards`, where each goes from there, ties in link order (so parallel links of one pair fan out), so wires do not
// cross needlessly; the k-th of n is at (k + 1) / (n + 1).
float spread(const std::vector<Placed>& links, std::size_t i, End Placed::* end, const std::vector<float>& towards) {
    std::size_t rank = 0, n = 0;
    for (std::size_t j = 0; j < links.size(); ++j) {
        if (links[j].*end != links[i].*end || links[j].axis != links[i].axis) continue;
        ++n;
        if (towards[j] < towards[i] || (towards[j] == towards[i] && j < i)) ++rank;
    }
    return static_cast<float>(rank + 1) / static_cast<float>(n + 1);
}

// What a link's route goes round: every card, and every group's frame, but its ends and what holds one or is in one.
std::vector<core::Rect> in_the_way(const std::map<nodes::NodeId, core::Rect>& rects, const std::map<nodes::GroupId, core::Rect>& frames,
                                   const nodes::Diagram& diagram, const Placed& l) {
    const auto around = [&](nodes::NodeId id) { return nodes::DiagramBoard::groups_around(diagram, id); };
    const auto around_from = around(l.link.from), around_to = around(l.link.to);
    const auto in_an_end = [&](nodes::NodeId id) {
        const auto groups = around(id);
        return std::ranges::any_of(groups, [&](nodes::GroupId g) { return g == l.from.group || g == l.to.group; });
    };
    const auto& groups = nodes::DiagramBoard::groups(diagram);
    const auto frame_in_an_end = [&](nodes::GroupId id) {
        for (auto g = groups.find(id); g != groups.end(); g = groups.find(g->second.parent))
            if (g->first == l.from.group || g->first == l.to.group) return true;
        return false;
    };
    std::vector<core::Rect> out;
    for (const auto& [id, frame] : frames)
        if (!std::ranges::contains(around_from, id) && !std::ranges::contains(around_to, id) && !frame_in_an_end(id)) out.push_back(frame);
    for (const auto& [id, r] : rects)
        if (id != l.link.from && id != l.link.to && !in_an_end(id)) out.push_back(r);
    return out;
}

bool same_pair(const Placed& a, const Placed& b) { return a.from == b.from && a.to == b.to; }

// The rank of link `i` among those of its pair, and how many they are.
std::pair<std::size_t, std::size_t> among_siblings(const std::vector<Placed>& links, std::size_t i) {
    std::size_t rank = 0, count = 0;
    for (std::size_t j = 0; j < links.size(); ++j) {
        if (!same_pair(links[j], links[i])) continue;
        if (j < i) ++rank;
        ++count;
    }
    return {rank, count};
}

// The most room a label of the links of `i`'s pair takes across them.
float widest_label(const std::vector<Placed>& links, std::size_t i, float scale, const ui::TextMeasurer* measurer) {
    float out = 0.f;
    for (const auto& l : links) {
        if (!same_pair(l, links[i]) || l.link.opt.label.empty()) continue;
        const auto size = label_size(l.link.opt.label, scale, measurer);
        out = std::max(out, l.axis == nodes::WireAxis::vertical ? size.w.raw() : size.h.raw());
    }
    return out;
}

// From `from` to `to` by way of a straight piece `off` across from the middle of the two, half as long as the way.
Path by_way_of(core::Point from, core::Point to, nodes::WireAxis axis, float off) {
    const float a = along(from, axis), b = along(to, axis), quarter = (b - a) / 4.f;
    const float lane = (across(from, axis) + across(to, axis)) / 2.f + off;
    Path out = nodes::polyline(nodes::wire_curve(from, point(a + quarter, lane, axis), axis, 0.f));
    std::ranges::copy(nodes::polyline(nodes::wire_curve(point(b - quarter, lane, axis), to, axis, 0.f)), std::back_inserter(out));
    return out;
}

// Three links of a pair or more leave no room for a label between their wires: they go apart half way, by a label and
// some. None when a card is there.
std::optional<Path> fanned(const std::vector<Placed>& links, std::size_t i, core::Point from, core::Point to,
                           const std::vector<core::Rect>& around, float scale, const ui::TextMeasurer* measurer) {
    const auto [rank, count] = among_siblings(links, i);
    const float label = count < 3 ? 0.f : widest_label(links, i, scale, measurer);
    if (label == 0.f) return std::nullopt;
    const float pitch = label + 3.f * label_gap * scale;
    const auto way = [&](std::size_t k) { return by_way_of(from, to, links[i].axis, pitch * (static_cast<float>(k) - static_cast<float>(count - 1) / 2.f)); };
    const auto blocked = [&](std::size_t k) {
        const Path path = way(k);
        return std::ranges::any_of(around, [&](const core::Rect& r) { return runs_under(path, r); });
    };
    if (blocked(0) || blocked(count - 1)) return std::nullopt;   // the outer ones: together or not at all
    return way(rank);
}

struct Routed {
    core::Point from, to;
    nodes::Route route;
    bool fanned = false;
};

// simplify: every link ranks against its card's other links and is routed against every card on
// every paint (and every link click), O(links * (links + cards)) with a list of the other cards
// per link; a call graph of tens of cards is nothing, but hundreds want the ends and routes kept
// until the cards move.
std::vector<Routed> routed(const std::vector<Placed>& links, const std::map<nodes::NodeId, core::Rect>& rects,
                           const std::map<nodes::GroupId, core::Rect>& frames, const nodes::Diagram& diagram,
                           const std::vector<float>& leaving, const std::vector<float>& arriving, float scale, const ui::TextMeasurer* measurer) {
    const auto shape_of = [&](const End& e) { return e.group ? ui::NodeShape::card : diagram.card(e.card).shape; };
    std::vector<Routed> out;
    std::vector<core::Rect> taken;   // the lanes of the links routed so far: the next one runs beside them
    for (std::size_t i = 0; i < links.size(); ++i) {
        const Placed& l = links[i];
        const core::Point from = onto_shape(on_edge(l.from_rect, l.axis, true, spread(links, i, &Placed::from, leaving)), l.from_rect, shape_of(l.from), scale);
        const core::Point to = onto_shape(on_edge(l.to_rect, l.axis, false, spread(links, i, &Placed::to, arriving)), l.to_rect, shape_of(l.to), scale);
        const auto around = in_the_way(rects, frames, diagram, l);
        auto route = nodes::routed_wire(from, to, l.axis, around, route_margin * scale, taken, nodes::min_reach * scale);
        taken.insert(taken.end(), route.lanes.begin(), route.lanes.end());
        auto apart = route.lanes.empty() ? fanned(links, i, from, to, around, scale, measurer) : std::nullopt;
        if (apart) out.push_back({from, to, {std::move(*apart), {}}, true});
        else out.push_back({from, to, std::move(route)});
    }
    return out;
}

// Where `path` is across the axis when it is `at` along it: its ends before and after it.
float across_at(const Path& path, float at, nodes::WireAxis axis) {
    for (std::size_t i = 1; i < path.size(); ++i) {
        const float a = along(path[i - 1], axis), b = along(path[i], axis);
        if (at > b) continue;
        const float f = b > a ? std::clamp((at - a) / (b - a), 0.f, 1.f) : 0.f;
        return across(path[i - 1], axis) + f * (across(path[i], axis) - across(path[i - 1], axis));
    }
    return across(path.back(), axis);
}

// Where each link is once those of its edge that go round something are in their lanes, the nearest lane counting: what
// orders them at the edge. `otherwise` where none does.
std::vector<float> at_first_lane(const std::vector<Placed>& links, const std::vector<Routed>& routes, End Placed::* end, bool leaving,
                                 const std::vector<float>& otherwise) {
    std::vector<float> out = otherwise;
    for (std::size_t i = 0; i < links.size(); ++i) {
        std::optional<float> nearest;
        for (std::size_t j = 0; j < links.size(); ++j) {
            if (links[j].*end != links[i].*end || links[j].axis != links[i].axis || routes[j].route.lanes.empty()) continue;
            const auto& lanes = routes[j].route.lanes;
            const float at = leaving ? along(lanes.front().origin, links[j].axis) : along(far_corner(lanes.back()), links[j].axis);
            nearest = !nearest ? at : leaving ? std::min(*nearest, at) : std::max(*nearest, at);
        }
        if (nearest) out[i] = across_at(routes[i].route.path, *nearest, links[i].axis);
    }
    return out;
}

// The links that go forward: from their source's right edge to their target's left edge (bottom to top when they run
// down), spread along each edge, round the other cards. Their order at an edge is by where their other end is; when some
// go round something, by where that takes them.
std::vector<LinkRun> forward_runs(const std::vector<Placed>& links, const std::map<nodes::NodeId, core::Rect>& rects,
                                  const std::map<nodes::GroupId, core::Rect>& frames, const nodes::Diagram& diagram, float scale,
                                  const ui::TextMeasurer* measurer) {
    std::vector<float> leaving, arriving;
    for (const auto& l : links) {
        leaving.push_back(centre_across(l.to_rect, l.axis));
        arriving.push_back(centre_across(l.from_rect, l.axis));
    }
    auto routes = routed(links, rects, frames, diagram, leaving, arriving, scale, measurer);
    const auto left = at_first_lane(links, routes, &Placed::from, true, leaving);
    const auto entered = at_first_lane(links, routes, &Placed::to, false, arriving);
    if (left != leaving || entered != arriving) routes = routed(links, rects, frames, diagram, left, entered, scale, measurer);
    std::vector<LinkRun> out;
    for (std::size_t i = 0; i < links.size(); ++i) {
        const auto [rank, count] = among_siblings(links, i);
        const auto& l = links[i].link;
        out.push_back({l.id, routes[i].from, routes[i].to, l.weight, l.opt, links[i].axis, rank, count, std::move(routes[i].route.path)});
        out.back().fanned = routes[i].fanned;
    }
    return out;
}

// Of the links that run along `axis`: those that go back, and those of connect() from a card to itself.
std::vector<LinkRun> loop_runs(const std::vector<Placed>& links, const std::map<nodes::NodeId, core::Rect>& rects, nodes::WireAxis axis,
                               float scale, const ui::TextMeasurer* measurer) {
    std::vector<core::Rect> boxes;
    std::map<std::pair<nodes::GroupId, nodes::NodeId>, std::size_t> place;
    const auto place_of = [&](const End& e, const core::Rect& r) {
        const auto [it, added] = place.try_emplace({e.group, e.card}, boxes.size());
        if (added) boxes.push_back(r);
        return it->second;
    };
    for (const auto& [id, r] : rects) place_of(End{.card = id}, r);
    std::vector<Placed> kept;
    std::ranges::copy_if(links, std::back_inserter(kept), [&](const Placed& l) { return l.axis == axis; });
    std::vector<nodes::BackLink> loops;
    for (const auto& l : kept) {
        const auto size = label_size(l.link.opt.label, scale, measurer);
        const float room = l.link.opt.label.empty() ? 0.f : axis == nodes::WireAxis::vertical ? size.w.raw() : size.h.raw();
        loops.push_back({place_of(l.from, l.from_rect), place_of(l.to, l.to_rect), room});
    }
    auto routes = nodes::back_routes(loops, boxes, axis, loop_gap * scale);
    std::vector<LinkRun> out;
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const auto& l = kept[i].link;
        const core::Point from = routes[i].path.front(), to = routes[i].path.back();
        out.push_back({l.id, from, to, l.weight, l.opt, axis, 0, 1, std::move(routes[i].path), routes[i].middle, routes[i].before});
    }
    return out;
}

} // namespace

bool rects_overlap(const core::Rect& a, const core::Rect& b) {
    return a.origin.x.raw() < b.origin.x.raw() + b.extent.w.raw() && b.origin.x.raw() < a.origin.x.raw() + a.extent.w.raw() &&
           a.origin.y.raw() < b.origin.y.raw() + b.extent.h.raw() && b.origin.y.raw() < a.origin.y.raw() + a.extent.h.raw();
}

bool runs_under(const std::vector<core::Point>& path, const core::Rect& r) {
    for (std::size_t i = 1; i < path.size(); ++i) {
        const core::Point a = path[i - 1], b = path[i];
        const core::Rect piece{{std::min(a.x, b.x), std::min(a.y, b.y)},
                               {core::Width{std::abs(b.x.raw() - a.x.raw())}, core::Height{std::abs(b.y.raw() - a.y.raw())}}};
        if (rects_overlap(r, piece)) return true;
    }
    return false;
}

std::optional<core::Offset> moved_together(const std::map<nodes::NodeId, core::Rect>& then, const std::map<nodes::NodeId, core::Rect>& now) {
    constexpr float same = 0.02f;   // a hundredth of a pixel or two: a pan's rounding
    if (then.size() != now.size() || now.empty()) return std::nullopt;
    const core::Offset by = now.begin()->second.origin - then.begin()->second.origin;
    const auto alike = [&](const auto& a, const auto& b) {
        const core::Offset d = b.second.origin - a.second.origin;
        return a.first == b.first && a.second.extent == b.second.extent
            && std::abs(d.dx.raw() - by.dx.raw()) < same && std::abs(d.dy.raw() - by.dy.raw()) < same;
    };
    return std::ranges::equal(then, now, alike) ? std::optional{by} : std::nullopt;
}

std::vector<LinkRun> moved(std::vector<LinkRun> runs, core::Offset by) {
    for (auto& run : runs) {
        run.from = run.from + by;
        run.to = run.to + by;
        for (auto& p : run.path) p = p + by;
        if (run.label_at) run.label_at = *run.label_at + by;
        run.pill.origin = run.pill.origin + by;
    }
    return runs;
}

core::Size label_size(const std::string& label, float scale, const ui::TextMeasurer* measurer) {
    const float size = label_text_size * scale;
    return {core::Width{ui::text_width(measurer, label, size) + 2.f * label_pad_x * scale},
            core::Height{ui::line_height(measurer, size) + 2.f * label_pad_y * scale}};
}

std::vector<LinkRun> route_links(const std::vector<nodes::LinkRecord>& links, const std::map<nodes::NodeId, core::Rect>& rects,
                                 const std::map<nodes::GroupId, core::Rect>& frames, const nodes::Diagram& diagram, float scale,
                                 const ui::TextMeasurer* measurer) {
    std::vector<Placed> forward, back;
    for (auto& l : placed_links(links, rects, frames, diagram)) {
        const bool loops = nodes::goes_back(l.from_rect, l.to_rect, l.axis);
        if (loops && l.link.by_link && l.link.from == l.link.to) continue;   // link() keeps a recursion undrawn
        (loops ? back : forward).push_back(std::move(l));
    }
    auto out = forward_runs(forward, rects, frames, diagram, scale, measurer);
    for (const auto axis : {nodes::WireAxis::horizontal, nodes::WireAxis::vertical})
        std::ranges::move(loop_runs(back, rects, axis, scale, measurer), std::back_inserter(out));
    return out;
}

} // namespace prism::app::node_board_detail
