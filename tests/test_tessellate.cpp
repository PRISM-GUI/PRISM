#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/render/tessellate.hpp>

#include <cmath>
#include <variant>

using namespace prism::render;
using namespace prism::core;

namespace {
Rect R(float x, float y, float w, float h) { return {Point{X{x}, Y{y}}, Size{Width{w}, Height{h}}}; }
Point P(float x, float y) { return {X{x}, Y{y}}; }
const Color red = Color::rgba(255, 0, 0);

SceneSnapshot one_list(DrawList dl) {
    SceneSnapshot s;
    s.draw_lists.push_back(std::make_shared<const DrawList>(std::move(dl)));
    s.z_order.push_back(0);
    return s;
}
}

TEST_CASE("a filled rect is two triangles in one unclipped batch") {
    DrawList dl;
    dl.filled_rect(R(10, 20, 30, 40), red);
    auto snap1 = one_list(std::move(dl));
    auto t = tessellate(snap1);
    REQUIRE(t.batches.size() == 1);
    CHECK_FALSE(t.batches[0].clip);
    CHECK(t.batches[0].count == 6);
    CHECK(t.vertices.size() == 6);
    CHECK(t.vertices[0].r == 1.f);
    CHECK(t.vertices[0].a == 1.f);
    float minx = 1e9, maxy = -1e9;
    for (auto& v : t.vertices) { minx = std::min(minx, v.x); maxy = std::max(maxy, v.y); }
    CHECK(minx == 10.f);
    CHECK(maxy == 60.f);
}

TEST_CASE("clips split batches; a push with nothing before it reuses the empty batch") {
    DrawList dl;
    dl.clip_push(P(0, 0), Size{Width{50}, Height{50}});
    dl.filled_rect(R(0, 0, 10, 10), red);
    dl.clip_pop();
    dl.filled_rect(R(60, 0, 10, 10), red);
    auto snap2 = one_list(std::move(dl));
    auto t = tessellate(snap2);
    REQUIRE(t.batches.size() == 2);
    REQUIRE(t.batches[0].clip);
    CHECK(t.batches[0].clip->extent.w.raw() == 50.f);
    CHECK(t.batches[0].first == 0);
    CHECK(t.batches[0].count == 6);
    CHECK_FALSE(t.batches[1].clip);
    CHECK(t.batches[1].first == 6);
    CHECK(t.batches[1].count == 6);
}

TEST_CASE("the overlay comes last and is never clipped, even after an unbalanced push") {
    DrawList dl;
    dl.clip_push(P(0, 0), Size{Width{5}, Height{5}});
    dl.filled_rect(R(0, 0, 10, 10), red);
    auto s = one_list(std::move(dl));
    s.overlay.filled_rect(R(100, 100, 10, 10), Color::rgba(0, 0, 255));
    auto t = tessellate(s);
    REQUIRE(t.batches.size() == 2);
    CHECK_FALSE(t.batches.back().clip);
    CHECK(t.vertices.back().b == 1.f);
}

TEST_CASE("an outline too thick for its box fills the box once, as the canvas does") {
    DrawList dl;
    dl.rect_outline(R(10, 20, 40, 20), red, 12.f);   // two 12 point strokes in a 20 point box
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    REQUIRE(t.vertices.size() == 6);
    float minx = 1e9, maxx = -1e9, miny = 1e9, maxy = -1e9;
    for (auto& v : t.vertices) {
        minx = std::min(minx, v.x);
        maxx = std::max(maxx, v.x);
        miny = std::min(miny, v.y);
        maxy = std::max(maxy, v.y);
    }
    CHECK(minx == 10.f);
    CHECK(maxx == 50.f);
    CHECK(miny == 20.f);
    CHECK(maxy == 40.f);
}

TEST_CASE("an outline thinner than half its box keeps its four bands inside the box") {
    DrawList dl;
    dl.rect_outline(R(10, 20, 40, 20), red, 2.f);
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    REQUIRE(t.vertices.size() == 24);
    for (auto& v : t.vertices) {
        CHECK(v.x >= 10.f);
        CHECK(v.x <= 50.f);
        CHECK(v.y >= 20.f);
        CHECK(v.y <= 40.f);
    }
}

TEST_CASE("rounded rects and circles come from the shared meshes, with an alpha fringe") {
    DrawList dl;
    dl.rounded_rect(R(0, 0, 40, 20), red, 6.f);
    dl.circle(P(50, 50), 10.f, red);
    auto snap3 = one_list(std::move(dl));
    auto t = tessellate(snap3);
    CHECK(t.vertices.size() > 12);
    CHECK(t.vertices.size() % 3 == 0);
    bool fringe = false;
    for (auto& v : t.vertices) fringe |= v.a == 0.f;
    CHECK(fringe);
}

