// raster::draw_diagram: a diagram as a picture, without a window.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/raster/diagram_picture.hpp>

#include <algorithm>
#include <set>
#include <string>

using namespace prism;
namespace nodes = prism::nodes;

namespace {

std::uint32_t pixel(const raster::Picture& p, int x, int y) {
    const auto at = (static_cast<std::size_t>(y) * static_cast<std::size_t>(p.width) + static_cast<std::size_t>(x)) * 4;
    return static_cast<std::uint32_t>(p.rgba[at] << 16 | p.rgba[at + 1] << 8 | p.rgba[at + 2]);
}

// How many colours the pixels of a rectangle have: a bare board has two, text many.
std::size_t colours(const raster::Picture& p, int x0, int y0, int x1, int y1) {
    std::set<std::uint32_t> seen;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) seen.insert(pixel(p, x, y));
    return seen.size();
}

void chain(nodes::Diagram& d, int count) {
    nodes::CardId last = d.add({.title = "step 0"});
    for (int i = 1; i < count; ++i) {
        const auto next = d.add({.title = "step " + std::to_string(i)});
        d.connect(last, next, {.label = "then"});
        last = next;
    }
    d.set_direction(nodes::TidyDirection::top_to_bottom);
    d.tidy();
}

} // namespace

TEST_CASE("a small diagram makes a picture just its size, the cards drawn in it") {
    nodes::Diagram d;
    chain(d, 2);
    const auto p = raster::draw_diagram(d);
    REQUIRE(p.rgba.size() == static_cast<std::size_t>(p.width) * static_cast<std::size_t>(p.height) * 4);
    CHECK(p.width < 400);
    CHECK(p.height < 400);
    CHECK(p.height > p.width);   // tidied: one card under the other
    CHECK(d.view().zoom == doctest::Approx(1.f));
    CHECK(colours(p, 0, 0, p.width, p.height / 2) > 8);
    CHECK(colours(p, 0, p.height / 2, p.width, p.height) > 8);
    CHECK(p.rgba[3] == 255);
}

TEST_CASE("a long diagram is drawn smaller to keep within the side asked for, narrow as it is") {
    nodes::Diagram d;
    chain(d, 20);
    const auto p = raster::draw_diagram(d, 1000);
    CHECK(p.height == 1000);
    CHECK(p.width < 300);
    CHECK(d.view().zoom < 1.f);
    CHECK(colours(p, 0, p.height - 80, p.width, p.height) > 4);   // the last card shows
}

TEST_CASE("an empty diagram makes a small bare picture") {
    nodes::Diagram d;
    const auto p = raster::draw_diagram(d);
    CHECK(p.width == 64);
    CHECK(p.height == 64);
}
