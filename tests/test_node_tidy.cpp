#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/nodes/tidy.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace prism::core;
using namespace prism::nodes;
using doctest::Approx;

namespace {

constexpr std::size_t in_port = 0;
constexpr std::size_t out_port = 1;
constexpr float CARD_W = 160.f;
constexpr float CARD_H = 100.f;

struct Pass {
    In<double> in{"in", 0.0};
    Out<double> out{"out", [this] { return in.get(); }};
    std::vector<Port*> ports() { return {&in, &out}; }
};

// A card with two inputs, for a graph two wires share a sink through.
struct Mix {
    In<double> a{"a", 0.0};
    In<double> b{"b", 0.0};
    Out<double> out{"out", [this] { return a.get() + b.get(); }};
    std::vector<Port*> ports() { return {&a, &b, &out}; }
};

constexpr std::size_t MIX_A = 0;
constexpr std::size_t MIX_B = 1;

Point pt(float x, float y) { return Point{X{x}, Y{y}}; }
Size card(float w = CARD_W, float h = CARD_H) { return Size{Width{w}, Height{h}}; }

// A board of same-sized cards, wired as each test says.
struct Board {
    Graph graph;
    std::map<NodeId, Size> sizes;

    NodeId node(std::string title, float x, float y) {
        const NodeOptions options{.title = std::move(title), .family = {}, .at = pt(x, y),
                                  .removable = false};
        const NodeId id = graph.emplace<Pass>(options);
        sizes[id] = card();
        return id;
    }

    NodeId mix(std::string title, float x, float y) {
        const NodeOptions options{.title = std::move(title), .family = {}, .at = pt(x, y),
                                  .removable = false};
        const NodeId id = graph.emplace<Mix>(options);
        sizes[id] = card();
        return id;
    }

    void wire(NodeId from, NodeId to) { wire_into(from, out_port, to, in_port); }

    void wire_into(NodeId from, std::size_t out, NodeId to, std::size_t in) {
        REQUIRE(graph.connect({from, out}, {to, in}).has_value());
    }

    std::map<NodeId, Point> tidy(TidySpacing spacing = {}) const {
        return tidy_layout(graph, sizes, spacing);
    }
};

float x_of(const std::map<NodeId, Point>& laid, NodeId id) { return laid.at(id).x.raw(); }
float y_of(const std::map<NodeId, Point>& laid, NodeId id) { return laid.at(id).y.raw(); }

}

TEST_CASE("a chain of three cards gets a column each") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto b = board.node("b", 10, 10);
    const auto c = board.node("c", 20, 20);
    board.wire(a, b);
    board.wire(b, c);

    const auto laid = board.tidy();

    REQUIRE(laid.size() == 3);
    CHECK(x_of(laid, a) == Approx(0));
    CHECK(x_of(laid, b) == Approx(CARD_W + 80));
    CHECK(x_of(laid, c) == Approx(2 * (CARD_W + 80)));
    CHECK(y_of(laid, a) == Approx(0));
    CHECK(y_of(laid, b) == Approx(0));
    CHECK(y_of(laid, c) == Approx(0));
}

TEST_CASE("a column starts after the widest card of the one before it") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto wide = board.node("wide", 10, 10);
    const auto last = board.node("last", 20, 20);
    board.sizes[wide] = card(240.f);
    board.wire(a, wide);
    board.wire(wide, last);

    const auto laid = board.tidy();

    CHECK(x_of(laid, a) == Approx(0));
    CHECK(x_of(laid, wide) == Approx(CARD_W + 80));
    CHECK(x_of(laid, last) == Approx(CARD_W + 80 + 240 + 80));
}

