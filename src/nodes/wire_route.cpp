#include <prism/nodes/wire_route.hpp>

#include <algorithm>
#include <cmath>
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

// The y where `path` crosses `x` (its last point's y past its end).
float y_at(const Path& path, float x) {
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

// The free y nearest `want`: inside no member. Members' edges are the candidates, `want` too.
float lane(const Column& c, float want) {
    const auto free = [&](float y) {
        return std::ranges::none_of(c.members, [&](const Box& b) { return y > b.y0 && y < b.y1; });
    };
    float best = want, distance = free(want) ? 0.f : INFINITY;
    for (const auto& b : c.members)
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

// simplify: a curve into a lane is not checked again, so it can still clip a card of an earlier
// column, and links through one gap share its lane. Upgrade path: route over a visibility graph of
// the column gaps, and offset each link's lane by its rank among the links using that gap.
Path route_left_to_right(core::Point from, core::Point to, const std::vector<Box>& boxes) {
    Path out{from};
    core::Point here = from;
    for (std::size_t guard = 0; guard <= boxes.size(); ++guard) {
        const Path plain = polyline(wire_curve(here, to));
        const auto first = first_hit(plain, boxes, here.x.raw(), to.x.raw());
        if (!first) break;
        const Column c = column_of(*first, boxes);
        const float y = lane(c, y_at(plain, (c.x0 + c.x1) / 2.f));
        append(out, polyline(wire_curve(here, at(std::max(c.x0, here.x.raw()), y))));
        here = at(std::min(c.x1, to.x.raw()), y);
        out.push_back(here);
    }
    append(out, polyline(wire_curve(here, to)));
    return out;
}

} // namespace

std::vector<core::Point> routed_wire(core::Point from, core::Point to, WireAxis axis,
                                     std::span<const core::Rect> obstacles, float margin) {
    const bool flip = axis == WireAxis::vertical;
    const core::Point a = flip ? flipped(from) : from, b = flip ? flipped(to) : to;
    const Path plain = polyline(wire_curve(from, to, axis));
    if (b.x.raw() <= a.x.raw()) return plain;
    std::vector<Box> boxes;
    for (const auto& r : obstacles) boxes.push_back(box_of(r, margin, flip));
    const Path flat_plain = polyline(wire_curve(a, b));
    if (!first_hit(flat_plain, boxes, a.x.raw(), b.x.raw())) return plain;
    Path route = route_left_to_right(a, b, boxes);
    if (flip) std::ranges::transform(route, route.begin(), flipped);
    return route;
}

} // namespace prism::nodes
