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

TEST_CASE("an SVG holds the whole diagram as text and lines, without the grid, and moves nothing") {
    nodes::Diagram d;
    const auto asked = d.add({.title = "ready?", .at = {core::X{10}, core::Y{20}}, .shape = nodes::CardShape::decision});
    const auto kept = d.add({.title = "cache & <rows>", .at = {core::X{400}, core::Y{900}}, .shape = nodes::CardShape::store});
    d.connect(asked, kept, {.label = "yes"});
    const auto view = d.view();
    const auto svg = raster::diagram_svg(d);
    CHECK(svg.starts_with("<svg "));
    CHECK(svg.find(">ready?</text>") != std::string::npos);
    CHECK(svg.find(">cache &amp; &lt;rows&gt;</text>") != std::string::npos);
    CHECK(svg.find(">yes</text>") != std::string::npos);
    CHECK(svg.find("<circle") == std::string::npos);   // the dark board's grid is dots
    CHECK(d.view().zoom == view.zoom);
    CHECK(d.position(kept) == core::Point{core::X{400}, core::Y{900}});
    CHECK(raster::diagram_svg(d, ui::light_theme()) != svg);
}

TEST_CASE("a picture has the legend under the cards, a small diagram's too") {
    nodes::Diagram d;
    chain(d, 2);
    const auto bare = raster::draw_diagram(d);
    d.set_legend({.links = {{nodes::Emphasis::normal, "found in the code by the language server"}}});
    const auto p = raster::draw_diagram(d);
    CHECK(p.height > bare.height + 20);
    CHECK(p.width > bare.width);
    CHECK(raster::diagram_svg(d).find(">found in the code by the language server</text>") != std::string::npos);
}

TEST_CASE("a copy has the cards where they are, the groups, the links and a sequence's steps") {
    nodes::Diagram d;
    d.add({.title = "gone"});
    d.clear();   // the ids no longer start where a new diagram's do
    const auto group = d.add_group("both");
    const auto a = d.add({.title = "a", .at = {core::X{5}, core::Y{6}}, .group = group});
    const auto b = d.add({.title = "b", .group = group});
    d.connect(a, b, {.label = "hello"});
    d.link(b, a, 3);
    d.add_note("think", b, b);
    d.set_sequence(true);
    nodes::Diagram copy;
    copy.add({.title = "old"});
    copy.copy_from(d);
    const auto cards = copy.cards();
    REQUIRE(cards.size() == 2);
    CHECK(copy.card(cards[0]).title == "a");
    CHECK(copy.position(cards[0]) == core::Point{core::X{5}, core::Y{6}});
    REQUIRE(copy.links_between(cards[0], cards[1]).size() == 1);
    CHECK(copy.link_options(copy.links_between(cards[0], cards[1]).front()).label == "hello");
    CHECK(copy.weight(cards[1], cards[0]) == 3);
    const auto svg = raster::diagram_svg(copy);
    CHECK(svg.find(">hello</text>") != std::string::npos);
    CHECK(svg.find(">think</text>") != std::string::npos);
}

TEST_CASE("each shape is drawn as itself") {
    std::set<std::string> drawn;
    for (const auto shape : {nodes::CardShape::card, nodes::CardShape::decision, nodes::CardShape::store, nodes::CardShape::terminal}) {
        nodes::Diagram d;
        d.add({.title = "step", .shape = shape});
        const auto p = raster::draw_diagram(d);
        drawn.emplace(p.rgba.begin(), p.rgba.end());
        if (shape == nodes::CardShape::decision)   // the corner of its place is the board, not the card
            CHECK(pixel(p, 26, 26) != pixel(p, p.width / 2, 27));
    }
    CHECK(drawn.size() == 4);
}

TEST_CASE("a card of a title only is round at every corner") {
    nodes::Diagram d;
    d.add({.title = "step"});
    const auto p = raster::draw_diagram(d);
    int bottom = p.height - 1;   // the card's last row, under its middle
    while (bottom > 0 && pixel(p, p.width / 2, bottom) == pixel(p, 2, 2)) --bottom;
    int left = 0;   // the card's first column, in the middle of its height
    while (left < p.width && pixel(p, left, p.height / 2) == pixel(p, 2, p.height / 2)) ++left;
    const auto inside = pixel(p, left + 12, p.height / 2);
    CHECK(pixel(p, left + 2, bottom - 1) != inside);
}
