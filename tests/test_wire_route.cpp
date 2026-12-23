// nodes::routed_wire: a link's path that goes round the cards in its way.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/nodes/wire_route.hpp>

#include <vector>

using namespace prism::nodes;
using namespace prism::core;

namespace {

Point pt(float x, float y) { return Point{X{x}, Y{y}}; }
Rect box(float x, float y, float w, float h) { return Rect{pt(x, y), Size{Width{w}, Height{h}}}; }

Rect grown(Rect r, float by) { return box(r.origin.x.raw() - by, r.origin.y.raw() - by, r.extent.w.raw() + 2 * by, r.extent.h.raw() + 2 * by); }

bool strictly_inside(Rect r, Point p) {
    return p.x.raw() > r.origin.x.raw() && p.x.raw() < r.origin.x.raw() + r.extent.w.raw()
        && p.y.raw() > r.origin.y.raw() && p.y.raw() < r.origin.y.raw() + r.extent.h.raw();
}

// Any point of the route, its segments sampled finely, strictly inside `r`.
bool crosses(const std::vector<Point>& route, Rect r) {
    for (std::size_t i = 1; i < route.size(); ++i)
        for (int k = 0; k <= 64; ++k) {
            const float t = static_cast<float>(k) / 64.f;
            const Point p = pt(route[i - 1].x.raw() + t * (route[i].x.raw() - route[i - 1].x.raw()),
                               route[i - 1].y.raw() + t * (route[i].y.raw() - route[i - 1].y.raw()));
            if (strictly_inside(r, p)) return true;
        }
    return false;
}

constexpr float margin = 10.f;

} // namespace

TEST_CASE("with nothing in the way the route is the plain curve") {
    const std::vector<Rect> off_path{box(200, 300, 100, 50)};
    CHECK(routed_wire(pt(0, 50), pt(500, 60), WireAxis::horizontal, off_path, margin).path
          == polyline(wire_curve(pt(0, 50), pt(500, 60))));
}

TEST_CASE("a card on the straight path is gone round, clear by the margin, and the ends stay put") {
    const Rect middle = box(200, 20, 100, 60);
    const std::vector<Rect> cards{middle};
    const auto route = routed_wire(pt(0, 50), pt(500, 50), WireAxis::horizontal, cards, margin).path;
    CHECK(route.front() == pt(0, 50));
    CHECK(route.back() == pt(500, 50));
    CHECK_FALSE(crosses(route, grown(middle, margin - 0.5f)));
}

TEST_CASE("two stacked cards with a wide gap: the route passes between them") {
    const Rect upper = box(200, 0, 100, 40), lower = box(200, 100, 100, 40);
    const std::vector<Rect> cards{upper, lower};
    const auto route = routed_wire(pt(0, 30), pt(500, 30), WireAxis::horizontal, cards, margin).path;
    CHECK_FALSE(crosses(route, grown(upper, margin - 0.5f)));
    CHECK_FALSE(crosses(route, grown(lower, margin - 0.5f)));
    for (const auto& p : route)
        if (p.x.raw() > 200.f && p.x.raw() < 300.f) {
            CHECK(p.y.raw() > 40.f);
            CHECK(p.y.raw() < 100.f);
        }
}

TEST_CASE("a gap narrower than twice the margin is no lane: the route goes round both cards") {
    const Rect upper = box(200, 0, 100, 45), lower = box(200, 55, 100, 45);
    const std::vector<Rect> cards{upper, lower};
    const auto route = routed_wire(pt(0, 50), pt(500, 50), WireAxis::horizontal, cards, margin).path;
    CHECK_FALSE(crosses(route, grown(upper, margin - 0.5f)));
    CHECK_FALSE(crosses(route, grown(lower, margin - 0.5f)));
}

TEST_CASE("overlapping cards of one column form one obstacle") {
    const Rect a = box(200, 20, 100, 60), b = box(240, 70, 100, 60);
    const std::vector<Rect> cards{a, b};
    const auto route = routed_wire(pt(0, 75), pt(600, 75), WireAxis::horizontal, cards, margin).path;
    CHECK_FALSE(crosses(route, grown(a, margin - 0.5f)));
    CHECK_FALSE(crosses(route, grown(b, margin - 0.5f)));
}

