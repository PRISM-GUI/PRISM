#include <prism/nodes/back_route.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <ranges>

namespace prism::nodes {

namespace {

// Everything below works left to right with the lanes under the cards; Frame turns the other
// cases (top to bottom, lanes on the other side) into that one and back.
struct Box { float x0, x1, y0, y1; };

struct Frame {
    bool flip, mirror;
    core::Point out(float x, float y) const {
        if (mirror) y = -y;
        return flip ? core::Point{core::X{y}, core::Y{x}} : core::Point{core::X{x}, core::Y{y}};
    }
    Box in(const core::Rect& r) const {
        const float x = r.origin.x.raw(), y = r.origin.y.raw(), w = r.extent.w.raw(), h = r.extent.h.raw();
        Box b = flip ? Box{y, y + h, x, x + w} : Box{x, x + w, y, y + h};
        if (mirror) b = {b.x0, b.x1, -b.y1, -b.y0};
        return b;
    }
};

bool overlap(float a0, float a1, float b0, float b1) { return a0 < b1 && b0 < a1; }

// Whether another card lies under card `i`, between it and the lanes.
bool walled(const std::vector<Box>& cards, std::size_t i) {
    const Box& c = cards[i];
    return std::ranges::any_of(cards, [&](const Box& b) { return &b != &c && b.y0 >= c.y0 && b.y1 > c.y1 && overlap(b.x0, b.x1, c.x0, c.x1); });
}

struct Pt { float x, y; };

// `line` with its corners rounded, by at most `radius`.
std::vector<core::Point> rounded(const std::vector<Pt>& line, float radius, const Frame& frame) {
    constexpr int steps = 5;
    std::vector<core::Point> out{frame.out(line.front().x, line.front().y)};
    for (std::size_t i = 1; i + 1 < line.size(); ++i) {
        const Pt a = line[i - 1], c = line[i], b = line[i + 1];
        const float la = std::hypot(a.x - c.x, a.y - c.y), lb = std::hypot(b.x - c.x, b.y - c.y);
        const float r = std::min({radius, la / 2.f, lb / 2.f});
        if (r <= 0.f) continue;
        const Pt p{c.x + (a.x - c.x) * r / la, c.y + (a.y - c.y) * r / la}, q{c.x + (b.x - c.x) * r / lb, c.y + (b.y - c.y) * r / lb};
        for (int k = 0; k <= steps; ++k) {
            const float t = static_cast<float>(k) / steps, u = 1.f - t;
            out.push_back(frame.out(u * u * p.x + 2.f * u * t * c.x + t * t * q.x, u * u * p.y + 2.f * u * t * c.y + t * t * q.y));
        }
    }
    out.push_back(frame.out(line.back().x, line.back().y));
    return out;
}

float length(const std::vector<Box>& cards, const BackLink& l) { return cards[l.from].x1 - cards[l.to].x0; }

// Where link `i` meets the side of its source (or target), from its left to its right: the sources
// first, the longest link last; then the targets, the longest first. Their lanes then do not cross. A
// card's link to itself counts as the longest, so its two ends are neighbours in the middle.
float side_x(const std::vector<Box>& cards, std::span<const BackLink> links, const std::vector<std::size_t>& mine, std::size_t i, bool source) {
    const std::size_t card = source ? links[i].from : links[i].to;
    std::size_t before = 0, all = 0;
    const auto reach = [&](std::size_t j) { return links[j].from == links[j].to ? INFINITY : length(cards, links[j]); };
    const float own = reach(i);
    for (const std::size_t j : mine) {
        const float other = reach(j);
        if (links[j].from == card) {
            ++all;
            if (!source || other < own || (other == own && j < i)) ++before;
        }
        if (links[j].to == card) {
            ++all;
            if (!source && (other > own || (other == own && j > i))) ++before;
        }
    }
    const Box& c = cards[card];
    return c.x0 + (c.x1 - c.x0) * static_cast<float>(before + 1) / static_cast<float>(all + 1);
}

struct Lane { float x0, x1, end; };   // `end`: past its label

// The routes of the links whose lanes are on one side, `mine`, written to `out`.
void route_side(std::span<const BackLink> links, std::span<const core::Rect> rects, std::vector<std::size_t> mine,
                const Frame& frame, float gap, std::vector<BackRoute>& out) {
    std::vector<Box> cards;
    for (const auto& r : rects) cards.push_back(frame.in(r));
    std::ranges::stable_sort(mine, {}, [&](std::size_t i) { return length(cards, links[i]); });
    std::vector<Lane> lanes;
    for (const std::size_t i : mine) {
        const Box &from = cards[links[i].from], &to = cards[links[i].to];
        const bool from_walled = walled(cards, links[i].from), to_walled = walled(cards, links[i].to);
        const float right = from_walled ? from.x1 + gap : side_x(cards, links, mine, i, true);
        const float left = to_walled ? to.x0 - gap : side_x(cards, links, mine, i, false);
        const float x0 = std::min({left, right, to.x0}), x1 = std::max({left, right, from.x1});
        float y = std::max(from.y1, to.y1) + gap;
        for (const auto& c : cards)
            if (overlap(c.x0, c.x1, x0, x1)) y = std::max(y, c.y1 + gap);
        for (const auto& l : lanes)
            if (overlap(l.x0, l.x1, x0 - gap / 2.f, x1 + gap / 2.f)) y = std::max(y, l.end + gap);
        lanes.push_back({x0, x1, y + links[i].label});
        constexpr float towards_lane = 0.75f;   // where a walled card's end is left or entered: off the forward links' middle
        std::vector<Pt> line;
        if (from_walled) {
            const float at = from.y0 + (from.y1 - from.y0) * towards_lane;
            line = {{from.x1, at}, {right, at}};
        } else {
            line = {{right, from.y1}};
        }
        line.push_back({right, y});
        line.push_back({left, y});
        if (to_walled) {
            const float at = to.y0 + (to.y1 - to.y0) * towards_lane;
            line.push_back({left, at});
            line.push_back({to.x0, at});
        } else {
            line.push_back({left, to.y1});
        }
        out[i] = {rounded(line, gap / 2.f, frame), frame.out((left + right) / 2.f, y), frame.mirror};
    }
}

} // namespace

bool goes_back(const core::Rect& from, const core::Rect& to, WireAxis axis) {
    const Frame frame{axis == WireAxis::vertical, false};
    return frame.in(to).x0 <= frame.in(from).x1;
}

std::vector<BackRoute> back_routes(std::span<const BackLink> links, std::span<const core::Rect> cards, WireAxis axis, float gap) {
    const bool flip = axis == WireAxis::vertical;
    std::vector<Box> under, over;
    for (const auto& r : cards) {
        under.push_back(Frame{flip, false}.in(r));
        over.push_back(Frame{flip, true}.in(r));
    }
    const auto walls = [&](const std::vector<Box>& boxes, const BackLink& l) { return int(walled(boxes, l.from)) + int(walled(boxes, l.to)); };
    std::vector<std::size_t> below, above;
    for (std::size_t i = 0; i < links.size(); ++i) (walls(over, links[i]) < walls(under, links[i]) ? above : below).push_back(i);
    std::vector<BackRoute> out(links.size());
    route_side(links, cards, below, Frame{flip, false}, gap, out);
    route_side(links, cards, above, Frame{flip, true}, gap, out);
    return out;
}

} // namespace prism::nodes