TEST_CASE("a diamond puts its sink two columns after its source") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto left = board.node("left", 10, 0);
    const auto right = board.node("right", 10, 200);
    const auto sink = board.mix("sink", 20, 0);
    board.wire(a, left);
    board.wire(a, right);
    board.wire_into(left, out_port, sink, MIX_A);
    board.wire_into(right, out_port, sink, MIX_B);

    const auto laid = board.tidy();

    CHECK(x_of(laid, a) == Approx(0));
    CHECK(x_of(laid, left) == Approx(CARD_W + 80));
    CHECK(x_of(laid, right) == Approx(CARD_W + 80));
    CHECK(x_of(laid, sink) == Approx(2 * (CARD_W + 80)));
    CHECK(std::abs(y_of(laid, left) - y_of(laid, right)) == Approx(CARD_H + 40));
}

TEST_CASE("a wire skipping a column still leaves its sink two columns out") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto b = board.node("b", 10, 0);
    const auto c = board.mix("c", 20, 0);
    board.wire(a, b);
    board.wire_into(b, out_port, c, MIX_A);
    board.wire_into(a, out_port, c, MIX_B);

    const auto laid = board.tidy();

    CHECK(x_of(laid, c) == Approx(2 * (CARD_W + 80)));
}

TEST_CASE("two wires that would cross end up ordered so they don't") {
    Board board;
    const auto top = board.node("top", 0, 0);
    const auto bottom = board.node("bottom", 0, 200);
    const auto low = board.node("low", 300, 0);
    const auto high = board.node("high", 300, 200);
    board.wire(top, high);
    board.wire(bottom, low);

    const auto laid = board.tidy();

    CHECK(x_of(laid, high) == Approx(x_of(laid, low)));
    CHECK(y_of(laid, high) < y_of(laid, low));
}

TEST_CASE("a card with no wires goes below the wired ones of the first column") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto b = board.node("b", 10, 10);
    const auto lonely = board.node("lonely", 5, 300);
    board.wire(a, b);

    const auto laid = board.tidy();

    CHECK(x_of(laid, lonely) == Approx(x_of(laid, a)));
    CHECK(y_of(laid, lonely) > y_of(laid, a));
}

TEST_CASE("the layout starts where the cards were") {
    Board board;
    const auto a = board.node("a", 100, 50);
    const auto b = board.node("b", 400, 300);
    board.wire(a, b);

    const auto laid = board.tidy();

    CHECK(x_of(laid, a) == Approx(100));
    CHECK(y_of(laid, a) == Approx(50));
    CHECK(x_of(laid, b) == Approx(100 + CARD_W + 80));
    CHECK(y_of(laid, b) == Approx(50));
}

TEST_CASE("a card of unknown size still gets a place") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto b = board.node("b", 10, 10);
    board.sizes.erase(b);
    board.wire(a, b);

    const auto laid = board.tidy();

    REQUIRE(laid.size() == 2);
    CHECK(x_of(laid, b) == Approx(CARD_W + 80));
}

TEST_CASE("an empty graph has nothing to place") {
    Graph graph;
    CHECK(tidy_layout(graph, {}).empty());
}

TEST_CASE("a card with no wires stays last when the first column is reordered") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto b = board.node("b", 0, 200);
    const auto c = board.node("c", 0, 400);
    const auto lonely = board.node("lonely", 0, 600);
    std::vector<NodeId> low;
    for (int i = 0; i < 8; ++i) low.push_back(board.node("q" + std::to_string(i), 300, 100.f * i));
    for (int i = 0; i < 6; ++i) board.wire(a, low[i]);
    board.wire(b, low[6]);
    board.wire(c, low[7]);

    const auto laid = board.tidy();

    CHECK(y_of(laid, lonely) > y_of(laid, a));
    CHECK(y_of(laid, lonely) > y_of(laid, b));
    CHECK(y_of(laid, lonely) > y_of(laid, c));
}

