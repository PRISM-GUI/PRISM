#include "node_board_parts.hpp"

#include <numbers>
#include <prism/app/widget_tree.hpp>
#include <prism/nodes/back_route.hpp>
#include <prism/nodes/wire_geometry.hpp>
#include <prism/nodes/wire_route.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <vector>

namespace prism::app::node_board_detail {

namespace {

constexpr float grid_step = 20.f;      // board units between two grid lines
constexpr float grid_floor = 8.f;      // on screen, px: closer than this the grid is left out
constexpr float grid_dot_radius = 1.5f;   // covers its pixel even when it sits on a pixel corner at 1x

// Where the grid's first line falls in the board's own coordinates. The background is unzoomed and
// a card at `position` sits at zoom * (position + pan), so the grid follows the same pan and zoom.
float first_line(float moved, float step) {
    const float rest = std::fmod(moved, step);
    return rest < 0.f ? rest + step : rest;
}

// `fn` once per grid line from `first` up to `extent`, `step` apart.
template <class Fn>
void for_each_line(float first, float step, float extent, Fn&& fn) {
    for (int i = 0;; ++i) {
        const float at = first + static_cast<float>(i) * step;
        if (at > extent) return;
        fn(at);
    }
}

} // namespace

void draw_grid(render::DrawList& dl, core::Size extent, const ui::Theme& t, const nodes::BoardView& view) {
    // simplify: one command per dot (or per line), every frame a view or theme change redraws it.
    // A fine grid on a large board is thousands of commands; a tiled pattern the backend repeats
    // is the upgrade, once drawing them costs more than it is worth.
    const float step = grid_step * view.zoom;
    if (step < grid_floor || t.node_grid.a == 0) return;
    const float x0 = first_line(view.zoom * view.pan.x.raw(), step);
    const float y0 = first_line(view.zoom * view.pan.y.raw(), step);
    if (t.node_grid_dots) {
        for_each_line(y0, step, extent.h.raw(), [&](float y) {
            for_each_line(x0, step, extent.w.raw(), [&](float x) {
                dl.circle(core::Point{core::X{x}, core::Y{y}}, grid_dot_radius, t.node_grid);
            });
        });
        return;
    }
    for_each_line(x0, step, extent.w.raw(), [&](float x) {
        dl.line(core::Point{core::X{x}, core::Y{0.f}}, core::Point{core::X{x}, core::Y{extent.h.raw()}},
                t.node_grid, 1.f);
    });
    for_each_line(y0, step, extent.h.raw(), [&](float y) {
        dl.line(core::Point{core::X{0.f}, core::Y{y}}, core::Point{core::X{extent.w.raw()}, core::Y{y}},
                t.node_grid, 1.f);
    });
}

namespace {

constexpr float thin_wire = 2.f;
constexpr float thick_wire = 3.f;   // a waveform's: it carries a curve, not a scalar
constexpr float wire_under = 9.f;   // the soft stroke drawn under a selected wire
constexpr float wire_under_alpha = 0.25f;
constexpr float dot_side_floor = 4.f;
constexpr float guide_alpha = 0.6f;
constexpr float selected_ring = 2.f;   // the selected card's border and the glow outside it
constexpr float faded_port_alpha = 0.35f;

// A size drawn to the cards' zoom, never below `floor` px: a wire or a dot zoomed far out stays seen.
float zoomed(float size, float scale, float floor) { return std::max(size * scale, floor); }

// `c` at a fraction of its own alpha: a selected wire's under-stroke, a port a drag cannot take.
Color faded(Color c, float by) {
    c.a = static_cast<std::uint8_t>(float(c.a) * by + 0.5f);
    return c;
}

// How opaque a muted card or link is drawn; the others are drawn as they are.
constexpr float muted_alpha = 0.45f;
constexpr float flagged_tint_alpha = 0.35f;   // the error colour over a flagged card's header

// A port's colour: the theme's wire colour for its type's slot.
Color port_color(const ui::Theme& t, const nodes::Port& port) {
    return t.node_wires[nodes::wire_slot(port.type())];
}

// A wire's stroke: a waveform is drawn thicker than the scalars are.
float wire_width(const nodes::Port& port) {
    static const nodes::TypeKey waveform = nodes::type_key<std::vector<double>>();
    return port.type() == waveform ? thick_wire : thin_wire;
}

// `side` square, centred on `at`.
core::Rect square_at(core::Point at, float side) {
    return {core::Point{core::X{at.x.raw() - side / 2.f}, core::Y{at.y.raw() - side / 2.f}},
            core::Size{core::Width{side}, core::Height{side}}};
}

// How opaque a port's dot is: while a wire is dragged, the dots it cannot be dropped on fade.
float port_alpha(const NodeBoardParts& parts, nodes::PortRef port) {
    const auto* drag = parts.tree->drag();
    if (!drag || !drag->value.has_value()) return 1.f;
    const auto* wire = std::any_cast<PortDrag>(&drag->value);
    if (!wire || wire->graph != parts.graph) return 1.f;
    return parts.graph->can_connect(wire->from, port) ? 1.f : faded_port_alpha;
}
} // namespace

// The probe, while the pointer is still on the board's background (a card or the window's edge
// took the hover) and its wire is still there.
const Probe* shown_probe(const NodeBoardParts& parts) {
    const bool on_background = parts.tree->hovered_id() == parts.background_id;
    return on_background && parts.probe && parts.graph->edge(parts.probe->edge) ? &*parts.probe : nullptr;
}

namespace {

// The point at `fraction` along a card's far edge (`far`: right or bottom) or near edge (left or top).
core::Point on_edge(core::Rect card, nodes::WireAxis axis, bool far_side, float fraction) {
    const float x = card.origin.x.raw(), y = card.origin.y.raw(), w = card.extent.w.raw(), h = card.extent.h.raw();
    if (axis == nodes::WireAxis::vertical) return {core::X{x + w * fraction}, core::Y{y + (far_side ? h : 0.f)}};
    return {core::X{x + (far_side ? w : 0.f)}, core::Y{y + h * fraction}};
}

// Where a card sits along the edges links meet: its centre y, or its centre x when they run down.
float centre_along(const core::Rect& r, nodes::WireAxis axis) {
    return axis == nodes::WireAxis::vertical ? r.origin.x.raw() + r.extent.w.raw() / 2.f
                                             : r.origin.y.raw() + r.extent.h.raw() / 2.f;
}

// Where link `i` of `kept` meets an edge, as a fraction of its length: the links of that card side
// (`same` says which) are ordered by the position along the edge of the card at their other end (`by`), ties in link
// order (so parallel links of one pair fan out), so wires do not cross needlessly; the k-th of n is at (k + 1) / (n + 1).
float spread(const std::vector<nodes::LinkRecord>& kept, std::size_t i, const auto& same, const auto& by) {
    const auto n = std::ranges::count_if(kept, same);
    std::size_t rank = 0;
    for (std::size_t j = 0; j < kept.size(); ++j)
        if (same(kept[j]) && (by(kept[j]) < by(kept[i]) || (by(kept[j]) == by(kept[i]) && j < i))) ++rank;
    return static_cast<float>(rank + 1) / static_cast<float>(n + 1);
}

struct LinkRun {
    nodes::LinkId id;
    core::Point from, to;
    int weight;
    nodes::LinkOptions opt;
    nodes::WireAxis axis;
    std::size_t rank, siblings;   // among the links of the same pair, in link order
    std::vector<core::Point> path;   // drawn, labelled and hit: round the cards between its ends
    std::optional<core::Point> label_at{};   // where its label goes, beside; else along the path
    bool label_before = false;       // on the left of label_at, or above it
    core::Rect pill{};               // of its label: place_labels
};

bool same_pair(const nodes::LinkRecord& a, const nodes::LinkRecord& b) { return a.from == b.from && a.to == b.to; }

std::size_t parallel_count(const std::vector<nodes::LinkRecord>& kept, std::size_t i) {
    return static_cast<std::size_t>(std::ranges::count_if(kept, [&](const auto& x) { return same_pair(x, kept[i]); }));
}

std::size_t parallel_rank(const std::vector<nodes::LinkRecord>& kept, std::size_t i) {
    return static_cast<std::size_t>(
        std::ranges::count_if(kept.begin(), kept.begin() + static_cast<std::ptrdiff_t>(i), [&](const auto& x) { return same_pair(x, kept[i]); }));
}

constexpr float route_margin = 12.f;   // how far a link stays from a card it goes round, at zoom 1

// What a link's route goes round: every card but the two it joins, and the frames of the groups neither is in.
std::vector<core::Rect> in_the_way(const std::map<nodes::NodeId, core::Rect>& rects, const std::map<nodes::GroupId, core::Rect>& frames,
                                   const nodes::Diagram& diagram, nodes::NodeId from, nodes::NodeId to) {
    std::vector<core::Rect> out;
    const auto around_from = nodes::DiagramBoard::groups_around(diagram, from), around_to = nodes::DiagramBoard::groups_around(diagram, to);
    for (const auto& [id, frame] : frames)
        if (!std::ranges::contains(around_from, id) && !std::ranges::contains(around_to, id)) out.push_back(frame);
    for (const auto& [id, r] : rects)
        if (id != from && id != to) out.push_back(r);
    return out;
}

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

// Where each link of a diagram runs: from its source card's right edge to its target's left edge
// (bottom to top when they run top to bottom: `axis_of` says, link by link), spread along each edge as `spread` says, round the other cards
// (routed_wire). A link to a card with no rect, or one that goes back (loop_runs), is left out.
// simplify: every link ranks against its card's other links and is routed against every card on
// every paint (and every link click), O(links * (links + cards)) with a list of the other cards
// per link; a call graph of tens of cards is nothing, but hundreds want the ends and routes kept
// until the cards move.
std::vector<LinkRun> link_ends(const std::vector<nodes::LinkRecord>& links,
                               const std::map<nodes::NodeId, core::Rect>& rects, const std::map<nodes::GroupId, core::Rect>& frames,
                               const nodes::Diagram& diagram, const auto& axis_of, float scale) {
    const auto shape_of = [&](nodes::NodeId id) { return diagram.card(id).shape; };
    std::vector<nodes::LinkRecord> kept;
    std::ranges::copy_if(links, std::back_inserter(kept), [&](const nodes::LinkRecord& l) {
        return rects.contains(l.from) && rects.contains(l.to) && !nodes::goes_back(rects.at(l.from), rects.at(l.to), axis_of(l));
    });
    std::vector<LinkRun> out;
    std::vector<core::Rect> taken;   // the lanes of the links routed so far: the next one runs beside them
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const auto& l = kept[i];
        const nodes::WireAxis axis = axis_of(l);
        const auto leaves = [&](const nodes::LinkRecord& x) { return x.from == l.from && axis_of(x) == axis; };
        const auto enters = [&](const nodes::LinkRecord& x) { return x.to == l.to && axis_of(x) == axis; };
        const auto target_at = [&](const nodes::LinkRecord& x) { return centre_along(rects.at(x.to), axis); };
        const auto source_at = [&](const nodes::LinkRecord& x) { return centre_along(rects.at(x.from), axis); };
        const core::Point from = onto_shape(on_edge(rects.at(l.from), axis, true, spread(kept, i, leaves, target_at)),
                                            rects.at(l.from), shape_of(l.from), scale);
        const core::Point to = onto_shape(on_edge(rects.at(l.to), axis, false, spread(kept, i, enters, source_at)),
                                          rects.at(l.to), shape_of(l.to), scale);
        const auto around = in_the_way(rects, frames, diagram, l.from, l.to);
        auto route = nodes::routed_wire(from, to, axis, around, route_margin * scale, taken, nodes::min_reach * scale);
        taken.insert(taken.end(), route.lanes.begin(), route.lanes.end());
        out.push_back({l.id, from, to, l.weight, l.opt, axis, parallel_rank(kept, i), parallel_count(kept, i),
                       std::move(route.path)});
    }
    return out;
}

// A link's stroke: the base grows with log2 of its weight, capped so a huge weight stays readable.
float link_width(int weight) {
    return thin_wire * std::min(1.f + std::log2(static_cast<float>(std::max(weight, 1))) / 4.f, 2.5f);
}

constexpr float arrow_length = 9.f, arrow_half_width = 4.5f;

// The curve's last point and the way it points, to place a head's corners: `at` goes `along` back from the
// tip and `across` to the side, both in px at scale 1 (the zoom is applied here, once).
struct HeadFrame {
    core::Point tip;
    float ux, uy, scale;
    core::Point at(float along, float across) const {
        return {core::X{tip.x.raw() - ux * along * scale - uy * across * scale},
                core::Y{tip.y.raw() - uy * along * scale + ux * across * scale}};
    }
};

HeadFrame head_frame(const std::vector<core::Point>& curve, float scale) {
    const core::Point tip = curve.back();
    const auto before_it = std::ranges::find_if(curve.rbegin(), curve.rend(), [&](core::Point p) {
        return p.x != tip.x || p.y != tip.y;
    });
    if (before_it == curve.rend()) return {tip, 1.f, 0.f, scale};   // both ends in one place: no way to point
    const core::Point before = *before_it;
    const float dx = tip.x.raw() - before.x.raw(), dy = tip.y.raw() - before.y.raw();
    const float len = std::max(std::hypot(dx, dy), 1e-3f);
    return {tip, dx / len, dy / len, scale};
}

// A head's half width follows the stroke (never under 1.5x) so a heavy wire does not drown its head.
// `width` is the stroke before zoom.
float head_half_width(float base, float width) { return std::max(base, 1.5f * width); }

std::vector<core::Point> arrowhead(const HeadFrame& f, float width) {
    const float half = head_half_width(arrow_half_width, width);
    return {f.tip, f.at(arrow_length, half), f.at(arrow_length, -half)};
}

constexpr float dash_on = 6.f, dash_off = 4.f;   // px at scale 1
constexpr float thick_factor = 2.f;
constexpr float diamond_length = 16.f, diamond_half_width = 5.f;
constexpr float label_text_size = 11.f;
constexpr float label_pad_x = 6.f, label_pad_y = 2.f, label_radius = 8.f;
constexpr float label_gap = 4.f;   // between the pill and the wire

core::Point lerp(core::Point a, core::Point b, float f) {
    return {core::X{a.x.raw() + (b.x.raw() - a.x.raw()) * f}, core::Y{a.y.raw() + (b.y.raw() - a.y.raw()) * f}};
}

float distance(core::Point a, core::Point b) { return std::hypot(b.x.raw() - a.x.raw(), b.y.raw() - a.y.raw()); }

// `curve` cut into dashes: `on` px drawn, `off` px skipped, from its start.
// simplify: the DrawList has no dash primitive, so one polyline per dash; a long dashed wire on a
// big board is hundreds of commands. A backend-side dash pattern is the upgrade.
std::vector<std::vector<core::Point>> dashes(const std::vector<core::Point>& curve, float on, float off) {
    std::vector<std::vector<core::Point>> out;
    std::vector<core::Point> dash{curve.front()};
    bool drawing = true;
    float left = on;
    for (std::size_t i = 1; i < curve.size(); ++i) {
        core::Point from = curve[i - 1];
        float seg = distance(from, curve[i]);
        while (seg > left) {
            from = lerp(from, curve[i], left / seg);
            seg -= left;
            if (drawing) {
                dash.push_back(from);
                out.push_back(std::move(dash));
                dash.clear();
            } else {
                dash = {from};
            }
            drawing = !drawing;
            left = drawing ? on : off;
        }
        left -= seg;
        if (drawing) dash.push_back(curve[i]);
    }
    if (drawing && dash.size() > 1) out.push_back(std::move(dash));
    return out;
}

// A head's outline, tip first, then round the shape: a triangle for the arrow, a diamond widest
// half way along its length for the others.
std::vector<core::Point> head_outline(const std::vector<core::Point>& curve, float scale, float width,
                                      nodes::LinkHead head) {
    const auto f = head_frame(curve, scale);
    if (head != nodes::LinkHead::diamond && head != nodes::LinkHead::open_diamond) return arrowhead(f, width);
    const float half = head_half_width(diamond_half_width, width);
    return {f.tip, f.at(diamond_length / 2.f, half), f.at(diamond_length, 0.f), f.at(diamond_length / 2.f, -half)};
}

// `curve` without its last `by` px: a diamond's wire ends at the diamond's back, not under it.
// A curve no longer than that is left whole.
std::vector<core::Point> shortened(const std::vector<core::Point>& curve, float by) {
    auto out = curve;
    while (out.size() > 1) {
        const float seg = distance(out[out.size() - 2], out.back());
        if (seg > by) {
            out.back() = lerp(out.back(), out[out.size() - 2], by / seg);
            return out;
        }
        by -= seg;
        out.pop_back();
    }
    return curve;
}

// The outline as a triangle strip, which is what a filled polygon takes.
std::vector<core::Point> as_strip(std::vector<core::Point> loop) {
    if (loop.size() == 4) std::swap(loop[2], loop[3]);
    return loop;
}

void draw_head(render::DrawList& dl, const std::vector<core::Point>& curve, float scale, float width,
               nodes::LinkHead head, Color color, const ui::Theme& t) {
    if (head == nodes::LinkHead::none) return;
    auto outline = head_outline(curve, scale, width, head);
    const bool hollow = head == nodes::LinkHead::triangle || head == nodes::LinkHead::open_diamond;
    if (!hollow) return dl.filled_polygon(as_strip(std::move(outline)), color);
    dl.filled_polygon(as_strip(outline), t.node_board_bg);
    outline.push_back(outline.front());
    dl.polyline(std::move(outline), color, zoomed(1.f, scale, 1.f));
}

void draw_stroke(render::DrawList& dl, const std::vector<core::Point>& curve, nodes::LinkStyle style, float width,
                 float scale, Color color) {
    const float px = zoomed(style == nodes::LinkStyle::thick ? width * thick_factor : width, scale, 1.f);
    if (style != nodes::LinkStyle::dashed) return dl.polyline(curve, color, px);
    for (auto& dash : dashes(curve, dash_on * scale, dash_off * scale)) dl.polyline(std::move(dash), color, px);
}

// The point at `fraction` of `curve`'s length.
core::Point along(const std::vector<core::Point>& curve, float fraction) {
    float total = 0.f;
    for (std::size_t i = 1; i < curve.size(); ++i) total += distance(curve[i - 1], curve[i]);
    float left = total * fraction;
    for (std::size_t i = 1; i < curve.size(); ++i) {
        const float seg = distance(curve[i - 1], curve[i]);
        if (seg >= left) return lerp(curve[i - 1], curve[i], seg > 0.f ? left / seg : 0.f);
        left -= seg;
    }
    return curve.back();
}

// A label's pill, the one rect painted and hit. Alone, it is centred on the wire and lifted clear of it.
// The k-th of n parallel links puts its pill (k + 1) / (n + 1) of the way along its wire, so the pills do
// not stack; the first half of them go above (left to right) or left of (top to bottom) their wire, the
// rest below or right of it, so a pill meets neither another nor the other wire.
// simplify: a third parallel link's pill can still touch a neighbour's wire; only fans of two are clear.
// The pill on one side of the wire at `at`: `before` is above it (left of it when stacked across a vertical wire).
core::Rect pill_beside(core::Point at, core::Size box, float lift, bool across, bool before) {
    if (across)
        return {core::Point{core::X{before ? at.x.raw() - box.w.raw() - lift : at.x.raw() + lift},
                            core::Y{at.y.raw() - box.h.raw() / 2.f}},
                box};
    return {core::Point{core::X{at.x.raw() - box.w.raw() / 2.f},
                        core::Y{before ? at.y.raw() - box.h.raw() - lift : at.y.raw() + lift}},
            box};
}

bool rects_overlap(const core::Rect& a, const core::Rect& b) {
    return a.origin.x.raw() < b.origin.x.raw() + b.extent.w.raw() && b.origin.x.raw() < a.origin.x.raw() + a.extent.w.raw() &&
           a.origin.y.raw() < b.origin.y.raw() + b.extent.h.raw() && b.origin.y.raw() < a.origin.y.raw() + a.extent.h.raw();
}

core::Size label_size(const std::string& label, float scale, const ui::TextMeasurer* measurer) {
    const float size = label_text_size * scale;
    return {core::Width{ui::text_width(measurer, label, size) + 2.f * label_pad_x * scale},
            core::Height{ui::line_height(measurer, size) + 2.f * label_pad_y * scale}};
}

// Where a label may go, best first: at its place along the wire, on its usual side, then on the other, then a
// little before or after. A loop's, or a message to its own sender's, has only one place.
std::vector<core::Rect> label_places(const LinkRun& run, float scale, const ui::TextMeasurer* measurer) {
    const core::Size box = label_size(run.opt.label, scale, measurer);
    if (run.label_at) return {pill_beside(*run.label_at, box, label_gap * scale, run.axis == nodes::WireAxis::vertical, run.label_before)};
    const float usual = static_cast<float>(run.rank + 1) / static_cast<float>(run.siblings + 1);
    const float lift = zoomed(link_width(run.weight), scale, 1.f) / 2.f + label_gap * scale;
    const bool before = 2 * run.rank < run.siblings;
    const bool across = run.axis == nodes::WireAxis::vertical && run.siblings > 1;
    std::vector<core::Rect> out;
    for (const float slide : {0.f, -0.1f, 0.1f, -0.2f, 0.2f, -0.3f, 0.3f}) {
        const core::Point at = along(run.path, std::clamp(usual + slide, 0.05f, 0.95f));
        for (const bool side : {before, !before}) out.push_back(pill_beside(at, box, lift, across, side));
    }
    return out;
}

// Whether `run`'s wire goes under `pill`. The box of each piece of the path stands for the piece: exact for
// a straight lane, near enough for the short pieces of a curve.
bool runs_under(const LinkRun& run, const core::Rect& pill) {
    for (std::size_t i = 1; i < run.path.size(); ++i) {
        const core::Point a = run.path[i - 1], b = run.path[i];
        const core::Rect piece{{std::min(a.x, b.x), std::min(a.y, b.y)},
                               {core::Width{std::abs(b.x.raw() - a.x.raw())}, core::Height{std::abs(b.y.raw() - a.y.raw())}}};
        if (rects_overlap(pill, piece)) return true;
    }
    return false;
}

// Gives every label its pill: its first place that covers no card, no pill given before, and no other
// link's wire, whose label it would seem to be; else one on a wire; else the first of all.
// simplify: in link order, never moving one already placed; every place is held against every wire, on every
// paint. Upgrade path: keep the pills until a card moves.
void place_labels(std::vector<LinkRun>& runs, const std::vector<core::Rect>& cards, float scale, const ui::TextMeasurer* measurer) {
    std::vector<core::Rect> taken = cards;
    const auto place = [&](LinkRun& run) {
        const auto places = label_places(run, scale, measurer);
        const auto free = [&](const core::Rect& pill) {
            return std::ranges::none_of(taken, [&](const core::Rect& r) { return rects_overlap(pill, r); });
        };
        const auto clear = [&](const core::Rect& pill) {
            return free(pill) && std::ranges::none_of(runs, [&](const LinkRun& other) { return other.id != run.id && runs_under(other, pill); });
        };
        auto best = std::ranges::find_if(places, clear);
        if (best == places.end()) best = std::ranges::find_if(places, free);
        run.pill = best == places.end() ? places.front() : *best;
        taken.push_back(run.pill);
    };
    for (const bool fixed : {true, false})
        for (auto& run : runs)
            if (!run.opt.label.empty() && run.label_at.has_value() == fixed) place(run);
}

void draw_label(render::DrawList& dl, const LinkRun& run, float scale, const ui::Theme& t, Color text) {
    const core::Rect& pill = run.pill;
    dl.rounded_rect(pill, t.surface, label_radius * scale);
    dl.text(run.opt.label, pill.origin + core::Offset{core::DX{label_pad_x * scale}, core::DY{label_pad_y * scale}},
            label_text_size * scale, text);
}

} // namespace