TEST_CASE("cards in two columns are both gone round") {
    const Rect first = box(150, 20, 80, 60), second = box(350, 30, 80, 60);
    const std::vector<Rect> cards{first, second};
    const auto route = routed_wire(pt(0, 50), pt(600, 50), WireAxis::horizontal, cards, margin).path;
    CHECK_FALSE(crosses(route, grown(first, margin - 0.5f)));
    CHECK_FALSE(crosses(route, grown(second, margin - 0.5f)));
}

TEST_CASE("top to bottom: the same, turned a quarter") {
    const Rect middle = box(20, 200, 60, 100);
    const std::vector<Rect> cards{middle};
    const auto route = routed_wire(pt(50, 0), pt(50, 500), WireAxis::vertical, cards, margin).path;
    CHECK(route.front() == pt(50, 0));
    CHECK(route.back() == pt(50, 500));
    CHECK_FALSE(crosses(route, grown(middle, margin - 0.5f)));
}

TEST_CASE("a backward link keeps its loop") {
    const std::vector<Rect> cards{box(200, 20, 100, 60)};
    CHECK(routed_wire(pt(500, 50), pt(0, 50), WireAxis::horizontal, cards, margin).path
          == polyline(wire_curve(pt(500, 50), pt(0, 50))));
}

TEST_CASE("a card close after the source: the route bends into its lane without folding back") {
    const std::vector<Rect> cards{box(20, 20, 100, 60)};
    const auto route = routed_wire(pt(0, 50), pt(400, 50), WireAxis::horizontal, cards, margin).path;
    for (std::size_t i = 1; i < route.size(); ++i) CHECK(route[i].x.raw() >= route[i - 1].x.raw() - 0.01f);
}

TEST_CASE("a second link through the same gap takes the next lane, clear of the first") {
    const Rect middle = box(200, 20, 100, 60);
    const std::vector<Rect> cards{middle};
    const auto first = routed_wire(pt(0, 40), pt(500, 40), WireAxis::horizontal, cards, margin);
    REQUIRE(first.lanes.size() == 1);
    const auto second = routed_wire(pt(0, 45), pt(500, 45), WireAxis::horizontal, cards, margin, first.lanes);
    REQUIRE(second.lanes.size() == 1);
    const float a = first.lanes[0].origin.y.raw(), b = second.lanes[0].origin.y.raw();
    CHECK(std::abs(a - b) >= margin / 2.f);
    CHECK_FALSE(crosses(second.path, grown(middle, margin - 0.5f)));
}

TEST_CASE("with nothing in the way there is no lane") {
    const std::vector<Rect> none;
    CHECK(routed_wire(pt(0, 50), pt(500, 60), WireAxis::horizontal, none, margin).lanes.empty());
}

TEST_CASE("a wider card under the source, in its column, is gone round, not dropped through") {
    const Rect wide = box(0, 100, 260, 60);
    const std::vector<Rect> cards{wide};
    const auto route = routed_wire(pt(200, 30), pt(340, 470), WireAxis::horizontal, cards, 12.f).path;
    CHECK_FALSE(crosses(route, grown(wide, 11.5f)));
    CHECK(route[1].y.raw() == doctest::Approx(30.f));   // it leaves its source level
}

TEST_CASE("a card at the target's entry: one lane, no repeated pass, the route ends at the target") {
    const std::vector<Rect> cards{box(390, 40, 100, 20)};
    const auto route = routed_wire(pt(0, 50), pt(400, 50), WireAxis::horizontal, cards, margin);
    CHECK(route.lanes.size() <= 1);
    CHECK(route.path.back() == pt(400, 50));
    CHECK(route.path.size() < 80);
}

TEST_CASE("zoomed out, a link between two rows goes down all the way, never back up") {
    const std::vector<Rect> none;
    const float zoom = 0.3f;
    const auto route = routed_wire(pt(0, 0), pt(60, 40.f * zoom), WireAxis::vertical, none, margin * zoom, {}, min_reach * zoom).path;
    for (std::size_t i = 1; i < route.size(); ++i) CHECK(route[i].y.raw() >= route[i - 1].y.raw() - 0.01f);
}

TEST_CASE("the curve into a gap goes round an earlier card it would cut") {
    const Rect beside = box(150, 64, 80, 36), wall = box(350, -300, 80, 410);   // the straight way misses the first
    const std::vector<Rect> cards{beside, wall};
    const auto route = routed_wire(pt(0, 50), pt(600, 50), WireAxis::horizontal, cards, margin).path;
    CHECK_FALSE(crosses(route, beside));
    CHECK_FALSE(crosses(route, grown(wall, margin - 0.5f)));
}
