#include <prism/nodes/wire_route.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

namespace prism::nodes {

namespace {

using Path = std::vector<core::Point>;

struct Box { float x0, x1, y0, y1; };   // a card grown by the margin

core::Point at(float x, float y) { return {core::X{x}, core::Y{y}}; }
core::Point flipped(core::Point p) { return at(p.y.raw(), p.x.raw()); }

Box box_of(core::Rect r, float margin, bool flip) {
    const float x = r.origin.x.raw(), y = r.origin.y.raw(), w = r.extent.w.raw(), h = r.extent.h.raw();
    const Box b{x - margin, x + w + margin, y - margin, y + h + margin};
    return flip ? Box{b.y0, b.y1, b.x0, b.x1} : b;
}

// https://en.wikipedia.org/wiki/Liang%E2%80%93Barsky_algorithm; touching an edge is not a hit.
bool segment_hits(core::Point a, core::Point b, const Box& r) {
    const float dx = b.x.raw() - a.x.raw(), dy = b.y.raw() - a.y.raw();
    float t0 = 0.f, t1 = 1.f;
    const float p[] = {-dx, dx, -dy, dy};
    const float q[] = {a.x.raw() - r.x0, r.x1 - a.x.raw(), a.y.raw() - r.y0, r.y1 - a.y.raw()};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.f) {
            if (q[i] <= 0.f) return false;
            continue;
        }
        const float t = q[i] / p[i];
        if (p[i] < 0.f) t0 = std::max(t0, t);
        else t1 = std::min(t1, t);
    }
    if (t0 >= t1) return false;
    const float tm = (t0 + t1) / 2.f;
    const float mx = a.x.raw() + tm * dx, my = a.y.raw() + tm * dy;
    return mx > r.x0 && mx < r.x1 && my > r.y0 && my < r.y1;
}

bool path_hits(const Path& path, const Box& r) {
    for (std::size_t i = 1; i < path.size(); ++i)
        if (segment_hits(path[i - 1], path[i], r)) return true;
    return false;
}

// The y where `path` crosses `x`: its first point's y before its start, its last point's past its end.
float y_at(const Path& path, float x) {
    if (x <= path.front().x.raw()) return path.front().y.raw();
    for (std::size_t i = 1; i < path.size(); ++i) {
        const float x0 = path[i - 1].x.raw(), x1 = path[i].x.raw();
        if ((x0 <= x && x <= x1) || (x1 <= x && x <= x0)) {
            const float f = x1 == x0 ? 0.f : (x - x0) / (x1 - x0);
            return path[i - 1].y.raw() + f * (path[i].y.raw() - path[i - 1].y.raw());
        }
    }
    return path.back().y.raw();
}

struct Column { float x0, x1; std::vector<Box> members; };

// `first` and every box overlapping its x span, the span widening until no other box joins it.
Column column_of(const Box& first, const std::vector<Box>& boxes) {
    Column c{first.x0, first.x1, {}};
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& b : boxes)
            if (b.x0 < c.x1 && b.x1 > c.x0 && (b.x0 < c.x0 || b.x1 > c.x1)) {
                c.x0 = std::min(c.x0, b.x0);
                c.x1 = std::max(c.x1, b.x1);
                grew = true;
            }
    }
    std::ranges::copy_if(boxes, std::back_inserter(c.members), [&](const Box& b) { return b.x0 < c.x1 && b.x1 > c.x0; });
    return c;
}

// The free y nearest `want`: inside no member and no taken lane across the column. Their edges
// are the candidates, `want` too.
float lane(const Column& c, const std::vector<Box>& taken, float want) {
    std::vector<Box> blocked = c.members;
    std::ranges::copy_if(taken, std::back_inserter(blocked), [&](const Box& b) { return b.x0 < c.x1 && b.x1 > c.x0; });
    const auto free = [&](float y) {
        return std::ranges::none_of(blocked, [&](const Box& b) { return y > b.y0 && y < b.y1; });
    };
    float best = want, distance = free(want) ? 0.f : INFINITY;
    for (const auto& b : blocked)
        for (const float y : {b.y0, b.y1})
            if (free(y) && std::abs(y - want) < distance) {
                best = y;
                distance = std::abs(y - want);
            }
    return best;
}