// A link's colour: the wire's; the theme's error colour when flagged; muted text colour, faint, when muted.
Color link_color(nodes::Emphasis emphasis, const ui::Theme& t) {
    switch (emphasis) {
    case nodes::Emphasis::flagged: return t.error;
    case nodes::Emphasis::muted: return faded(t.text_muted, muted_alpha);
    case nodes::Emphasis::normal: break;
    }
    return t.node_wires[0];
}

namespace {

// A label's text: the theme's, or the link's own faint colour when muted. Its pill stays opaque.
Color label_text_color(nodes::Emphasis emphasis, const ui::Theme& t) {
    return emphasis == nodes::Emphasis::muted ? link_color(emphasis, t) : t.text;
}

// A selected link wins over its emphasis colour.
void draw_link(render::DrawList& dl, const LinkRun& run, bool selected, float scale, const ui::Theme& t) {
    const auto& curve = run.path;
    const float width = link_width(run.weight);
    const Color color = selected ? t.accent : link_color(run.opt.emphasis, t);
    const bool diamond = run.opt.head == nodes::LinkHead::diamond || run.opt.head == nodes::LinkHead::open_diamond;
    draw_stroke(dl, diamond ? shortened(curve, diamond_length * scale) : curve, run.opt.style, width, scale, color);
    draw_head(dl, curve, scale, width, run.opt.head, color, t);
}

constexpr float loop_gap = 16.f;   // from a card to a loop's lane, at zoom 1

// Of the links that run along `axis`: those that go back, and those of connect() from a card to itself (link() keeps a recursion undrawn).
std::vector<LinkRun> loop_runs(const std::vector<nodes::LinkRecord>& links, const std::map<nodes::NodeId, core::Rect>& rects,
                               nodes::WireAxis axis, const auto& axis_of, float scale, const ui::TextMeasurer* measurer) {
    std::vector<core::Rect> cards;
    std::map<nodes::NodeId, std::size_t> place;
    for (const auto& [id, r] : rects) {
        place.emplace(id, cards.size());
        cards.push_back(r);
    }
    std::vector<nodes::LinkRecord> kept;
    std::vector<nodes::BackLink> loops;
    for (const auto& l : links) {
        if (!rects.contains(l.from) || !rects.contains(l.to) || (l.by_link && l.from == l.to)) continue;
        if (axis_of(l) != axis || !nodes::goes_back(rects.at(l.from), rects.at(l.to), axis)) continue;
        const auto size = label_size(l.opt.label, scale, measurer);
        const float room = l.opt.label.empty() ? 0.f : axis == nodes::WireAxis::vertical ? size.w.raw() : size.h.raw();
        kept.push_back(l);
        loops.push_back({place.at(l.from), place.at(l.to), room});
    }
    auto routes = nodes::back_routes(loops, cards, axis, loop_gap * scale);
    std::vector<LinkRun> out;
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const auto &l = kept[i];
        const core::Point from = routes[i].path.front(), to = routes[i].path.back();
        out.push_back({l.id, from, to, l.weight, l.opt, axis, 0, 1, std::move(routes[i].path), routes[i].middle, routes[i].before});
    }
    return out;
}