TEST_CASE("lines, polylines and strips become triangles") {
    DrawList dl;
    dl.line(P(0, 0), P(10, 0), red, 2.f);
    dl.polyline({P(0, 0), P(10, 0), P(10, 10)}, red, 1.f);
    dl.filled_polygon({P(0, 0), P(10, 0), P(0, 10), P(10, 10)}, red);
    auto snap4 = one_list(std::move(dl));
    auto t = tessellate(snap4);
    CHECK(t.vertices.size() == 3 * 6 + 2 * 6 + 2 * 3);   // the thick line is a band with two fringes
}

TEST_CASE("a line is as thick as asked, centred on its path") {
    DrawList dl;
    dl.line(P(0, 10), P(20, 10), red, 4.f);
    auto snap5 = one_list(std::move(dl));
    auto t = tessellate(snap5);
    float lo = 1e9, hi = -1e9;
    for (auto& v : t.vertices)
        if (v.a == 1.f) { lo = std::min(lo, v.y); hi = std::max(hi, v.y); }   // the solid part
    CHECK(lo == doctest::Approx(8.f));
    CHECK(hi == doctest::Approx(12.f));
}

TEST_CASE("text and images get batches of their own, in drawing order") {
    DrawList dl;
    dl.filled_rect(R(0, 0, 10, 10), red);
    dl.text("hello", P(5, 5), 14.f, red);
    dl.image(*Image::from_rgba(1, 1, {255, 255, 255, 255}), R(0, 0, 4, 4));
    dl.filled_rect(R(20, 0, 10, 10), red);
    dl.text("", P(0, 0), 14.f, red);   // nothing to draw
    auto snap6 = one_list(std::move(dl));
    auto t = tessellate(snap6);
    REQUIRE(t.batches.size() == 4);
    CHECK(std::holds_alternative<std::monostate>(t.batches[0].source));
    REQUIRE(std::holds_alternative<const TextCmd*>(t.batches[1].source));
    CHECK(std::get<const TextCmd*>(t.batches[1].source)->text == "hello");
    CHECK(std::holds_alternative<const ImageCmd*>(t.batches[2].source));
    CHECK(std::holds_alternative<std::monostate>(t.batches[3].source));
    CHECK(t.batches[3].first == 6);
    CHECK(t.batches[3].count == 6);
}

TEST_CASE("a text batch carries the clip it was drawn under") {
    DrawList dl;
    dl.clip_push(P(0, 0), Size{Width{30}, Height{30}});
    dl.text("clipped", P(0, 0), 14.f, red);
    dl.clip_pop();
    auto snap7 = one_list(std::move(dl));
    auto t = tessellate(snap7);
    REQUIRE(t.batches.size() == 1);
    REQUIRE(t.batches[0].clip);
    CHECK(t.batches[0].clip->extent.w.raw() == 30.f);
}

TEST_CASE("text_quad: from the origin, centred, and turned counter-clockwise") {
    TextCmd t{.text = "x", .origin = P(100, 50), .size = 14.f, .color = red};
    auto q = text_quad(t, 10.f, 4.f);
    CHECK(q[0].x == 100.f);
    CHECK(q[0].y == 50.f);
    CHECK(q[2].x == 110.f);
    CHECK(q[2].y == 54.f);

    t.anchor = TextAnchor::Center;
    q = text_quad(t, 10.f, 4.f);
    CHECK(q[0].x == 95.f);
    CHECK(q[2].y == 52.f);

    t.anchor = TextAnchor::TopLeft;
    t.angle = 90.f;   // reads bottom to top, like a vertical axis label
    q = text_quad(t, 10.f, 4.f);
    CHECK(q[0].x == doctest::Approx(100.f));
    CHECK(q[1].x == doctest::Approx(100.f));
    CHECK(q[1].y == doctest::Approx(40.f));   // the end of the text is above the origin
}

TEST_CASE("a single draw list tessellates like a snapshot of it") {
    DrawList dl;
    dl.filled_rect(R(0, 0, 10, 10), red);
    dl.text("t", P(0, 0), 10.f, red);
    auto t = tessellate(dl);
    REQUIRE(t.batches.size() == 2);
    CHECK(t.vertices.size() == 6);
}