// The first box `path` runs into (smallest near edge), among those between `from` and `to`.
std::optional<Box> first_hit(const Path& path, const std::vector<Box>& boxes, float from, float to) {
    std::optional<Box> first;
    for (const auto& b : boxes)
        if (b.x1 > from && b.x0 < to && path_hits(path, b) && (!first || b.x0 < first->x0)) first = b;
    return first;
}

void append(Path& out, const Path& leg) { out.insert(out.end(), leg.begin() + 1, leg.end()); }

// A curve leaving `a` and entering `b` level, reaching half the way across: unlike wire_curve, no
// minimum reach, so a short leg into a lane does not overshoot and fold back.
Path leg(core::Point a, core::Point b) {
    const float reach = std::abs(b.x.raw() - a.x.raw()) / 2.f;
    return polyline(WireCurve{a, at(a.x.raw() + reach, a.y.raw()), at(b.x.raw() - reach, b.y.raw()), b});
}

struct FlatRoute { Path path; std::vector<Box> lanes; };   // lanes: zero-thick, y0 == y1

struct Passage { Column column; float y; };   // a column of cards and the lane past it

// The next column in the way of `ahead`, a path from `here`. The curve into its lane may cut a card
// before it, which the plain way missed: that card's column then comes first.
std::optional<Passage> next_passage(core::Point here, const Path& ahead, float end, const std::vector<Box>& boxes, const std::vector<Box>& taken) {
    std::optional<Passage> out;
    Path way = ahead;
    for (auto hit = first_hit(way, boxes, here.x.raw(), end); hit; hit = first_hit(way, boxes, here.x.raw(), out->column.x0)) {
        const Column c = column_of(*hit, boxes);
        const float y = lane(c, taken, y_at(way, (c.x0 + c.x1) / 2.f));
        out = Passage{c, y};
        way = leg(here, at(std::max(c.x0, here.x.raw()), y));
    }
    return out;
}

// simplify: columns are passed one by one, each by its nearest lane, so a route can zigzag where one
// lane further out would clear them all. Upgrade path: a visibility graph of the column gaps.
FlatRoute route_left_to_right(core::Point from, core::Point to, const std::vector<Box>& boxes,
                              const std::vector<Box>& taken) {
    FlatRoute out{{from}, {}};
    core::Point here = from;
    for (std::size_t guard = 0; guard <= boxes.size() && here.x.raw() < to.x.raw(); ++guard) {
        const Path ahead = leg(here, to);
        const auto passage = next_passage(here, ahead, to.x.raw(), boxes, taken);
        if (!passage) break;
        const auto& [c, y] = *passage;
        append(out.path, leg(here, at(std::max(c.x0, here.x.raw()), y)));
        here = at(std::min(c.x1, to.x.raw()), y);
        out.path.push_back(here);
        out.lanes.push_back({c.x0, c.x1, y, y});
    }
    append(out.path, leg(here, to));
    return out;
}

core::Rect rect_of(const Box& b, bool flip) {
    const Box f = flip ? Box{b.y0, b.y1, b.x0, b.x1} : b;
    return {at(f.x0, f.y0), core::Size{core::Width{f.x1 - f.x0}, core::Height{f.y1 - f.y0}}};
}

} // namespace

Route routed_wire(core::Point from, core::Point to, WireAxis axis, std::span<const core::Rect> obstacles,
                  float margin, std::span<const core::Rect> taken, float shortest) {
    const bool flip = axis == WireAxis::vertical;
    const core::Point a = flip ? flipped(from) : from, b = flip ? flipped(to) : to;
    const Path plain = polyline(wire_curve(from, to, axis, shortest));
    if (b.x.raw() <= a.x.raw()) return {plain, {}};
    std::vector<Box> boxes;
    for (const auto& r : obstacles) boxes.push_back(box_of(r, margin, flip));
    const Path flat_plain = polyline(wire_curve(a, b, WireAxis::horizontal, shortest));
    if (!first_hit(flat_plain, boxes, a.x.raw(), b.x.raw())) return {plain, {}};
    std::vector<Box> lanes_before;
    for (const auto& r : taken) lanes_before.push_back(box_of(r, margin / 2.f, flip));
    FlatRoute route = route_left_to_right(a, b, boxes, lanes_before);
    if (flip) std::ranges::transform(route.path, route.path.begin(), flipped);
    Route out{std::move(route.path), {}};
    for (const auto& l : route.lanes) out.lanes.push_back(rect_of(l, flip));
    return out;
}

} // namespace prism::nodes