// A sequence diagram's messages, drawn and hit as links are.
std::vector<LinkRun> message_runs(const SequenceShape& shape, const nodes::Diagram& diagram) {
    std::vector<LinkRun> out;
    for (const auto& m : shape.messages)
        out.push_back({m.link, m.path.front(), m.path.back(), 1, diagram.link_options(m.link), m.self ? nodes::WireAxis::vertical : nodes::WireAxis::horizontal, 0, 1, m.path,
                       m.self ? std::optional{lerp(m.path[1], m.path[2], 0.5f)} : std::nullopt});
    return out;
}

constexpr float group_title_size = 12.f;
constexpr float group_title_inset = 8.f;

core::Rect bounds_of(const std::vector<core::Rect>& rects) {
    float x0 = rects.front().origin.x.raw(), y0 = rects.front().origin.y.raw(), x1 = x0, y1 = y0;
    for (const auto& r : rects) {
        x0 = std::min(x0, r.origin.x.raw());
        y0 = std::min(y0, r.origin.y.raw());
        x1 = std::max(x1, r.origin.x.raw() + r.extent.w.raw());
        y1 = std::max(y1, r.origin.y.raw() + r.extent.h.raw());
    }
    return {core::Point{core::X{x0}, core::Y{y0}}, core::Size{core::Width{x1 - x0}, core::Height{y1 - y0}}};
}