TEST_CASE("a right-to-left sweep moves the first column to uncross the wires") {
    Board board;
    const auto a = board.node("a", 0, 0);
    const auto b = board.node("b", 0, 200);
    const auto c = board.node("c", 0, 400);
    const auto p = board.node("p", 300, 0);
    const auto q = board.node("q", 300, 200);
    const auto r = board.node("r", 300, 400);
    const auto s = board.mix("s", 600, 0);
    const auto t = board.node("t", 600, 200);
    board.wire(c, p);
    board.wire(b, q);
    board.wire(a, r);
    board.wire_into(p, out_port, s, MIX_A);
    board.wire_into(r, out_port, s, MIX_B);
    board.wire(q, t);

    const auto laid = board.tidy();

    // c feeds p, which ends above q, the card b feeds, so the first column follows.
    CHECK(y_of(laid, a) < y_of(laid, c));
    CHECK(y_of(laid, c) < y_of(laid, b));
}

namespace {

float x_in(const std::map<NodeId, Point>& laid, NodeId id) { return laid.at(id).x.raw(); }

} // namespace

TEST_CASE("tidy of a cycle terminates and puts a before b") {
    const TidyInput input{.nodes = {1, 2}, .links = {{1, 2}, {2, 1}}, .sizes = {}, .pinned_column = {}};
    const auto laid = tidy_layout(input);
    CHECK(x_in(laid, 1) < x_in(laid, 2));
}

TEST_CASE("a self-link does not move the node") {
    TidyInput plain{.nodes = {1, 2}, .links = {{1, 2}}, .sizes = {}, .pinned_column = {}};
    TidyInput looped = plain;
    looped.links.push_back({1, 1});
    CHECK(tidy_layout(looped) == tidy_layout(plain));
}

TEST_CASE("a pinned centre has its callers left and callees right") {
    const TidyInput input{.nodes = {1, 2, 3, 4},
                          .links = {{1, 3}, {2, 3}, {3, 4}},
                          .sizes = {},
                          .pinned_column = {{3, 0}}};
    const auto laid = tidy_layout(input);
    CHECK(x_in(laid, 1) == x_in(laid, 2));
    CHECK(x_in(laid, 1) < x_in(laid, 3));
    CHECK(x_in(laid, 3) < x_in(laid, 4));
}

TEST_CASE("a mutual pair around a pinned centre stays finite") {
    const TidyInput input{.nodes = {1, 2}, .links = {{1, 2}, {2, 1}}, .sizes = {},
                          .pinned_column = {{1, 0}}};
    const auto laid = tidy_layout(input);
    CHECK(laid.size() == 2);
    CHECK(std::isfinite(x_in(laid, 2)));
    CHECK(x_in(laid, 1) < x_in(laid, 2));
}

TEST_CASE("a link to an unknown node lays out like no link") {
    const TidyInput plain{.nodes = {1, 2}, .links = {{1, 2}}, .sizes = {},
                          .pinned_column = {}};
    TidyInput stray = plain;
    stray.links.push_back({2, 99});
    stray.links.push_back({98, 1});
    stray.pinned_column[97] = 4;
    CHECK(tidy_layout(stray) == tidy_layout(plain));
}

TEST_CASE("a pin at a non-zero column keeps the wires pointing right") {
    const TidyInput input{.nodes = {1, 2, 3}, .links = {{1, 2}, {2, 3}}, .sizes = {},
                          .pinned_column = {{2, 5}}};
    const auto laid = tidy_layout(input);
    CHECK(x_in(laid, 1) < x_in(laid, 2));
    CHECK(x_in(laid, 2) < x_in(laid, 3));
}

TEST_CASE("the graph overload keeps fractional sizes and positions") {
    Board board;
    const auto a = board.node("a", 10.25f, 30.5f);
    const auto b = board.node("b", 50.75f, 7.5f);
    board.sizes[a] = card(37.3f, 12.7f);
    board.sizes[b] = card(37.3f, 12.7f);
    board.wire(a, b);

    const auto laid = board.tidy();

    CHECK(x_of(laid, a) == Approx(10.25f));
    CHECK(y_of(laid, a) == Approx(7.5f));
    CHECK(x_of(laid, b) == Approx(10.25f + 37.3f + 80.f));
    CHECK(y_of(laid, b) == Approx(7.5f));
}

