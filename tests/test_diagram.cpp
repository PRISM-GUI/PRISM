// nodes::Diagram / vb.diagram: a read-only board of cards and links drawn by the node board's code.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/nodes/diagram.hpp>

#include <chrono>
#include <optional>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;
namespace nodes = prism::nodes;

namespace {

Point P(float x, float y) { return {X{x}, Y{y}}; }

struct Calls {
    nodes::Diagram diagram;
    nodes::CardId main = diagram.add({.title = "main", .subtitle = "app.py", .family = "function", .at = P(20, 20)});
    nodes::CardId parse = diagram.add({.title = "parse", .family = "function", .at = P(300, 20)});
    nodes::CardId load = diagram.add({.title = "load", .family = "function", .at = P(300, 120)});
    nodes::CardId run = diagram.add({.title = "run", .family = "function", .at = P(600, 70)});
    std::vector<nodes::CardId> clicked, activated;
    Calls() {
        diagram.on_click = [this](nodes::CardId id) { clicked.push_back(id); };
        diagram.on_activate = [this](nodes::CardId id) { activated.push_back(id); };
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(diagram); }
};

struct Fixture {
    Calls m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap;
    uint64_t v = 1;
    std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now();

    Fixture() {
        tree.set_clock([this] { return at; });
        snap = tree.build_snapshot(800, 600, 1);
    }
    void frame() { snap = tree.build_snapshot(800, 600, ++v); }
    void after(int ms) { at += std::chrono::milliseconds(ms); frame(); }

    template <typename Cmd>
    std::vector<Cmd> all() const {
        std::vector<Cmd> out;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* x = std::get_if<Cmd>(&c)) out.push_back(*x);
        return out;
    }
    std::optional<Point> text_at(std::string_view text) const {
        for (auto& t : all<TextCmd>()) if (t.text == text) return t.origin;
        return std::nullopt;
    }
    Point on_title(std::string_view text) const {
        const auto at = text_at(text);
        REQUIRE(at);
        return *at + Offset{DX{2.f}, DY{2.f}};
    }
    void click(Point at, std::uint8_t clicks = 1) {
        route_event(tree, snap.get(), MouseButton{at, buttons::left, true, 0, clicks});
        frame();
        route_event(tree, snap.get(), MouseButton{at, buttons::left, false, 0, clicks});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
};

} // namespace

TEST_CASE("two cards linked both ways build, lay out and draw both wires") {
    struct Pair {
        nodes::Diagram d;
        nodes::CardId a = d.add({.title = "a", .at = P(20, 20)});
        nodes::CardId b = d.add({.title = "b", .at = P(300, 20)});
        Pair() { d.link(a, b); d.link(b, a); }
        void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    WidgetTree tree{m};
    const auto snap = tree.build_snapshot(800, 600, 1);
    std::size_t wires = 0;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands) wires += std::holds_alternative<Polyline>(c);
    CHECK(wires == 2);
    CHECK(m.d.cards().size() == 2);
}

TEST_CASE("three callers into one card each draw a wire ending on its left edge") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.run);
    f.m.diagram.link(f.m.parse, f.m.run);
    f.m.diagram.link(f.m.load, f.m.run);
    f.frame();
    const auto wires = f.all<Polyline>();
    REQUIRE(wires.size() == 3);
    const float left = wires[0].points.back().x.raw();
    for (const auto& w : wires) CHECK(w.points.back().x.raw() == doctest::Approx(left));
    CHECK(wires[0].points.back().y.raw() != doctest::Approx(wires[1].points.back().y.raw()));
}

TEST_CASE("a self-link is kept and not drawn") {
    Fixture f;
    f.m.diagram.link(f.m.load, f.m.load);
    f.frame();
    CHECK(f.all<Polyline>().empty());
}

TEST_CASE("a click on a card calls on_click with its id; a double click calls on_activate") {
    Fixture f;
    f.click(f.on_title("parse"));
    CHECK(f.m.clicked == std::vector{f.m.parse});
    CHECK(f.m.activated.empty());
    f.click(f.on_title("run"), 2);
    CHECK(f.m.activated == std::vector{f.m.run});
}

TEST_CASE("Enter activates the selected card") {
    Fixture f;
    f.click(f.on_title("load"));
    f.key(keys::enter);
    CHECK(f.m.activated == std::vector{f.m.load});
}

TEST_CASE("tidy puts a pinned card's caller to its left") {
    Fixture f;
    f.m.diagram.link(f.m.run, f.m.main);
    f.m.diagram.link(f.m.main, f.m.parse);
    f.m.diagram.tidy({{f.m.main, 0}});
    f.frame();
    f.after(100);
    f.after(300);
    f.after(1);
    const auto x = [&](nodes::CardId id) { return f.m.diagram.position(id).x.raw(); };
    CHECK(x(f.m.run) < x(f.m.main));
    CHECK(x(f.m.main) < x(f.m.parse));
}

TEST_CASE("clear empties the diagram and the board redraws empty") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.parse);
    f.frame();
    REQUIRE(f.text_at("main"));
    f.m.diagram.clear();
    f.frame();
    CHECK(f.m.diagram.cards().empty());
    CHECK_FALSE(f.text_at("main"));
    CHECK(f.all<Polyline>().empty());
}

TEST_CASE("Delete on a selected card removes nothing") {
    Fixture f;
    f.click(f.on_title("main"));
    f.key(keys::delete_);
    CHECK(f.m.diagram.cards().size() == 4);
    CHECK(f.text_at("main"));
}