// A group's frame: its cards' and child frames' bounds grown by the padding, with the title band
// on top. A parent has a lower id than its children, so a descending walk has the children first.
// A title wider than the cards is not cut: the frame grows to the right to hold it.
// simplify: tidy does not know a title's width, so a very long title can overlap the block beside
// it; upgrade path: hand tidy each group's title width as the block's minimum width.
std::map<nodes::GroupId, core::Rect> group_frames(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale,
                                                  const ui::TextMeasurer* measurer) {
    const auto& groups = nodes::DiagramBoard::groups(*parts.diagram);
    const float pad = nodes::group_padding * scale, band = nodes::group_title_band * scale;
    std::map<nodes::GroupId, core::Rect> out;
    for (auto group = groups.rbegin(); group != groups.rend(); ++group) {
        std::vector<core::Rect> inside;
        for (const auto& [id, card] : parts.cards)
            if (const auto r = rect_of(card); r && parts.diagram->card(id).group == group->first) inside.push_back(*r);
        for (const auto& [child, frame] : out)
            if (groups.at(child).parent == group->first) inside.push_back(frame);
        if (inside.empty()) continue;
        const core::Rect b = bounds_of(inside);
        const float title = ui::text_width(measurer, group->second.title, group_title_size * scale) + 2.f * group_title_inset * scale;
        out[group->first] = {core::Point{b.origin.x - core::DX{pad}, b.origin.y - core::DY{pad + band}},
                             core::Size{core::Width{std::max(b.extent.w.raw() + 2.f * pad, title)}, core::Height{b.extent.h.raw() + 2.f * pad + band}}};
    }
    return out;
}

} // namespace