TEST_CASE("a very long chain tidies without exhausting the stack") {
    constexpr std::size_t n = 200000;
    TidyInput input;
    for (std::size_t i = 0; i < n; ++i) input.nodes.push_back(static_cast<NodeId>(i + 1));
    for (std::size_t i = 0; i + 1 < n; ++i) input.links.push_back({input.nodes[i], input.nodes[i + 1]});
    const auto placed = tidy_layout(input);
    CHECK(placed.size() == n);
    CHECK(placed.at(input.nodes.back()).x.raw() > placed.at(input.nodes.front()).x.raw());
}

namespace {

// `count` cards with no wires: they all land in the first column.
TidyInput unwired(std::size_t count, Size each) {
    TidyInput input;
    for (std::size_t i = 0; i < count; ++i) {
        const NodeId id{static_cast<std::uint32_t>(i)};
        input.nodes.push_back(id);
        input.sizes[id] = each;
    }
    return input;
}

}

TEST_CASE("with wrap_aspect, cards with no links make a grid no taller than wrap_aspect times its width") {
    const TidyInput input = unwired(24, card(160.f, 40.f));
    const TidySpacing spacing{.column_gap = 80.f, .row_gap = 40.f, .wrap_aspect = 1.f};
    const auto laid = tidy_layout(input, spacing);

    // Cells of 240 wide (card + column gap), 80 tall (card + row gap): 3 columns of 8 is the fewest
    // that is no taller than it is wide (8 * 80 <= 3 * 240). Filled a row at a time.
    for (std::size_t i = 0; i < 24; ++i) {
        const NodeId id = input.nodes[i];
        CHECK(x_of(laid, id) == Approx(static_cast<float>(i % 3) * 240.f));
        CHECK(y_of(laid, id) == Approx(static_cast<float>(i / 3) * 80.f));
    }
}

TEST_CASE("with wrap_aspect, the grid of unlinked cards sits under the linked drawing, out of its columns") {
    TidyInput input = unwired(6, card(100.f, 100.f));
    const NodeId source{98}, sink{99};
    for (const NodeId id : {source, sink}) {
        input.nodes.push_back(id);
        input.sizes[id] = card(100.f, 100.f);
    }
    input.links.push_back({source, sink});
    const TidySpacing spacing{.column_gap = 20.f, .row_gap = 20.f, .wrap_aspect = 1.f};
    const auto laid = tidy_layout(input, spacing);

    // The sink's column starts after the source alone, not after the unlinked cards.
    CHECK(x_of(laid, source) == Approx(0.f));
    CHECK(x_of(laid, sink) == Approx(120.f));
    // The six unlinked cards: cells of 120 by 120, 3 columns of 2 (240 <= 360), under the source.
    for (std::size_t i = 0; i < 6; ++i) {
        const NodeId id = input.nodes[i];
        CHECK(x_of(laid, id) == Approx(static_cast<float>(i % 3) * 120.f));
        CHECK(y_of(laid, id) == Approx(120.f + static_cast<float>(i / 3) * 120.f));
    }
}

TEST_CASE("with wrap_aspect, a long column of linked cards stays one column") {
    TidyInput input;
    const NodeId hub{0};
    input.nodes.push_back(hub);
    for (NodeId i = 1; i <= 12; ++i) {
        input.nodes.push_back(i);
        input.links.push_back({i, hub});
    }
    const auto laid = tidy_layout(input, TidySpacing{.wrap_aspect = 1.f});
    for (NodeId i = 1; i <= 12; ++i) CHECK(x_of(laid, i) == Approx(0.f));
}

TEST_CASE("by default a column never wraps") {
    const TidyInput input = unwired(24, card(160.f, 40.f));
    const auto laid = tidy_layout(input);
    for (const NodeId id : input.nodes) CHECK(x_of(laid, id) == Approx(0.f));
}