TEST_CASE("a thick polyline is one smooth band: no gap at the joint, soft edges") {
    DrawList dl;
    dl.polyline({P(0, 0), P(10, 0), P(10, 10)}, red, 4.f);
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    bool soft = false, mitred = false;
    for (auto& v : t.vertices) {
        if (v.a == 0.f) soft = true;
        if (std::hypot(v.x - 12.f, v.y + 2.f) < 0.01f) mitred = true;   // outer corner of the band
    }
    CHECK(soft);
    CHECK(mitred);
}

TEST_CASE("a hairline stays a plain quad, so 1 px rules stay crisp") {
    DrawList dl;
    dl.line(P(0, 5), P(10, 5), red);
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    CHECK(t.vertices.size() == 6);
    for (auto& v : t.vertices) CHECK(v.a == 1.f);
}

TEST_CASE("a gradient rect is one quad with a colour per corner") {
    const Color teal = Color::rgba(44, 160, 178);
    const Color blue = Color::rgba(59, 130, 246);
    DrawList dl;
    dl.gradient_rect(R(10, 20, 100, 40), Gradient{teal, blue});
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    REQUIRE(t.vertices.size() == 6);
    CHECK(t.batches[0].count == 6);
    auto corner = [&](float x, float y) {
        for (auto& v : t.vertices)
            if (std::abs(v.x - x) < 0.01f && std::abs(v.y - y) < 0.01f) return v;
        return Vertex{};
    };
    const auto left = corner(10.f, 20.f);
    const auto right = corner(110.f, 20.f);
    CHECK(left.r == doctest::Approx(44.f / 255.f));
    CHECK(left.g == doctest::Approx(160.f / 255.f));
    CHECK(left.b == doctest::Approx(178.f / 255.f));
    CHECK(right.r == doctest::Approx(59.f / 255.f));
    CHECK(right.b == doctest::Approx(246.f / 255.f));
    CHECK(left.a == 1.f);
    CHECK(corner(10.f, 60.f).b == doctest::Approx(178.f / 255.f));   // the left edge keeps one colour
}

TEST_CASE("a vertical gradient rect runs down the rect") {
    const Color teal = Color::rgba(44, 160, 178);
    const Color blue = Color::rgba(59, 130, 246);
    DrawList dl;
    dl.gradient_rect(R(10, 20, 100, 40), Gradient{teal, blue, Gradient::Axis::vertical});
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    REQUIRE(t.vertices.size() == 6);
    float top = 0.f, bottom = 0.f;
    for (auto& v : t.vertices) {
        if (v.y == 20.f) top = v.b;
        if (v.y == 60.f && v.x == 10.f) bottom = v.b;
    }
    CHECK(top == doctest::Approx(178.f / 255.f));
    CHECK(bottom == doctest::Approx(246.f / 255.f));
}

TEST_CASE("a gradient rect draws nothing at zero size, and a solid one is a filled rect") {
    const Color teal = Color::rgba(44, 160, 178);
    const Color blue = Color::rgba(59, 130, 246);
    {
        DrawList dl;
        dl.gradient_rect(R(5, 5, 0, 30), Gradient{teal, blue});
        dl.gradient_rect(R(5, 5, 30, 0), Gradient{teal, blue});
        auto snap = one_list(std::move(dl));
        auto t = tessellate(snap);
        CHECK(t.vertices.empty());
        CHECK(t.batches.empty());
    }
    {
        DrawList dl;
        dl.gradient_rect(R(10, 20, 30, 40), Gradient{teal, teal});
        auto snap = one_list(std::move(dl));
        auto t = tessellate(snap);
        REQUIRE(t.vertices.size() == 6);
        CHECK(t.vertices[0].b == doctest::Approx(178.f / 255.f));
    }
}

TEST_CASE("a rounded gradient mesh keeps the ramp and the fringe") {
    const Color teal = Color::rgba(44, 160, 178);
    const Color blue = Color::rgba(59, 130, 246);
    DrawList dl;
    dl.gradient_rect(R(10, 20, 100, 40), Gradient{teal, blue}, 8.f);
    auto snap = one_list(std::move(dl));
    auto t = tessellate(snap);
    CHECK(t.vertices.size() > 6);
    bool fades = false;
    bool ramps = true;
    for (auto& v : t.vertices) {
        if (v.a == 0.f) fades = true;
        const float along = std::clamp((v.x - 10.f) / 100.f, 0.f, 1.f);
        if (std::abs(v.b - (178.f + 68.f * along) / 255.f) > 4.f / 255.f) ramps = false;
    }
    CHECK(fades);   // the outline's antialiased edge still fades
    CHECK(ramps);   // and every vertex sits at its own place on the ramp
}