nodes::Emphasis own_emphasis(const nodes::Diagram& diagram, const nodes::LinkRecord& l) {
    using nodes::Emphasis, nodes::LinkRole;
    if (l.opt.emphasis != Emphasis::normal) return l.opt.emphasis;
    const auto role = diagram.link_roles().find(l.id);
    if (role == diagram.link_roles().end()) return Emphasis::normal;
    if (role->second == LinkRole::backward) return Emphasis::flagged;
    return role->second == LinkRole::implied ? Emphasis::muted : Emphasis::normal;
}

namespace {

// With a card selected, the links it does not touch are faint, and those it touches are not faint for being implied.
nodes::Emphasis shown_emphasis(const nodes::Diagram& diagram, const nodes::LinkRecord& l) {
    const auto selected = diagram.selected_card();
    const bool touches = selected && (l.from == *selected || l.to == *selected);
    if (selected && !touches) return nodes::Emphasis::muted;
    const auto own = own_emphasis(diagram, l);
    return touches && own != l.opt.emphasis && own == nodes::Emphasis::muted ? nodes::Emphasis::normal : own;
}

// The diagram's links where its cards lie in `rect_of`'s coordinates: what is drawn and what is hit.
std::vector<LinkRun> link_runs(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale) {
    const auto* measurer = parts.tree->theme().measurer;
    if (parts.diagram->sequence()) {
        auto out = message_runs(sequence_shape(parts, rect_of, scale, measurer), *parts.diagram);
        place_labels(out, {}, scale, measurer);
        return out;
    }
    std::map<nodes::NodeId, core::Rect> rects;
    for (const auto& [id, card] : parts.cards)
        if (const auto r = rect_of(card)) rects.emplace(id, *r);
    std::vector<nodes::LinkRecord> links;
    std::ranges::copy_if(nodes::DiagramBoard::links(*parts.diagram), std::back_inserter(links),
                         [](const nodes::LinkRecord& l) { return l.opt.style != nodes::LinkStyle::hidden; });
    for (auto& l : links) {
        const bool own = l.opt.emphasis == nodes::Emphasis::muted;
        l.opt.emphasis = shown_emphasis(*parts.diagram, l);
        // On a map of dependencies most links are faint: thin too, or their weights hide those that count.
        if (parts.diagram->dependencies() && !own && l.opt.emphasis == nodes::Emphasis::muted) l.weight = 1;
    }
    const auto axis_of = [&](const nodes::LinkRecord& l) {
        const auto direction = nodes::DiagramBoard::direction_between(*parts.diagram, l.from, l.to);
        return direction == nodes::TidyDirection::top_to_bottom ? nodes::WireAxis::vertical : nodes::WireAxis::horizontal;
    };
    auto out = link_ends(links, rects, group_frames(parts, rect_of, scale, measurer), *parts.diagram, axis_of, scale);
    for (const auto axis : {nodes::WireAxis::horizontal, nodes::WireAxis::vertical})
        std::ranges::move(loop_runs(links, rects, axis, axis_of, scale, measurer), std::back_inserter(out));
    std::vector<core::Rect> cards;
    std::ranges::copy(rects | std::views::values, std::back_inserter(cards));
    place_labels(out, cards, scale, measurer);
    return out;
}

constexpr float group_fill_alpha = 0.08f;     // the muted text colour over the board, under the cards
constexpr float group_border_alpha = 0.35f;
constexpr float group_radius = 8.f;

void draw_group_frames(render::DrawList& dl, const std::map<nodes::GroupId, core::Rect>& frames, float scale, const ui::Theme& t) {
    for (const auto& [id, frame] : frames) {
        dl.rounded_rect(frame, faded(t.text_muted, group_fill_alpha), group_radius * scale);
        dl.rounded_rect(frame, faded(t.text_muted, group_border_alpha), group_radius * scale, 1.f);
    }
}

// How many framed groups a group sits in: each lays one more faint fill under its title.
std::size_t framed_ancestors(const std::map<nodes::GroupId, nodes::GroupRecord>& groups,
                             const std::map<nodes::GroupId, core::Rect>& frames, nodes::GroupId id) {
    std::size_t depth = 0;
    for (auto parent = groups.at(id).parent; parent != 0 && frames.contains(parent); parent = groups.at(parent).parent) ++depth;
    return depth;
}

// Over the wires, on a patch of the frame's own look, so a wire crossing a title does not strike it through.
void draw_group_titles(render::DrawList& dl, const std::map<nodes::GroupId, nodes::GroupRecord>& groups,
                       const std::map<nodes::GroupId, core::Rect>& frames, float scale, const ui::Theme& t) {
    const float size = group_title_size * scale, inset = group_title_inset * scale;
    for (const auto& [id, frame] : frames) {
        const auto& title = groups.at(id).title;
        const core::Point at = frame.origin + core::Offset{core::DX{inset}, core::DY{(nodes::group_title_band * scale - size) / 2.f}};
        const core::Rect patch{core::Point{at.x - core::DX{inset / 2.f}, at.y},
                               core::Size{core::Width{ui::text_width(t.measurer, title, size) + inset}, core::Height{ui::line_height(t.measurer, size)}}};
        dl.rounded_rect(patch, t.node_board_bg, group_radius * scale / 2.f);
        for (std::size_t layer = 0; layer <= framed_ancestors(groups, frames, id); ++layer)
            dl.rounded_rect(patch, faded(t.text_muted, group_fill_alpha), group_radius * scale / 2.f);
        dl.text(title, at, size, t.text_muted);
    }
}

void draw_links(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale,
                const ui::Theme& t) {
    const auto frames = group_frames(parts, rect_of, scale, t.measurer);
    draw_group_frames(dl, frames, scale, t);
    const auto sequence = parts.diagram->sequence() ? sequence_shape(parts, rect_of, scale, t.measurer) : SequenceShape{};
    draw_sequence_back(dl, sequence, scale, t);
    const auto runs = link_runs(parts, rect_of, scale);
    const auto selected = nodes::DiagramBoard::selected_link(*parts.diagram);
    for (const bool faint : {true, false})   // what stands out goes over what does not
        for (const auto& run : runs)
            if ((run.opt.emphasis == nodes::Emphasis::muted) == faint) draw_link(dl, run, run.id == selected, scale, t);
    draw_group_titles(dl, nodes::DiagramBoard::groups(*parts.diagram), frames, scale, t);
    for (const auto& run : runs)
        if (!run.opt.label.empty()) draw_label(dl, run, scale, t, label_text_color(run.opt.emphasis, t));
    draw_sequence_front(dl, sequence, scale, t);
}

} // namespace