TEST_CASE("top_to_bottom puts a callee below its caller") {
    TidyInput input;
    input.nodes = {1, 2};
    input.links = {{1, 2}};
    input.sizes = {{1, card()}, {2, card()}};
    input.direction = TidyDirection::top_to_bottom;
    const auto laid = tidy_layout(input);
    CHECK(x_of(laid, 1) == Approx(0.f));
    CHECK(x_of(laid, 2) == Approx(0.f));
    CHECK(y_of(laid, 1) == Approx(0.f));
    CHECK(y_of(laid, 2) == Approx(CARD_H + 80.f));
}

TEST_CASE("top_to_bottom with a cycle and a pin ends") {
    TidyInput input;
    input.nodes = {1, 2, 3};
    input.links = {{1, 2}, {2, 3}, {3, 1}};
    input.sizes = {{1, card()}, {2, card()}, {3, card()}};
    input.pinned_column = {{2, 4}};
    input.direction = TidyDirection::top_to_bottom;
    const auto laid = tidy_layout(input);
    REQUIRE(laid.size() == 3);
    CHECK(y_of(laid, 1) < y_of(laid, 2));
    CHECK(y_of(laid, 2) < y_of(laid, 3));
}

TEST_CASE("tidy with parallel and opposite links ends and orders columns") {
    TidyInput input;
    input.nodes = {1, 2, 3};
    input.links = {{1, 2}, {1, 2}, {2, 1}, {2, 3}};
    input.sizes = {{1, card()}, {2, card()}, {3, card()}};
    const auto laid = tidy_layout(input);
    REQUIRE(laid.size() == 3);
    CHECK(x_of(laid, 1) < x_of(laid, 2));
    CHECK(x_of(laid, 2) < x_of(laid, 3));
}

namespace {

struct Box {
    float x0, y0, x1, y1;
    bool contains(const Box& o) const { return x0 <= o.x0 && y0 <= o.y0 && x1 >= o.x1 && y1 >= o.y1; }
    bool overlaps(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

Box box_of(const std::map<NodeId, Point>& laid, std::initializer_list<NodeId> ids) {
    Box b{1e9f, 1e9f, -1e9f, -1e9f};
    for (const NodeId id : ids) {
        b.x0 = std::min(b.x0, x_of(laid, id));
        b.y0 = std::min(b.y0, y_of(laid, id));
        b.x1 = std::max(b.x1, x_of(laid, id) + CARD_W);
        b.y1 = std::max(b.y1, y_of(laid, id) + CARD_H);
    }
    return b;
}

TidyInput five_cards() {
    TidyInput input;
    input.nodes = {1, 2, 3, 4, 5};
    for (const NodeId id : input.nodes) input.sizes[id] = card();
    return input;
}

} // namespace

TEST_CASE("the cards of a group lie together, no outsider inside their bounding box") {
    TidyInput input = five_cards();
    input.links = {{1, 3}, {3, 5}, {2, 4}, {4, 5}, {1, 4}};
    input.group_of = {{2, 1}, {4, 1}};
    input.parent_of = {{1, 0}};
    const auto laid = tidy_layout(input);
    REQUIRE(laid.size() == 5);
    const Box group = box_of(laid, {2, 4});
    for (const NodeId outsider : {1, 3, 5}) CHECK_FALSE(group.overlaps(box_of(laid, {outsider})));
}

TEST_CASE("a nested group's frame keeps its padding clear of the card beside it and of the outsiders") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 3}, {3, 4}, {4, 5}};
    input.group_of = {{2, 2}, {3, 2}, {4, 1}};
    input.parent_of = {{1, 0}, {2, 1}};
    const auto laid = tidy_layout(input, TidySpacing{.column_gap = 4.f, .row_gap = 4.f});
    const Box inner = box_of(laid, {2, 3}), parent = box_of(laid, {2, 3, 4}), four = box_of(laid, {4});
    const Box inner_frame{inner.x0 - group_padding, inner.y0 - group_padding - group_title_band, inner.x1 + group_padding,
                          inner.y1 + group_padding};
    const Box parent_frame{parent.x0 - group_padding, parent.y0 - group_padding - group_title_band, parent.x1 + group_padding,
                           parent.y1 + group_padding};
    CHECK_FALSE(inner_frame.overlaps(four));
    for (const NodeId outsider : {1, 5}) CHECK_FALSE(parent_frame.overlaps(box_of(laid, {outsider})));
}

