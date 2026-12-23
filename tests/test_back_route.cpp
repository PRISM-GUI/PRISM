// The lanes of a diagram's backward links and self links (nodes::back_routes).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/nodes/back_route.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace prism::core;
using namespace prism::nodes;

namespace {

Rect card(float x, float y, float w = 100.f, float h = 30.f) { return {{X{x}, Y{y}}, {Width{w}, Height{h}}}; }
Rect turned(const Rect& r) { return card(r.origin.y.raw(), r.origin.x.raw(), r.extent.h.raw(), r.extent.w.raw()); }

bool inside(Point p, const Rect& r) {
    constexpr float in = 0.5f;
    return p.x.raw() > r.origin.x.raw() + in && p.x.raw() < r.origin.x.raw() + r.extent.w.raw() - in &&
           p.y.raw() > r.origin.y.raw() + in && p.y.raw() < r.origin.y.raw() + r.extent.h.raw() - in;
}

std::vector<Point> samples(const std::vector<Point>& path) {
    std::vector<Point> out;
    for (std::size_t i = 1; i < path.size(); ++i)
        for (int k = 0; k <= 50; ++k) {
            const float t = k / 50.f;
            out.push_back({X{path[i - 1].x.raw() * (1 - t) + path[i].x.raw() * t}, Y{path[i - 1].y.raw() * (1 - t) + path[i].y.raw() * t}});
        }
    return out;
}

bool clear_of(const BackRoute& route, const std::vector<Rect>& cards) {
    return std::ranges::none_of(samples(route.path), [&](Point p) { return std::ranges::any_of(cards, [&](const Rect& r) { return inside(p, r); }); });
}

// Whether two paths meet: samples of one within a hair of the other's.
bool meet(const BackRoute& a, const BackRoute& b) {
    const auto other = samples(b.path);
    return std::ranges::any_of(samples(a.path), [&](Point p) {
        return std::ranges::any_of(other, [&](Point q) { return std::hypot(p.x.raw() - q.x.raw(), p.y.raw() - q.y.raw()) < 1.f; });
    });
}

const std::vector<Rect> row{card(0, 0), card(180, 0), card(360, -20, 100, 70), card(540, 0)};

} // namespace

TEST_CASE("a link goes back when its target does not start after its source") {
    CHECK(!goes_back(row[0], row[1], WireAxis::horizontal));
    CHECK(goes_back(row[1], row[0], WireAxis::horizontal));
    CHECK(goes_back(row[0], row[0], WireAxis::horizontal));
    CHECK(goes_back(card(0, 0), card(0, 200), WireAxis::horizontal));
    CHECK(!goes_back(card(0, 0), card(0, 200), WireAxis::vertical));
}

TEST_CASE("a loop runs under the cards between its ends, from side to side") {
    const std::vector<BackLink> links{{3, 0, 0.f}};
    const auto route = back_routes(links, row, WireAxis::horizontal, 16.f).front();
    CHECK(route.path.front().y.raw() == 30.f);
    CHECK(route.path.back().y.raw() == 30.f);
    CHECK(route.path.back().x.raw() == doctest::Approx(50.f));
    CHECK(route.middle.y.raw() == doctest::Approx(50.f + 16.f));   // under the tallest card
    CHECK(!route.before);
    CHECK(clear_of(route, row));
}

TEST_CASE("loops within loops, and a card linked to itself, do not meet") {
    const std::vector<BackLink> links{{3, 0, 0.f}, {1, 0, 20.f}, {3, 2, 0.f}, {1, 1, 0.f}, {2, 0, 0.f}, {3, 3, 0.f}};
    for (const auto axis : {WireAxis::horizontal, WireAxis::vertical}) {
        auto cards = row;
        if (axis == WireAxis::vertical) std::ranges::transform(cards, cards.begin(), turned);
        const auto routes = back_routes(links, cards, axis, 16.f);
        for (std::size_t i = 0; i < routes.size(); ++i) {
            CAPTURE(i);
            CHECK(clear_of(routes[i], cards));
            for (std::size_t j = 0; j < i; ++j) {
                CAPTURE(j);
                CHECK(!meet(routes[i], routes[j]));
            }
        }
    }
}

TEST_CASE("a card with another under it is left on its free side, or through the gap after it") {
    const std::vector<Rect> cards{card(0, 0), card(180, 0), card(180, 60), card(180, 120)};
    const std::vector<BackLink> links{{1, 0, 0.f}, {2, 0, 0.f}, {3, 0, 0.f}};
    const auto routes = back_routes(links, cards, WireAxis::horizontal, 16.f);
    CHECK(routes[0].before);
    CHECK(routes[0].middle.y.raw() < 0.f);
    CHECK(!routes[2].before);
    CHECK(routes[1].path.front().x.raw() == 280.f);
    for (const auto& r : routes) CHECK(clear_of(r, cards));
}

TEST_CASE("a lane leaves room for the label of the one inside it") {
    const std::vector<BackLink> links{{1, 0, 40.f}, {2, 0, 0.f}};
    const auto routes = back_routes(links, std::vector<Rect>{card(0, 0), card(180, 0), card(360, 0)}, WireAxis::horizontal, 16.f);
    CHECK(routes[1].middle.y.raw() - routes[0].middle.y.raw() >= 40.f + 16.f);
}