std::vector<core::Rect> group_frame_rects(const NodeBoardParts& parts, const std::map<nodes::NodeId, core::Rect>& card_rects) {
    if (!parts.diagram) return {};
    std::map<ui::WidgetId, core::Rect> by_widget;
    for (const auto& [id, card] : parts.cards)
        if (const auto r = card_rects.find(id); r != card_rects.end()) by_widget.emplace(card, r->second);
    const auto rect_of = [&](ui::WidgetId w) -> std::optional<core::Rect> {
        const auto it = by_widget.find(w);
        return it == by_widget.end() ? std::nullopt : std::optional{it->second};
    };
    std::vector<core::Rect> out;
    for (const auto& [id, frame] : group_frames(parts, rect_of, 1.f, parts.tree->theme().measurer)) out.push_back(frame);
    if (parts.diagram->sequence())
        std::ranges::copy(sequence_rects(sequence_shape(parts, rect_of, 1.f, parts.tree->theme().measurer)), std::back_inserter(out));
    for (const auto& run : link_runs(parts, rect_of, 1.f)) {   // a loop's lane and its label lie outside the cards
        std::ranges::transform(run.path, std::back_inserter(out), [](core::Point p) { return core::Rect{p, {}}; });
        if (!run.opt.label.empty()) out.push_back(run.pill);
    }
    return out;
}