namespace {
float middle(const std::map<NodeId, Point>& at, const std::map<NodeId, Size>& sizes, NodeId id) {
    return at.at(id).x.raw() + sizes.at(id).w.raw() / 2.f;
}
} // namespace

TEST_CASE("a card sits over the middle of those it links to, and a lone follower right under its card") {
    TidyInput in{.nodes = {1, 2, 3, 4}, .links = {{1, 2}, {1, 3}, {3, 4}}, .sizes = {}, .direction = TidyDirection::top_to_bottom};
    for (NodeId id : in.nodes) in.sizes[id] = Size{Width{id == 4 ? 60.f : 200.f}, Height{40}};
    const auto at = tidy_layout(in);
    CHECK(middle(at, in.sizes, 1) == doctest::Approx((middle(at, in.sizes, 2) + middle(at, in.sizes, 3)) / 2.f));
    CHECK(middle(at, in.sizes, 4) == doctest::Approx(middle(at, in.sizes, 3)));
}

TEST_CASE("cards that want the same place keep their gap") {
    TidyInput in{.nodes = {1, 2, 3, 4, 5, 6}, .links = {{1, 6}, {2, 6}, {3, 6}, {4, 6}, {1, 5}}, .sizes = {}};
    for (NodeId id : in.nodes) in.sizes[id] = Size{Width{100}, Height{30.f + 10.f * static_cast<float>(id)}};
    const TidySpacing spacing;
    const auto at = tidy_layout(in, spacing);
    for (NodeId a : in.nodes)
        for (NodeId b : in.nodes)
            if (a != b && at.at(a).x == at.at(b).x && at.at(a).y < at.at(b).y)
                CHECK(at.at(b).y.raw() - at.at(a).y.raw() >= in.sizes[a].h.raw() + spacing.row_gap - 0.01f);
}

TEST_CASE("a cycle in parent_of, or a group its own parent, leaves its cards ungrouped and placed") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 3}};
    input.group_of = {{1, 1}, {2, 2}, {3, 3}};
    input.parent_of = {{1, 2}, {2, 1}, {3, 3}};
    const auto laid = tidy_layout(input);
    CHECK(laid.size() == 5);
}

TEST_CASE("a link from a grouped card to an outside one still orders columns") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 3}};
    input.group_of = {{2, 1}};
    input.parent_of = {{1, 0}};
    const auto laid = tidy_layout(input);
    CHECK(x_of(laid, 1) < x_of(laid, 2));
    CHECK(x_of(laid, 2) < x_of(laid, 3));
}

TEST_CASE("groups lay out top to bottom too, and an unknown group id is no group") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 3}};
    input.group_of = {{2, 1}, {3, 99}};
    input.parent_of = {{1, 0}};
    input.direction = TidyDirection::top_to_bottom;
    const auto laid = tidy_layout(input);
    CHECK(y_of(laid, 1) < y_of(laid, 2));
    CHECK(y_of(laid, 2) < y_of(laid, 3));
}

TEST_CASE("a group runs its own way inside a diagram that runs the other, and one inside it follows it") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 3}, {3, 4}, {4, 5}};
    input.group_of = {{2, 1}, {3, 2}, {4, 2}};
    input.parent_of = {{1, 0}, {2, 1}};
    input.direction = TidyDirection::top_to_bottom;
    input.direction_of = {{1, TidyDirection::left_to_right}};
    const auto laid = tidy_layout(input);
    CHECK(x_of(laid, 2) + CARD_W < x_of(laid, 3));   // in the group: a row
    CHECK(x_of(laid, 3) + CARD_W < x_of(laid, 4));   // and in the group inside it
    CHECK(y_of(laid, 3) == Approx(y_of(laid, 4)));
    const Box group = box_of(laid, {2, 3, 4});
    CHECK(box_of(laid, {1}).y1 + group_padding + group_title_band <= group.y0);   // around it: a column, clear of the frame
    CHECK(group.y1 + group_padding <= box_of(laid, {5}).y0);
}