namespace {

float distance_to_path(const std::vector<core::Point>& path, core::Point p) {
    float best = std::numeric_limits<float>::max();
    for (std::size_t i = 1; i < path.size(); ++i)
        best = std::min(best, nodes::wire_detail::distance_to_segment(p, path[i - 1], path[i]));
    return best;
}

} // namespace

// A press on a label's pill picks its link; else the link whose wire is nearest, within reach.
std::optional<nodes::LinkId> link_at(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, core::Point p) {
    const float scale = parts.graph->view().zoom;
    const auto runs = link_runs(parts, rect_of, scale);
    for (const auto& run : runs)
        if (!run.opt.label.empty() && run.pill.contains(p)) return run.id;
    std::optional<nodes::LinkId> best;
    float nearest = link_reach;
    for (const auto& run : runs)
        if (const float d = distance_to_path(run.path, p); d <= nearest) {
            nearest = d;
            best = run.id;
        }
    return best;
}

void draw_wires(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale,
                const ui::Theme& t) {
    if (parts.diagram) return draw_links(dl, parts, rect_of, scale, t);
    const Probe* probe = shown_probe(parts);
    const nodes::Graph& graph = *parts.graph;
    for (const auto id : graph.edges()) {
        const auto* e = graph.edge(id);
        const auto* port = graph.port(e->from);
        if (!port) continue;
        const auto from = wire_end(parts, port, rect_of);
        const auto to = wire_end(parts, graph.port(e->to), rect_of);
        if (!from || !to) continue;
        const Color color = port_color(t, *port);
        const auto curve = nodes::polyline(nodes::wire_curve(*from, *to, nodes::WireAxis::horizontal, nodes::min_reach * scale));
        if (parts.selected.wire == id || (probe && probe->edge == id))
            dl.polyline(curve, faded(color, wire_under_alpha), zoomed(wire_under, scale, 1.f));
        dl.polyline(curve, color, zoomed(wire_width(*port), scale, 1.f));
    }
}

namespace {

constexpr float probe_text_size = 11.f;
constexpr float probe_pad_x = 8.f, probe_pad_y = 3.f;
constexpr float probe_radius = 10.f;
constexpr float probe_gap = 12.f;   // from the pointer, to the right and up

// `at` moved to keep a box of `box` inside one of `board`'s size.
core::Point kept_inside(core::Point at, core::Size box, core::Size board) {
    const auto keep = [](float v, float room) { return std::clamp(v, 0.f, std::max(room, 0.f)); };
    return {core::X{keep(at.x.raw(), board.w.raw() - box.w.raw())},
            core::Y{keep(at.y.raw(), board.h.raw() - box.h.raw())}};
}

} // namespace

// The probe's bubble, at natural size whatever the zoom: the value in the wire's colour-ringed box.
void draw_probe(render::DrawList& dl, const NodeBoardParts& parts, const ui::Theme& t) {
    const Probe* probe = shown_probe(parts);
    const auto board = parts.tree->laid_out_at(parts.board_id);
    if (!probe || !board) return;
    const nodes::Port* port = parts.graph->port(parts.graph->edge(probe->edge)->from);
    if (!port) return;
    const std::string text = nodes::format_value(port->type(), port->value());
    const render::FontStyle mono{render::FontRole::Mono};
    const core::Size box{core::Width{ui::text_width(t.measurer, text, probe_text_size, mono) + 2.f * probe_pad_x},
                         core::Height{ui::line_height(t.measurer, probe_text_size, mono) + 2.f * probe_pad_y}};
    const core::Point pointer = core::Point{} + probe->at;
    const core::Point origin = kept_inside(pointer + core::Offset{core::DX{probe_gap}, core::DY{-probe_gap - box.h.raw()}},
                                           box, board->extent);
    const core::Rect rect{origin, box};
    dl.rounded_rect(rect, t.node_probe_bg, probe_radius);
    dl.rounded_rect(rect, port_color(t, *port), probe_radius, 1.f);
    dl.text(text, origin + core::Offset{core::DX{probe_pad_x}, core::DY{probe_pad_y}}, probe_text_size,
            t.node_probe_text, 0.f, render::TextAnchor::TopLeft, mono);
}

void draw_guides(render::DrawList& dl, const NodeBoardParts& parts, const ui::Theme& t) {
    const auto& view = parts.graph->view();
    for (const auto& g : parts.guides)
        dl.line(nodes::board_point(view, g.from), nodes::board_point(view, g.to), faded(t.accent, guide_alpha), 1.f);
}

namespace {

// A port's dot: a rounded square in its type's colour, ringed in the board's so it reads where it
// sits on a card's edge.
void draw_dot(render::DrawList& dl, core::Point at, float side, float ring, Color color, const ui::Theme& t) {
    const float corner = std::max(side / 4.f, 1.f);
    dl.rounded_rect(square_at(at, side + 2.f * ring), t.node_board_bg, corner + ring);
    dl.rounded_rect(square_at(at, side), color, corner);
}
} // namespace

void draw_dots(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale,
               const ui::Theme& t) {
    const float side = zoomed(dot_side, scale, dot_side_floor);
    const float ring = zoomed(dot_ring, scale, 1.f);
    const CardStack cards{parts, rect_of};
    for (const auto& [port, place] : parts.ports)
        if (const auto at = wire_end(parts, port, rect_of); at && !cards.cover(place.ref.node, *at))
            draw_dot(dl, *at, side, ring, faded(port_color(t, *port), port_alpha(parts, place.ref)), t);
}

// The corner arc from `from` to `to` degrees, about `centre`, as a run of points.
std::vector<core::Point> arc(core::Point centre, float radius, float from, float to) {
    constexpr int steps = 6;
    std::vector<core::Point> out;
    for (int i = 0; i <= steps; ++i) {
        const float a = (from + (to - from) * static_cast<float>(i) / steps) * std::numbers::pi_v<float> / 180.f;
        out.push_back({core::X{centre.x.raw() + radius * std::cos(a)}, core::Y{centre.y.raw() + radius * std::sin(a)}});
    }
    return out;
}

// `r` with its top corners rounded and its bottom ones square, as one convex shape in triangle-strip
// order (outer ends inwards), so a translucent fill covers every pixel once.
std::vector<core::Point> top_rounded_strip(core::Rect r, float radius) {
    const float x0 = r.origin.x.raw(), y0 = r.origin.y.raw();
    const float x1 = x0 + r.extent.w.raw(), y1 = y0 + r.extent.h.raw();
    auto loop = arc({core::X{x0 + radius}, core::Y{y0 + radius}}, radius, 180.f, 270.f);
    std::ranges::copy(arc({core::X{x1 - radius}, core::Y{y0 + radius}}, radius, 270.f, 360.f), std::back_inserter(loop));
    loop.push_back({core::X{x1}, core::Y{y1}});
    loop.push_back({core::X{x0}, core::Y{y1}});
    std::vector<core::Point> strip;
    for (std::size_t lo = 0, hi = loop.size() - 1; lo <= hi && hi < loop.size(); ++lo, --hi) {
        strip.push_back(loop[lo]);
        if (lo != hi) strip.push_back(loop[hi]);
    }
    return strip;
}

// A flagged card's header (the whole of a shape without one) tinted with the error colour, a muted card veiled with the board's own
// colour (what a card at muted_alpha shows over the board). Drawn over the cards.
void mark_emphasised_cards(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of,
                           float scale, const ui::Theme& t) {
    if (!parts.diagram) return;
    const float radius = ui::node_card_radius * scale;
    for (const auto& [id, card] : parts.cards) {
        const auto options = parts.diagram->card(id);
        const auto emphasis = options.emphasis;
        const auto shape = options.shape;
        const auto r = rect_of(card);
        if (!r) continue;
        if (emphasis == nodes::Emphasis::muted) ui::fill_node_shape(dl, shape, *r, faded(t.node_board_bg, 1.f - muted_alpha), scale);
        if (shape != ui::NodeShape::card) {   // one surface, no header band: the whole of it is tinted
            if (emphasis == nodes::Emphasis::flagged)
                ui::fill_node_shape(dl, shape, *r, faded(t.error, flagged_tint_alpha), scale);
            continue;
        }
        const auto header = parts.headers.find(id);
        const auto h = header == parts.headers.end() ? std::nullopt : rect_of(header->second);
        if (emphasis != nodes::Emphasis::flagged || !h) continue;
        if (options.title_only()) dl.rounded_rect(*h, faded(t.error, flagged_tint_alpha), radius);
        else dl.filled_polygon(top_rounded_strip(*h, radius), faded(t.error, flagged_tint_alpha));
    }
}

namespace {

// `r` grown by `by` on every side: the selected card's ring sits outside its border.
core::Rect grown(core::Rect r, float by) {
    return {core::Point{core::X{r.origin.x.raw() - by}, core::Y{r.origin.y.raw() - by}},
            core::Size{core::Width{r.extent.w.raw() + 2.f * by}, core::Height{r.extent.h.raw() + 2.f * by}}};
}
} // namespace

void outline_selected_node(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of,
                           float scale, const ui::Theme& t) {
    const auto card = parts.selected.node ? parts.cards.find(*parts.selected.node) : parts.cards.end();
    if (card == parts.cards.end()) return;
    const auto r = rect_of(card->second);
    if (!r) return;
    const float ring = zoomed(selected_ring, scale, 1.f);
    const auto shape = parts.graph->options(card->first).shape;
    if (shape == ui::NodeShape::card) {
        const float radius = ui::node_card_radius * scale;
        dl.rounded_rect(grown(*r, ring), t.node_glow, radius + ring, ring);
        dl.rounded_rect(*r, t.node_border_selected, radius, ring);
        return;
    }
    ui::outline_node_shape(dl, shape, grown(*r, ring), t.node_glow, ring, scale);
    ui::outline_node_shape(dl, shape, *r, t.node_border_selected, ring, scale);
}

// A wire being drawn: from the fixed end's port to the pointer (window coordinates), in the
// dragged port's own colour.
void draw_trail(render::DrawList& dl, const NodeBoardParts& parts, nodes::PortRef from, core::Point pointer,
                const ui::Theme& t) {
    const nodes::Port* port = parts.graph->port(from);
    if (!port) return;
    const auto end = wire_end(parts, port, board_coords::window_rects(parts));
    if (!end) return;
    const float scale = parts.graph->view().zoom;
    const bool leaves = port->dir() == nodes::Dir::Out;
    const auto curve = nodes::wire_curve(leaves ? *end : pointer, leaves ? pointer : *end, nodes::WireAxis::horizontal,
                                         nodes::min_reach * scale);
    dl.polyline(nodes::polyline(curve), port_color(t, *port),
                zoomed(wire_width(*port), scale, 1.f));
}

} // namespace prism::app::node_board_detail