TEST_CASE("a link's span puts its target further, and lines up cards of different depths") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 3}, {1, 4}};
    CHECK(x_of(tidy_layout(input), 4) == Approx(x_of(tidy_layout(input), 2)));
    input.links[2].span = 2;
    CHECK(x_of(tidy_layout(input), 4) == Approx(x_of(tidy_layout(input), 3)));
    input.links[2].span = -3;   // no less than one
    CHECK(x_of(tidy_layout(input), 4) == Approx(x_of(tidy_layout(input), 2)));
}

TEST_CASE("two columns side by side leave the labels between them their room, and only those two") {
    const auto label = [](float w, float h) { return Size{Width{w}, Height{h}}; };
    TidyInput input = five_cards();
    input.links = {{1, 2, 1, 1, label(200.f, 18.f)}, {2, 3, 1, 1, label(30.f, 18.f)}, {3, 4, 1, 3, label(200.f, 18.f)}};
    auto laid = tidy_layout(input);
    CHECK(x_of(laid, 2) - x_of(laid, 1) > CARD_W + 200.f);
    CHECK(x_of(laid, 3) - x_of(laid, 2) == Approx(CARD_W + 80.f));   // a short one has room enough
    CHECK(x_of(laid, 4) - x_of(laid, 3) == Approx(CARD_W + 3 * 80.f));   // one over several columns too

    input.direction = TidyDirection::top_to_bottom;   // there a label lies across its wire
    laid = tidy_layout(input);
    CHECK(y_of(laid, 2) - y_of(laid, 1) == Approx(CARD_H + 80.f));

    input.direction = TidyDirection::left_to_right;
    input.links = {{2, 1, 1, 1, label(200.f, 18.f)}, {1, 2}, {3, 4, 1, 1, label(1e6f, 18.f)}};
    laid = tidy_layout(input);
    CHECK(std::abs(x_of(laid, 2) - x_of(laid, 1)) > CARD_W + 200.f);   // of the one turned around too
    CHECK(x_of(laid, 4) - x_of(laid, 3) < CARD_W + 2 * max_label_room);
}

TEST_CASE("a span in a cycle ends, and holds for the link that is turned around") {
    TidyInput input = five_cards();
    input.links = {{1, 2}, {2, 1, 1, 3}};
    const auto laid = tidy_layout(input);
    CHECK(x_of(laid, 2) >= x_of(laid, 1) + 3 * 80.f);
}

TEST_CASE("a span out of all proportion is cut, not laid out") {
    TidyInput input = five_cards();
    input.links = {{1, 2, 1, std::numeric_limits<int>::max()}, {2, 3, 1, std::numeric_limits<int>::max()}, {3, 4, 1, std::numeric_limits<int>::min()}};
    const auto laid = tidy_layout(input);
    REQUIRE(laid.size() == 5);
    CHECK(x_of(laid, 2) - x_of(laid, 1) == Approx(static_cast<float>(max_span) * 80.f + CARD_W));
    CHECK(x_of(laid, 4) == Approx(x_of(laid, 3) + CARD_W + 80.f));
}

TEST_CASE("among dependencies the base that all use goes last, even when it is named first") {
    TidyInput input = five_cards();   // 1 is the base: it uses 3 once, and is used by all
    input.links = {{1, 3, 1}, {2, 1, 9}, {3, 1, 30}, {4, 1, 12}, {4, 3, 5}};
    input.dependencies = true;
    const auto laid = tidy_layout(input);
    CHECK(x_of(laid, 4) < x_of(laid, 3));
    CHECK(x_of(laid, 3) < x_of(laid, 1));
}
