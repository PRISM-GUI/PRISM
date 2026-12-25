// nodes::Diagram / vb.diagram: a read-only board of cards and links drawn by the node board's code.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/nodes/diagram.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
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
    void move(Point p) { route_event(tree, snap.get(), MouseMove{p}); }
    bool overlay_has(std::string_view text) const {
        for (auto& c : snap->overlay.commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
    // A card container's drawn rect, found by the tooltip set on it.
    std::optional<Rect> rect_of(std::string_view tip) const {
        for (auto& [id, r] : snap->geometry)
            if (tree.tooltip_of(id) == tip) return r;
        return std::nullopt;
    }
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
        for (auto& c : dl->commands) wires += std::holds_alternative<prism::render::Polyline>(c);
    CHECK(wires == 2);
    CHECK(m.d.cards().size() == 2);
}

TEST_CASE("three callers into one card each draw a wire ending on its left edge") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.run);
    f.m.diagram.link(f.m.parse, f.m.run);
    f.m.diagram.link(f.m.load, f.m.run);
    f.frame();
    const auto wires = f.all<prism::render::Polyline>();
    REQUIRE(wires.size() == 3);
    const float left = wires[0].points.back().x.raw();
    for (const auto& w : wires) CHECK(w.points.back().x.raw() == doctest::Approx(left));
    CHECK(wires[0].points.back().y.raw() != doctest::Approx(wires[1].points.back().y.raw()));
}

TEST_CASE("connect adds a new link each time, even for the same pair") {
    Fixture f;
    auto& d = f.m.diagram;
    const auto x = d.connect(f.m.main, f.m.parse);
    const auto y = d.connect(f.m.main, f.m.parse);
    const auto z = d.connect(f.m.parse, f.m.main);
    CHECK(d.links_between(f.m.main, f.m.parse) == std::vector<nodes::LinkId>{x, y});
    CHECK(d.links_between(f.m.parse, f.m.main) == std::vector<nodes::LinkId>{z});
    CHECK(std::set<nodes::LinkId>{x, y, z}.size() == 3);
    CHECK(x != 0);
    CHECK(d.connect(f.m.main, 999) == 0);
    CHECK_THROWS_AS(d.link_options(999), std::out_of_range);
}

TEST_CASE("link keeps one link per pair beside connected ones") {
    Fixture f;
    auto& d = f.m.diagram;
    const auto c = d.connect(f.m.main, f.m.parse, {.label = "x"});
    d.link(f.m.main, f.m.parse, 3);
    d.link(f.m.main, f.m.parse, 3);
    CHECK(d.weight(f.m.main, f.m.parse) == 3);
    CHECK(d.links_between(f.m.main, f.m.parse).size() == 2);
    CHECK(d.link_options(c).label == "x");
}

TEST_CASE("parallel links draw as separate wires that do not overlap") {
    Fixture f;
    f.m.diagram.connect(f.m.main, f.m.parse);
    f.m.diagram.connect(f.m.main, f.m.parse);
    f.frame();
    const auto wires = f.all<prism::render::Polyline>();
    REQUIRE(wires.size() == 2);
    const auto mid = [](const prism::render::Polyline& w) { return w.points[w.points.size() / 2]; };
    CHECK(std::abs(mid(wires[0]).y.raw() - mid(wires[1]).y.raw()) > 4.f);
}

TEST_CASE("a self-link is kept and not drawn") {
    Fixture f;
    f.m.diagram.link(f.m.load, f.m.load);
    f.frame();
    CHECK(f.all<prism::render::Polyline>().empty());
}

TEST_CASE("a link of connect() from a card to itself, and one that goes back, run beside the cards") {
    Fixture f;
    f.m.diagram.connect(f.m.load, f.m.load, {.label = "retry"});
    f.m.diagram.connect(f.m.run, f.m.main, {.label = "again"});
    f.frame();
    CHECK(f.all<prism::render::Polyline>().size() == 2);
    const Point load = *f.text_at("load"), run = *f.text_at("run");
    CHECK(f.text_at("retry")->y > load.y);
    CHECK(f.text_at("again")->y > run.y);
    std::optional<nodes::LinkId> pressed;
    f.m.diagram.on_link_click = [&](nodes::LinkId id) { pressed = id; };
    f.click(f.on_title("again"));
    CHECK(pressed == f.m.diagram.links_between(f.m.run, f.m.main).front());
}

TEST_CASE("the labels of links that cross, or run close, do not cover each other") {
    struct Crossing {
        nodes::Diagram d;
        Crossing() {
            const auto a = d.add({.title = "a", .at = P(20, 20)}), b = d.add({.title = "b", .at = P(20, 140)});
            const auto c = d.add({.title = "c", .at = P(500, 20)}), e = d.add({.title = "e", .at = P(500, 140)});
            d.connect(a, e, {.label = "from a to e"});
            d.connect(b, c, {.label = "from b to c"});
            d.connect(a, c, {.label = "along the top"});
            d.connect(b, e, {.label = "along the bottom"});
        }
        void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    WidgetTree tree{m};
    const auto snap = tree.build_snapshot(800, 600, 1);
    const std::set<std::string> labels{"from a to e", "from b to c", "along the top", "along the bottom"};
    std::vector<Rect> pills;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && labels.contains(t->text))
                pills.push_back({t->origin, {Width{ui::text_width(nullptr, t->text, t->size)}, Height{t->size}}});
    REQUIRE(pills.size() == 4);
    for (std::size_t i = 0; i < pills.size(); ++i)
        for (std::size_t j = 0; j < i; ++j) {
            CAPTURE(i);
            CAPTURE(j);
            const auto &p = pills[i], &q = pills[j];
            const bool apart = p.origin.x.raw() >= q.origin.x.raw() + q.extent.w.raw() || q.origin.x.raw() >= p.origin.x.raw() + p.extent.w.raw() ||
                               p.origin.y.raw() >= q.origin.y.raw() + q.extent.h.raw() || q.origin.y.raw() >= p.origin.y.raw() + p.extent.h.raw();
            CHECK(apart);
        }
}

TEST_CASE("a label does not sit on another link's wire") {
    struct Close {
        nodes::Diagram d;
        nodes::LinkId top = 0, under = 0;
        Close() {
            const auto a = d.add({.title = "a", .at = P(20, 60)}), b = d.add({.title = "b", .at = P(20, 88)});
            const auto c = d.add({.title = "c", .at = P(500, 20)}), e = d.add({.title = "e", .at = P(500, 140)});
            top = d.connect(a, c, {});
            under = d.connect(b, e, {.label = "mine"});
        }
        void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    WidgetTree tree{m};
    const auto snap = tree.build_snapshot(800, 600, 1);
    std::vector<prism::render::Polyline> wires;
    std::optional<TextCmd> label;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands) {
            if (auto* w = std::get_if<prism::render::Polyline>(&c)) wires.push_back(*w);
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == "mine") label = *t;
        }
    REQUIRE(wires.size() == 2);
    REQUIRE(label);
    const float right = label->origin.x.raw() + ui::text_width(nullptr, "mine", label->size);
    for (const Point p : wires[0].points)
        CHECK_FALSE((p.x.raw() > label->origin.x.raw() && p.x.raw() < right && p.y.raw() > label->origin.y.raw() && p.y.raw() < label->origin.y.raw() + label->size));
}

TEST_CASE("a fit shows a loop's lane and its label") {
    Fixture f;
    f.m.diagram.connect(f.m.run, f.m.main, {.label = "again"});
    f.m.diagram.request_fit();
    for (int i = 0; i < 5; ++i) f.frame();
    const auto at = f.text_at("again");
    REQUIRE(at);
    CHECK(at->y.raw() > 0.f);
    CHECK(at->y.raw() < 600.f);
    for (const auto& w : f.all<prism::render::Polyline>())
        for (const Point p : w.points) CHECK((p.y.raw() > 0.f && p.y.raw() < 600.f));
}

TEST_CASE("a click on a card calls on_click with its id; a double click calls on_activate") {
    Fixture f;
    f.click(f.on_title("parse"));
    CHECK(f.m.clicked == std::vector{f.m.parse});
    CHECK(f.m.activated.empty());
    f.click(f.on_title("run"), 2);
    CHECK(f.m.activated == std::vector{f.m.run});
}

TEST_CASE("rebuilding the diagram inside on_activate is safe, and a new card then clicks") {
    Fixture f;
    nodes::CardId fresh = 0;
    f.m.diagram.on_activate = [&](nodes::CardId) {
        f.m.diagram.clear();
        fresh = f.m.diagram.add({.title = "fresh", .at = P(20, 20)});
        f.m.diagram.tidy();
        f.m.diagram.on_activate = [](nodes::CardId) {};
        f.m.diagram.on_click = [&](nodes::CardId id) { f.m.clicked.push_back(id); };
    };
    f.click(f.on_title("run"), 2);
    f.frame();
    f.after(400);
    f.click(f.on_title("fresh"));
    CHECK(f.m.clicked == std::vector{fresh});
}

TEST_CASE("clear inside on_click, and Enter with on_activate rebuilding, do not touch a gone card") {
    Fixture f;
    f.m.diagram.on_click = [&](nodes::CardId) { f.m.diagram.clear(); f.m.diagram.on_click = nullptr; };
    f.click(f.on_title("load"));
    f.after(10);
    CHECK(f.m.diagram.cards().empty());

    Fixture g;
    g.m.diagram.on_activate = [&](nodes::CardId) { g.m.diagram.clear(); g.m.diagram.on_activate = nullptr; };
    g.click(g.on_title("main"));
    g.key(keys::enter);
    g.after(10);
    CHECK(g.m.diagram.cards().empty());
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
    CHECK(f.all<prism::render::Polyline>().empty());
}

TEST_CASE("Delete on a selected card removes nothing") {
    Fixture f;
    f.click(f.on_title("main"));
    f.key(keys::delete_);
    CHECK(f.m.diagram.cards().size() == 4);
    CHECK(f.text_at("main"));
}

TEST_CASE("a link draws an arrowhead whose tip is the wire's target end, backward links too") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.parse);
    f.m.diagram.link(f.m.run, f.m.main);
    f.frame();
    const auto wires = f.all<prism::render::Polyline>();
    const auto heads = f.all<FilledPolygon>();
    REQUIRE(wires.size() == 2);
    for (const auto& w : wires) {
        const Point tip = w.points.back();
        const bool has_head = std::ranges::any_of(heads, [&](const FilledPolygon& h) {
            return h.points.size() == 3 && std::ranges::any_of(h.points, [&](Point p) {
                return p.x.raw() == doctest::Approx(tip.x.raw()) && p.y.raw() == doctest::Approx(tip.y.raw());
            });
        });
        CHECK(has_head);
    }
}

TEST_CASE("of two callers the upper card meets the upper slot, whatever the link order") {
    Fixture f;
    f.m.diagram.link(f.m.load, f.m.run);    // the lower caller first
    f.m.diagram.link(f.m.parse, f.m.run);
    f.frame();
    const auto wires = f.all<prism::render::Polyline>();
    REQUIRE(wires.size() == 2);
    const auto& from_load = wires[0];
    const auto& from_parse = wires[1];
    REQUIRE(from_load.points.front().y.raw() > from_parse.points.front().y.raw());
    CHECK(from_parse.points.back().y.raw() < from_load.points.back().y.raw());
}

TEST_CASE("a link to an unknown card changes nothing") {
    Fixture f;
    f.m.diagram.link(f.m.main, 999);
    f.m.diagram.link(999, f.m.main);
    f.frame();
    CHECK(f.all<prism::render::Polyline>().empty());
    f.m.diagram.link(f.m.main, f.m.parse);
    f.frame();
    CHECK(f.all<prism::render::Polyline>().size() == 1);
}

TEST_CASE("a card moved by hand stays where it was put until the next tidy") {
    Fixture f;
    const Point start = f.m.diagram.position(f.m.parse);
    const Point grab = f.on_title("parse");
    route_event(f.tree, f.snap.get(), MouseButton{grab, buttons::left, true});
    f.frame();
    route_event(f.tree, f.snap.get(), MouseMove{grab + Offset{DX{40.f}, DY{30.f}}, 1, 1});
    f.frame();
    route_event(f.tree, f.snap.get(), MouseButton{grab + Offset{DX{40.f}, DY{30.f}}, buttons::left, false});
    f.frame();
    const Point moved = f.m.diagram.position(f.m.parse);
    CHECK(moved.x.raw() > start.x.raw());
    f.after(500);
    CHECK(f.m.diagram.position(f.m.parse).x.raw() == doctest::Approx(moved.x.raw()));
    f.m.diagram.tidy();
    f.frame();
    f.after(100);
    f.after(300);
    f.after(1);
    CHECK(f.m.diagram.position(f.m.parse).x.raw() != doctest::Approx(moved.x.raw()));
}

TEST_CASE("tidy with no pins on a cycle ends and places both cards apart") {
    Fixture f;
    f.m.diagram.link(f.m.parse, f.m.load);
    f.m.diagram.link(f.m.load, f.m.parse);
    f.m.diagram.tidy();
    f.frame();
    f.after(100);
    f.after(300);
    f.after(1);
    const Point a = f.m.diagram.position(f.m.parse), b = f.m.diagram.position(f.m.load);
    CHECK((a.x.raw() != doctest::Approx(b.x.raw()) || a.y.raw() != doctest::Approx(b.y.raw())));
    if (const auto wake = f.tree.next_wake()) f.tree.tick(*wake);
    f.after(300);
    CHECK_FALSE(f.tree.next_wake());
}

TEST_CASE("tidy wraps a long column of unlinked cards into side-by-side columns") {
    Fixture f;
    std::vector<nodes::CardId> files;
    for (int i = 0; i < 24; ++i)
        files.push_back(f.m.diagram.add({.title = "file" + std::to_string(i), .at = P(20, 20)}));
    f.m.diagram.tidy();
    f.frame();
    f.after(100);
    f.after(300);
    f.after(1);
    std::set<float> xs;
    float bottom = 0.f;
    for (const auto id : files) {
        xs.insert(f.m.diagram.position(id).x.raw());
        bottom = std::max(bottom, f.m.diagram.position(id).y.raw());
    }
    CHECK(xs.size() > 1);
    CHECK(bottom < 24.f * 40.f);   // one column of 24 cards would be taller than this
}

TEST_CASE("tooltip: a resting pointer on a card shows its tooltip; off a card, none") {
    Fixture f;
    f.m.diagram.add({.title = "tipped", .at = P(20, 450), .tooltip = "CARD TIP"});
    f.frame();
    f.move(f.on_title("tipped"));
    f.frame();
    CHECK_FALSE(f.overlay_has("CARD TIP"));   // not yet
    auto due = f.tree.tooltip_wake();
    REQUIRE(due);
    f.tree.tick_tooltip(*due);
    f.frame();
    CHECK(f.overlay_has("CARD TIP"));
    // Leaving the card (onto the empty board) hides it.
    f.move(P(750, 550));
    f.frame();
    CHECK_FALSE(f.overlay_has("CARD TIP"));
}

TEST_CASE("a card without a subtitle draws header-only, shorter than one with a subtitle") {
    Fixture f;
    f.m.diagram.add({.title = "with", .subtitle = "a long subtitle line", .at = P(20, 450), .tooltip = "WS"});
    f.m.diagram.add({.title = "none", .at = P(420, 450), .tooltip = "NS"});
    f.frame();
    auto with_sub = f.rect_of("WS");
    auto no_sub = f.rect_of("NS");
    REQUIRE(with_sub);
    REQUIRE(no_sub);
    CHECK(no_sub->extent.h.raw() < with_sub->extent.h.raw());
}

TEST_CASE("a link carries a weight: stored, replaced on relink, clamped to 1, zero when unlinked") {
    nodes::Diagram d;
    const auto a = d.add({.title = "a", .at = P(20, 20)});
    const auto b = d.add({.title = "b", .at = P(300, 20)});
    CHECK(d.weight(a, b) == 0);
    d.link(a, b);
    CHECK(d.weight(a, b) == 1);   // the default
    d.link(a, b, 5);
    CHECK(d.weight(a, b) == 5);
    d.link(a, b, 2);              // relinking replaces the weight, it is still one link
    CHECK(d.weight(a, b) == 2);
    d.link(a, b, -3);
    CHECK(d.weight(a, b) == 1);   // under 1 is stored as 1
    CHECK(d.weight(b, a) == 0);   // the other way round is not linked
}

TEST_CASE("a heavy link draws thicker than a light one, and relinking keeps one wire") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.parse, 16);
    f.m.diagram.link(f.m.load, f.m.run);
    f.frame();
    std::vector<float> widths;
    for (const auto& w : f.all<prism::render::Polyline>()) widths.push_back(w.thickness);
    std::sort(widths.begin(), widths.end());
    CHECK(widths == std::vector<float>{2.f, 4.f});   // weight 1 (the thin wire), weight 16 at 2x the base
    f.m.diagram.link(f.m.load, f.m.run, 4);          // relink: replace the weight, not the wire
    f.frame();
    widths.clear();
    for (const auto& w : f.all<prism::render::Polyline>()) widths.push_back(w.thickness);
    std::sort(widths.begin(), widths.end());
    CHECK(widths == std::vector<float>{3.f, 4.f});
}

TEST_CASE("zoomed in, a heavy link's arrowhead keeps its size next to the stroke") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.parse, 16);
    f.frame();
    for (int i = 0; i < 5; ++i) {   // Ctrl+wheel over empty board: zoom in about 1.6x
        route_event(f.tree, f.snap.get(), MouseScroll{P(150, 450), DX{0.f}, DY{1.f}, mods::ctrl});
        f.frame();
    }
    const auto wires = f.all<prism::render::Polyline>();
    const auto heads = f.all<FilledPolygon>();
    REQUIRE(wires.size() == 1);
    REQUIRE(heads.size() == 1);
    REQUIRE(wires[0].thickness > 4.f * 1.5f);   // really zoomed in
    const Point a = heads[0].points[1], b = heads[0].points[2];
    const float half = std::hypot(a.x.raw() - b.x.raw(), a.y.raw() - b.y.raw()) / 2.f;
    CHECK(half == doctest::Approx(1.5f * wires[0].thickness));   // as at zoom 1: 6 next to a 4 px stroke
}

namespace {

struct Linked {
    nodes::Diagram d;
    nodes::CardId a = d.add({.title = "a", .at = P(20, 20), .tooltip = "card a"});
    nodes::CardId b = d.add({.title = "b", .at = P(300, 20), .tooltip = "card b"});
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
};

struct LinkedFixture {
    Linked m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(800, 600, 1);
    template <typename Cmd>
    std::vector<Cmd> all() const {
        std::vector<Cmd> out;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* x = std::get_if<Cmd>(&c)) out.push_back(*x);
        return out;
    }
    void redraw() { snap = tree.build_snapshot(800, 600, 2); }
};

bool overlaps(Rect a, Rect b) {
    return a.origin.x.raw() < b.origin.x.raw() + b.extent.w.raw() && b.origin.x.raw() < a.origin.x.raw() + a.extent.w.raw() &&
           a.origin.y.raw() < b.origin.y.raw() + b.extent.h.raw() && b.origin.y.raw() < a.origin.y.raw() + a.extent.h.raw();
}

bool contains(Rect r, Point p) {
    return p.x.raw() >= r.origin.x.raw() && p.x.raw() <= r.origin.x.raw() + r.extent.w.raw() &&
           p.y.raw() >= r.origin.y.raw() && p.y.raw() <= r.origin.y.raw() + r.extent.h.raw();
}

float dist(Point a, Point b) { return std::hypot(b.x.raw() - a.x.raw(), b.y.raw() - a.y.raw()); }

// The pill behind a label: the smallest plain rect in the card colour that holds the text's origin.
template <class F>
std::optional<Rect> pill_behind(const F& f, const std::string& text) {
    const auto texts = f.template all<TextCmd>();
    const auto label = std::ranges::find(texts, text, &TextCmd::text);
    if (label == texts.end()) return std::nullopt;
    const Color card = f.tree.theme().surface;
    std::optional<Rect> best;
    for (const auto& r : f.template all<RoundedRect>()) {
        const bool plain = r.thickness == 0.f && r.color.r == card.r && r.color.g == card.g && r.color.b == card.b;
        if (plain && contains(r.rect, label->origin) &&
            (!best || r.rect.extent.w.raw() * r.rect.extent.h.raw() < best->extent.w.raw() * best->extent.h.raw()))
            best = r.rect;
    }
    return best;
}

} // namespace

TEST_CASE("a dashed link draws as several short polylines") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.style = nodes::LinkStyle::dashed});
    f.redraw();
    const auto dashes = f.all<render::Polyline>();
    CHECK(dashes.size() > 3);
    for (const auto& dash : dashes) {
        float len = 0.f;
        for (std::size_t i = 1; i < dash.points.size(); ++i)
            len += std::hypot(dash.points[i].x.raw() - dash.points[i - 1].x.raw(),
                              dash.points[i].y.raw() - dash.points[i - 1].y.raw());
        CHECK(len < 12.f);
    }
}

TEST_CASE("a thick link draws at twice the stroke of a solid one") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.style = nodes::LinkStyle::thick});
    f.redraw();
    const auto wires = f.all<render::Polyline>();
    REQUIRE(wires.size() == 1);
    CHECK(wires[0].thickness == doctest::Approx(4.f));
}

TEST_CASE("a triangle head draws an outline whose tip is the target end") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b);
    f.redraw();
    const auto arrow = f.all<FilledPolygon>();
    REQUIRE(arrow.size() == 1);
    f.m.d.connect(f.m.a, f.m.b, {.head = nodes::LinkHead::triangle});
    f.redraw();
    const auto fills = f.all<FilledPolygon>();
    REQUIRE(fills.size() == 2);   // the arrow of the first link, the triangle's background
    bool outlined = false;
    for (const auto& p : f.all<render::Polyline>())
        outlined |= p.points.size() == 4 && p.points.front() == p.points.back() &&
                    std::ranges::any_of(fills, [&](const FilledPolygon& g) { return g.points.front() == p.points.front(); });
    CHECK(outlined);
}

TEST_CASE("a none head draws no polygon") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.head = nodes::LinkHead::none});
    f.redraw();
    CHECK(f.all<FilledPolygon>().empty());
    CHECK(f.all<render::Polyline>().size() == 1);
}

TEST_CASE("a diamond head is filled and an open diamond is an outline") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.head = nodes::LinkHead::diamond});
    f.redraw();
    REQUIRE(f.all<FilledPolygon>().size() == 1);
    CHECK(f.all<FilledPolygon>()[0].points.size() == 4);
    CHECK(f.all<render::Polyline>().size() == 1);
    f.m.d.connect(f.m.b, f.m.a, {.head = nodes::LinkHead::open_diamond});
    f.redraw();
    CHECK(f.all<FilledPolygon>().size() == 2);
    CHECK(f.all<render::Polyline>().size() == 3);   // two wires and the open diamond's outline
}

TEST_CASE("a label draws its text near the middle of its wire, clear of both cards") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.label = "extends"});
    f.redraw();
    const auto texts = f.all<TextCmd>();
    const auto label = std::ranges::find(texts, std::string("extends"), &TextCmd::text);
    REQUIRE(label != texts.end());
    const float width = ui::text_width(nullptr, "extends", label->size);
    const Rect text{label->origin, Size{Width{width}, Height{label->size}}};
    for (const auto& [id, r] : f.snap->geometry)
        if (f.tree.tooltip_of(id) == "card a" || f.tree.tooltip_of(id) == "card b") CHECK_FALSE(overlaps(text, r));
    const float mid_x = label->origin.x.raw() + width / 2.f;
    CHECK(mid_x > 150.f);
    CHECK(mid_x < 400.f);
}

TEST_CASE("a diamond head is widest half way along its length, and its wire ends at the diamond's back") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.head = nodes::LinkHead::diamond});
    f.redraw();
    const auto heads = f.all<FilledPolygon>();
    REQUIRE(heads.size() == 1);
    const auto pts = heads[0].points;
    REQUIRE(pts.size() == 4);
    const Point tip = pts[0];
    const auto farthest = std::ranges::max_element(pts, {}, [&](Point p) { return dist(tip, p); });
    const Point back = *farthest;
    const float length = dist(tip, back);
    CHECK(length >= 14.f);
    std::vector<Point> sides;
    for (const Point p : pts)
        if (p != tip && p != back) sides.push_back(p);
    REQUIRE(sides.size() == 2);
    CHECK(dist(sides[0], sides[1]) >= 10.f);
    for (const Point s : sides) {
        const float ux = (back.x.raw() - tip.x.raw()) / length, uy = (back.y.raw() - tip.y.raw()) / length;
        const float at = (s.x.raw() - tip.x.raw()) * ux + (s.y.raw() - tip.y.raw()) * uy;
        CHECK(at / length > 0.4f);
        CHECK(at / length < 0.6f);
    }
    const auto wire = f.all<render::Polyline>();
    REQUIRE(wire.size() == 1);
    CHECK(dist(wire[0].points.back(), back) < 1.f);
}

TEST_CASE("the labels of two parallel links do not cover each other or the other wire") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b, {.label = "alpha label"});
    f.m.d.connect(f.m.a, f.m.b, {.label = "beta label"});
    f.redraw();
    const auto first = pill_behind(f, "alpha label"), second = pill_behind(f, "beta label");
    REQUIRE(first);
    REQUIRE(second);
    CHECK_FALSE(overlaps(*first, *second));
    const auto wires = f.all<render::Polyline>();
    REQUIRE(wires.size() == 2);
    for (const Point p : wires[1].points) CHECK_FALSE(contains(*first, p));
    for (const Point p : wires[0].points) CHECK_FALSE(contains(*second, p));
}

TEST_CASE("the labels of two parallel links top to bottom do not cover each other or the other wire") {
    LinkedFixture f;
    f.m.d.set_direction(nodes::TidyDirection::top_to_bottom);
    f.m.d.add({.title = "c", .at = P(20, 230), .tooltip = "card c"});
    const auto c = f.m.d.cards().back();
    f.m.d.connect(f.m.a, c, {.label = "a rather long label"});
    f.m.d.connect(f.m.a, c, {.label = "another long label"});
    f.redraw();
    const auto first = pill_behind(f, "a rather long label"), second = pill_behind(f, "another long label");
    REQUIRE(first);
    REQUIRE(second);
    CHECK_FALSE(overlaps(*first, *second));
    const auto wires = f.all<render::Polyline>();
    REQUIRE(wires.size() == 2);
    for (const Point p : wires[1].points) CHECK_FALSE(contains(*first, p));
    for (const Point p : wires[0].points) CHECK_FALSE(contains(*second, p));
}

TEST_CASE("a click on a link's label selects the link") {
    Fixture f;
    const auto id = f.m.diagram.connect(f.m.main, f.m.run, {.label = "calls"});
    f.frame();
    std::vector<nodes::LinkId> got;
    f.m.diagram.on_link_click = [&](nodes::LinkId l) { got.push_back(l); };
    const auto pill = pill_behind(f, "calls");
    REQUIRE(pill);
    const Point middle = pill->origin + Offset{DX{pill->extent.w.raw() / 2.f}, DY{pill->extent.h.raw() / 2.f}};
    f.click(middle);
    CHECK(got == std::vector{id});
    CHECK(f.m.diagram.selected_link() == id);
}

namespace {

struct WithMenu {
    nodes::Diagram diagram;
    core::Field<ui::ContextMenu> menu{{.items = {{"Open"}}}};
    nodes::CardId a = 0, b = 0;
    std::vector<std::optional<nodes::CardId>> chosen_when_opened;
    int clicks = 0;

    WithMenu() {
        a = diagram.add({.title = "first", .at = P(40, 40)});
        b = diagram.add({.title = "second", .at = P(400, 300)});
        diagram.on_click = [this](nodes::CardId) { ++clicks; };
    }
    core::Connection opened = ui::on_open(menu, [this] {
        chosen_when_opened.push_back(diagram.selected_card());
        return std::vector<ui::MenuItem>{{"Open"}};
    });
    void view(WidgetTree::ViewBuilder& vb) { vb.vstack([&] { vb.diagram(diagram); vb.context_menu(menu); }); }
};

}   // namespace

TEST_CASE("a right click chooses the link under it, and elsewhere keeps what was chosen") {
    Fixture f;
    const auto id = f.m.diagram.connect(f.m.main, f.m.run, {.label = "calls"});
    f.frame();
    const auto pill = pill_behind(f, "calls");
    REQUIRE(pill);
    const Point middle = pill->origin + Offset{DX{pill->extent.w.raw() / 2.f}, DY{pill->extent.h.raw() / 2.f}};
    route_event(f.tree, f.snap.get(), MouseButton{middle, buttons::right, true, 0, 1});
    f.frame();
    CHECK(f.m.diagram.selected_link() == id);
    CHECK_FALSE(f.m.diagram.selected_card());
    route_event(f.tree, f.snap.get(), MouseButton{P(790, 590), buttons::right, true, 0, 1});
    f.frame();
    CHECK(f.m.diagram.selected_link() == id);
}

TEST_CASE("a right click chooses the card under it before the menu opens, and is no click") {
    WithMenu m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(800, 600, 1);
    const auto on = [&](std::string_view title) {
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == title) return t->origin + Offset{DX{2.f}, DY{2.f}};
        FAIL("no such card");
        return Point{};
    };
    route_event(tree, snap.get(), MouseButton{on("second"), buttons::right, true, 0, 1});
    snap = tree.build_snapshot(800, 600, 2);
    CHECK(m.diagram.selected_card() == m.b);
    REQUIRE(m.chosen_when_opened.size() == 1);
    CHECK(m.chosen_when_opened.front() == m.b);
    CHECK(m.clicks == 0);
}

// The board's plumbing is not the app's: no mutable graph (ports, wiring, removal), no firing the callbacks.
template <class D> concept ExposesGraph = requires(D& d) { d.graph(); };
template <class D> concept ExposesLinks = requires(D& d) { d.links(); };
template <class D> concept ExposesTidyPlaces = requires(D& d) { d.tidy_places({}, {}); };
template <class D> concept FiresPressed = requires(D& d) { d.pressed(nodes::CardId{}, 1); };
template <class D> concept FiresActivate = requires(D& d) { d.activate(nodes::CardId{}); };
static_assert(!ExposesGraph<nodes::Diagram>);
static_assert(!ExposesLinks<nodes::Diagram>);
static_assert(!ExposesTidyPlaces<nodes::Diagram>);
static_assert(!FiresPressed<nodes::Diagram>);
static_assert(!FiresActivate<nodes::Diagram>);

TEST_CASE("a card's lines show under its subtitle and make it taller") {
    Fixture f;
    f.m.diagram.add({.title = "plain", .subtitle = "sub", .at = P(20, 450), .tooltip = "PL"});
    f.m.diagram.add({.title = "rich", .subtitle = "sub", .at = P(420, 450), .tooltip = "RL",
                     .lines = {"first line", "second line"}});
    f.frame();
    const auto plain = f.rect_of("PL");
    const auto rich = f.rect_of("RL");
    REQUIRE(plain);
    REQUIRE(rich);
    CHECK(rich->extent.h.raw() > plain->extent.h.raw());
    const auto first = f.text_at("first line");
    const auto second = f.text_at("second line");
    REQUIRE(first);
    REQUIRE(second);
    CHECK(second->y.raw() > first->y.raw());
}

TEST_CASE("a flagged link draws in the theme's error colour; a muted one fainter than a normal one") {
    LinkedFixture f;
    const auto id = f.m.d.connect(f.m.a, f.m.b);
    f.redraw();
    const auto normal = f.all<render::Polyline>();
    REQUIRE(normal.size() == 1);
    f.m.d.set_link_emphasis(id, nodes::Emphasis::flagged);
    f.redraw();
    const auto flagged = f.all<render::Polyline>();
    REQUIRE(flagged.size() == 1);
    const Color error = f.tree.theme().error;
    CHECK(flagged[0].color.r == error.r);
    CHECK(flagged[0].color.g == error.g);
    CHECK(flagged[0].color.b == error.b);
    CHECK(f.all<FilledPolygon>()[0].color.r == error.r);
    f.m.d.set_link_emphasis(id, nodes::Emphasis::muted);
    f.redraw();
    const auto muted = f.all<render::Polyline>();
    REQUIRE(muted.size() == 1);
    CHECK(muted[0].color.a < normal[0].color.a);
    CHECK(muted[0].color.a == doctest::Approx(0.45 * 255).epsilon(0.05));
    const Color faint = f.tree.theme().text_muted;
    CHECK(muted[0].color.r == faint.r);
    CHECK(muted[0].color.b == faint.b);
    f.m.d.set_link_emphasis(9999, nodes::Emphasis::flagged);   // unknown: ignored
    f.m.d.connect(f.m.a, f.m.b, {.label = "lbl", .emphasis = nodes::Emphasis::muted});
    f.redraw();
    for (const auto& t : f.all<TextCmd>())
        if (t.text == "lbl") CHECK((t.color.r == faint.r && t.color.b == faint.b && t.color.a == faint.a));   // to be read
    const auto pill = pill_behind(f, "lbl");
    REQUIRE(pill);
    for (const auto& r : f.all<RoundedRect>())
        if (r.rect.origin == pill->origin && r.thickness == 0.f) CHECK(r.color.a == f.tree.theme().surface.a);
}

TEST_CASE("a flagged card tints its header with the error colour; a muted one is veiled") {
    LinkedFixture f;
    const Color error = f.tree.theme().error;
    const auto tinted = [&] {
        const auto is_error = [&](Color c) { return c.r == error.r && c.g == error.g && c.b == error.b; };
        return std::ranges::count_if(f.all<RoundedRect>(), [&](const RoundedRect& r) { return r.thickness == 0.f && is_error(r.color); }) +
               std::ranges::count_if(f.all<FilledPolygon>(), [&](const FilledPolygon& p) { return is_error(p.color); });
    };
    const auto veils = [&] {
        return std::ranges::count_if(f.all<RoundedRect>(), [&](const RoundedRect& r) {
            return r.thickness == 0.f && r.color.r == f.tree.theme().node_board_bg.r &&
                   r.color.b == f.tree.theme().node_board_bg.b && r.color.a > 0 && r.color.a < 255;
        });
    };
    const auto before = tinted();
    const auto veils_before = veils();
    f.m.d.set_card_emphasis(f.m.a, nodes::Emphasis::flagged);
    f.redraw();
    CHECK(tinted() == before + 1);   // one shape: translucent tints must not overlap into two tones
    f.m.d.set_card_emphasis(f.m.a, nodes::Emphasis::muted);
    f.redraw();
    CHECK(tinted() == before);
    CHECK(veils() == veils_before + 1);
}

TEST_CASE("set_card_emphasis repaints without moving cards") {
    LinkedFixture f;
    f.m.d.connect(f.m.a, f.m.b);
    f.redraw();
    const auto a = f.m.d.position(f.m.a), b = f.m.d.position(f.m.b);
    f.m.d.set_card_emphasis(f.m.a, nodes::Emphasis::flagged);
    f.m.d.set_card_emphasis(f.m.b, nodes::Emphasis::muted);
    f.m.d.set_card_emphasis(9999, nodes::Emphasis::muted);   // unknown: ignored
    f.redraw();
    CHECK(f.m.d.position(f.m.a) == a);
    CHECK(f.m.d.position(f.m.b) == b);
    CHECK(f.m.d.card(f.m.a).emphasis == nodes::Emphasis::flagged);
}

namespace {

std::vector<Point> wire_points(const Fixture& f, std::size_t i) { return f.all<prism::render::Polyline>().at(i).points; }
Point wire_middle(const Fixture& f, std::size_t i) {
    const auto pts = wire_points(f, i);
    return pts[pts.size() / 2];
}

} // namespace

TEST_CASE("a click on a wire calls on_link_click with its id") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.run);
    const auto id = f.m.diagram.connect(f.m.main, f.m.parse);
    f.frame();
    std::vector<nodes::LinkId> got;
    f.m.diagram.on_link_click = [&](nodes::LinkId l) { got.push_back(l); };
    f.click(wire_middle(f, 1) + Offset{DX{0.f}, DY{3.f}});
    CHECK(got == std::vector{id});
    CHECK(f.m.diagram.selected_link() == id);
    CHECK(f.m.clicked.empty());
    const auto accent = f.tree.theme().accent;
    const auto wires = f.all<prism::render::Polyline>();
    CHECK(wires[1].color.r == accent.r);
    CHECK(wires[1].color.b == accent.b);
    CHECK(wires[0].color.r != accent.r);
}

TEST_CASE("a link made by link() is clickable, and a click on a card then clears the selection") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.run);
    f.frame();
    f.click(wire_middle(f, 0));
    REQUIRE(f.m.diagram.selected_link());
    f.click(f.on_title("parse"));
    CHECK_FALSE(f.m.diagram.selected_link());
}

TEST_CASE("of two parallel links the click picks the one under the pointer") {
    Fixture f;
    const auto first = f.m.diagram.connect(f.m.main, f.m.run);
    const auto second = f.m.diagram.connect(f.m.main, f.m.run);
    f.frame();
    f.click(wire_middle(f, 0));
    CHECK(f.m.diagram.selected_link() == first);
    f.click(wire_middle(f, 1));
    CHECK(f.m.diagram.selected_link() == second);
}

TEST_CASE("a click on the background away from wires selects no link and still pans") {
    Fixture f;
    f.m.diagram.connect(f.m.main, f.m.run);
    f.frame();
    bool called = false;
    f.m.diagram.on_link_click = [&](nodes::LinkId) { called = true; };
    const Point away = P(500.f, 400.f);
    const auto before = f.on_title("main");
    route_event(f.tree, f.snap.get(), MouseButton{away, buttons::left, true, 0, 1});
    f.frame();
    route_event(f.tree, f.snap.get(), MouseMove{away + Offset{DX{40.f}, DY{30.f}}, 1});
    f.frame();
    route_event(f.tree, f.snap.get(), MouseButton{away, buttons::left, false, 0, 1});
    f.frame();
    CHECK_FALSE(called);
    CHECK_FALSE(f.m.diagram.selected_link());
    CHECK(f.on_title("main").x.raw() == doctest::Approx(before.x.raw() + 40.f));
}

TEST_CASE("selected_card and selected_link say what is selected, and a background click clears both") {
    Fixture f;
    const auto link = f.m.diagram.connect(f.m.main, f.m.run);
    f.frame();
    CHECK_FALSE(f.m.diagram.selected_card());
    f.click(f.on_title("parse"));
    CHECK(f.m.diagram.selected_card() == f.m.parse);
    CHECK_FALSE(f.m.diagram.selected_link());
    f.click(wire_middle(f, 0));
    CHECK(f.m.diagram.selected_link() == link);
    CHECK_FALSE(f.m.diagram.selected_card());
    f.click(f.on_title("load"));
    CHECK(f.m.diagram.selected_card() == f.m.load);
    f.click(P(500.f, 400.f));
    CHECK_FALSE(f.m.diagram.selected_card());
    CHECK_FALSE(f.m.diagram.selected_link());
    CHECK(f.m.clicked == std::vector{f.m.parse, f.m.load});   // the background click is no card click
    f.click(f.on_title("main"));
    REQUIRE(f.m.diagram.selected_card());
    f.m.diagram.clear();
    CHECK_FALSE(f.m.diagram.selected_card());
}

TEST_CASE("a card the program selects is drawn as one that was clicked, and a click elsewhere takes over") {
    Fixture f;
    f.m.diagram.connect(f.m.main, f.m.run);
    f.frame();
    const auto shapes = [&] { return f.all<RoundedRect>().size() + f.all<RectOutline>().size(); };
    const auto alone = shapes();
    f.click(f.on_title("parse"));
    const auto clicked = shapes();
    CHECK(clicked > alone);
    f.m.clicked.clear();
    f.click(wire_middle(f, 0));
    CHECK(shapes() == alone);
    f.m.diagram.select(f.m.parse);
    CHECK(f.m.diagram.selected_card() == f.m.parse);
    CHECK_FALSE(f.m.diagram.selected_link());
    f.frame();
    CHECK(shapes() == clicked);
    CHECK(f.m.diagram.selected_card() == f.m.parse);   // the board did not take it back
    CHECK(f.m.clicked.empty());
    f.click(f.on_title("load"));
    CHECK(f.m.diagram.selected_card() == f.m.load);
    f.m.diagram.select(f.m.main);
    f.m.diagram.select(9999);   // no such card
    f.frame();
    CHECK(f.m.diagram.selected_card() == f.m.main);
}

TEST_CASE("clear inside on_link_click does not touch the gone link") {
    Fixture f;
    f.m.diagram.connect(f.m.main, f.m.run);
    f.frame();
    f.m.diagram.on_link_click = [&](nodes::LinkId) { f.m.diagram.clear(); f.m.diagram.on_link_click = nullptr; };
    f.click(wire_middle(f, 0));
    f.after(10);
    CHECK(f.m.diagram.cards().empty());
    CHECK_FALSE(f.m.diagram.selected_link());
    CHECK(f.all<prism::render::Polyline>().empty());
}

TEST_CASE("in top_to_bottom a link leaves the bottom edge and its arrowhead tip is on the target's top edge") {
    Fixture f;
    f.m.diagram.set_direction(prism::nodes::TidyDirection::top_to_bottom);
    f.m.diagram.link(f.m.main, f.m.load);
    f.frame();
    const auto wires = f.all<prism::render::Polyline>();
    REQUIRE(wires.size() == 1);
    const Point start = wires[0].points.front(), end = wires[0].points.back();
    const Point main_title = *f.text_at("main"), load_title = *f.text_at("load");
    CHECK(start.y.raw() > main_title.y.raw());                        // under the header: the card's bottom edge
    CHECK(end.y.raw() < load_title.y.raw());                         // above the header: the card's top edge
    CHECK(end.y.raw() > load_title.y.raw() - 40.f);
    const auto heads = f.all<FilledPolygon>();
    REQUIRE(heads.size() == 1);
    CHECK(heads[0].points[0].x.raw() == doctest::Approx(end.x.raw()));
    CHECK(heads[0].points[0].y.raw() == doctest::Approx(end.y.raw()));
    CHECK(heads[0].points[1].y.raw() < end.y.raw());                  // the head points down
}

TEST_CASE("a group draws a frame around its cards with its title") {
    LinkedFixture f;
    nodes::Diagram& d = f.m.d;
    const auto g = d.add_group("Core");
    d.add_group("Empty");
    d.add({.title = "c", .at = P(20, 200), .tooltip = "card c", .group = g});
    d.add({.title = "e", .at = P(300, 200), .tooltip = "card e", .group = g});
    f.redraw();
    Rect rc{}, re{};
    for (const auto& [id, r] : f.snap->geometry) {
        if (f.tree.tooltip_of(id) == "card c") rc = r;
        if (f.tree.tooltip_of(id) == "card e") re = r;
    }
    std::vector<RoundedRect> frames;
    for (const auto& r : f.all<RoundedRect>())
        if (r.thickness > 0.f && r.rect.origin.x.raw() < rc.origin.x.raw() &&
            r.rect.origin.x.raw() + r.rect.extent.w.raw() > re.origin.x.raw() + re.extent.w.raw())
            frames.push_back(r);
    REQUIRE(frames.size() == 1);
    const Rect fr = frames[0].rect;
    CHECK(fr.origin.y.raw() < rc.origin.y.raw() - 16.f);
    CHECK(fr.origin.y.raw() + fr.extent.h.raw() > rc.origin.y.raw() + rc.extent.h.raw());
    const auto texts = f.all<TextCmd>();
    const auto title = std::ranges::find(texts, std::string("Core"), &TextCmd::text);
    REQUIRE(title != texts.end());
    CHECK(title->color.r == f.tree.theme().text_muted.r);
    CHECK(title->origin.y.raw() >= fr.origin.y.raw());
    CHECK(title->origin.y.raw() < rc.origin.y.raw());
    CHECK(std::ranges::none_of(texts, [](const TextCmd& t) { return t.text == "Empty"; }));
}

TEST_CASE("a group frame is at least as wide as its title") {
    LinkedFixture f;
    const std::string long_title = "Persistence and caching adapters for every backend";
    const auto g = f.m.d.add_group(long_title);
    f.m.d.add({.title = "c", .at = P(20, 200), .tooltip = "card c", .group = g});
    f.redraw();
    const auto texts = f.all<TextCmd>();
    const auto title = std::ranges::find(texts, long_title, &TextCmd::text);
    REQUIRE(title != texts.end());
    const float title_end = title->origin.x.raw() + ui::text_width(nullptr, long_title, title->size);
    float frame_end = 0.f;
    for (const auto& r : f.all<RoundedRect>())
        if (r.thickness > 0.f && r.rect.origin.x.raw() < title->origin.x.raw() && r.rect.origin.y.raw() < title->origin.y.raw())
            frame_end = std::max(frame_end, r.rect.origin.x.raw() + r.rect.extent.w.raw());
    CHECK(frame_end >= title_end);
}

TEST_CASE("a group title is drawn over the wires, so a wire crossing it does not strike it through") {
    LinkedFixture f;
    const auto g = f.m.d.add_group("Storage");
    const auto in_group = f.m.d.add({.title = "s", .at = P(20, 300), .group = g});
    f.m.d.connect(f.m.a, in_group);
    f.redraw();
    std::size_t last_wire = 0, title = 0, at = 0;
    for (const auto& dl : f.snap->draw_lists)
        for (const auto& c : dl->commands) {
            ++at;
            if (std::holds_alternative<render::Polyline>(c)) last_wire = at;
            if (const auto* t = std::get_if<TextCmd>(&c); t && t->text == "Storage") title = at;
        }
    REQUIRE(title > 0);
    REQUIRE(last_wire > 0);
    CHECK(title > last_wire);
}

TEST_CASE("an empty group draws nothing") {
    LinkedFixture f;
    const auto rects = f.all<RoundedRect>().size();
    const auto texts = f.all<TextCmd>().size();
    f.m.d.add_group("Nobody");
    f.redraw();
    CHECK(f.all<RoundedRect>().size() == rects);
    CHECK(f.all<TextCmd>().size() == texts);
}

namespace {

struct Nested {
    nodes::Diagram d;
    nodes::CardId a = d.add({.title = "a", .at = P(20, 20), .tooltip = "card a"});
    nodes::GroupId outer = d.add_group("Outer");
    nodes::GroupId inner = d.add_group("Inner", outer);
    nodes::CardId x = d.add({.title = "x", .at = P(20, 200), .tooltip = "card x", .group = inner});
    nodes::CardId y = d.add({.title = "y", .at = P(300, 200), .tooltip = "card y", .group = outer});
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
};

struct NestedFixture {
    Nested m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(800, 600, 1);
    template <typename Cmd>
    std::vector<Cmd> all() const {
        std::vector<Cmd> out;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* x = std::get_if<Cmd>(&c)) out.push_back(*x);
        return out;
    }
    bool is_muted_tone(Color c) const {
        const Color muted = tree.theme().text_muted;
        return c.r == muted.r && c.g == muted.g && c.b == muted.b;
    }
    std::vector<Rect> frames() const {
        std::vector<Rect> out;
        for (const auto& r : all<RoundedRect>())
            if (r.thickness > 0.f && is_muted_tone(r.color)) out.push_back(r.rect);
        return out;
    }
    // The faint fills under `at`: how many layers the title there sits on.
    std::size_t fills_under(Point at) const {
        return static_cast<std::size_t>(std::ranges::count_if(all<RoundedRect>(), [&](const RoundedRect& r) {
            return r.thickness == 0.f && is_muted_tone(r.color) && r.color.a < 40 && contains(r.rect, at);
        }));
    }
    Point title_origin(const std::string& title) const {
        const auto texts = all<TextCmd>();
        const auto it = std::ranges::find(texts, title, &TextCmd::text);
        REQUIRE(it != texts.end());
        return it->origin;
    }
};

} // namespace

TEST_CASE("a nested group's frame lies inside its parent's, below the parent's title band") {
    NestedFixture f;
    const auto frames = f.frames();
    REQUIRE(frames.size() == 2);
    const Rect outer = frames[0], inner = frames[1];   // a parent has the lower id, so it is drawn first
    CHECK(inner.origin.x.raw() > outer.origin.x.raw());
    CHECK(inner.origin.y.raw() >= outer.origin.y.raw() + nodes::group_title_band);
    CHECK(inner.origin.x.raw() + inner.extent.w.raw() < outer.origin.x.raw() + outer.extent.w.raw());
    CHECK(inner.origin.y.raw() + inner.extent.h.raw() < outer.origin.y.raw() + outer.extent.h.raw());
}

TEST_CASE("a nested group's title patch repeats the fills of every frame it sits on") {
    NestedFixture f;
    CHECK(f.fills_under(f.title_origin("Outer")) == 2);   // the outer frame, the patch
    CHECK(f.fills_under(f.title_origin("Inner")) == 4);   // the outer frame, the inner frame, the patch twice
}

TEST_CASE("a fit keeps every group frame in view, nested ones too") {
    struct Tall {
        nodes::Diagram d;
        nodes::GroupId outer = d.add_group("Outer");
        nodes::GroupId inner = d.add_group("Inner", outer);
        nodes::CardId top = d.add({.title = "top", .at = P(300, 20), .group = inner});
        nodes::CardId bottom = d.add({.title = "bottom", .at = P(300, 760), .group = outer});
        Tall() { d.request_fit(); }
        void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap;
    for (uint64_t v = 1; v <= 8; ++v) snap = tree.build_snapshot(800, 600, v);
    const Color muted = tree.theme().text_muted;
    std::size_t frames = 0;
    for (const auto& dl : snap->draw_lists)
        for (const auto& c : dl->commands)
            if (const auto* r = std::get_if<RoundedRect>(&c); r && r->thickness > 0.f && r->color.r == muted.r && r->color.b == muted.b) {
                ++frames;
                CHECK(r->rect.origin.x.raw() >= 20.f);
                CHECK(r->rect.origin.y.raw() >= 20.f);
                CHECK(r->rect.origin.x.raw() + r->rect.extent.w.raw() <= 780.f);
                CHECK(r->rect.origin.y.raw() + r->rect.extent.h.raw() <= 580.f);
            }
    CHECK(frames == 2);
}

namespace {

struct Row {
    nodes::Diagram d;
    nodes::CardId a = d.add({.title = "a", .at = P(20, 40), .tooltip = "card a"});
    nodes::CardId mid = d.add({.title = "in the way", .at = P(260, 40), .tooltip = "card mid"});
    nodes::CardId c = d.add({.title = "c", .at = P(560, 40), .tooltip = "card c"});
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
};

struct RowFixture {
    Row m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(800, 600, 1);
    uint64_t v = 1;
    template <typename Cmd>
    std::vector<Cmd> all() const {
        std::vector<Cmd> out;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* x = std::get_if<Cmd>(&c)) out.push_back(*x);
        return out;
    }
    void redraw() { snap = tree.build_snapshot(800, 600, ++v); }
    Rect card(std::string_view tip) const {
        for (auto& [id, r] : snap->geometry)
            if (tree.tooltip_of(id) == tip) return r;
        FAIL("no card " << tip);
        return {};
    }
    void click(Point at) {
        route_event(tree, snap.get(), MouseButton{at, buttons::left, true, 0, 1});
        redraw();
        route_event(tree, snap.get(), MouseButton{at, buttons::left, false, 0, 1});
        redraw();
    }
};

bool strictly_in(Rect r, Point p) {
    return p.x.raw() > r.origin.x.raw() && p.x.raw() < r.origin.x.raw() + r.extent.w.raw() &&
           p.y.raw() > r.origin.y.raw() && p.y.raw() < r.origin.y.raw() + r.extent.h.raw();
}

} // namespace

TEST_CASE("a link that skips a card goes round it") {
    RowFixture f;
    f.m.d.connect(f.m.a, f.m.c);
    f.redraw();
    const Rect mid = f.card("card mid");
    const auto wires = f.all<render::Polyline>();
    REQUIRE(wires.size() == 1);
    for (const auto& p : wires[0].points) CHECK_FALSE(strictly_in(mid, p));
}

TEST_CASE("the label of a link that skips a card is not drawn over it") {
    RowFixture f;
    f.m.d.connect(f.m.a, f.m.c, {.label = "skips"});
    f.redraw();
    const auto pill = pill_behind(f, "skips");
    REQUIRE(pill);
    CHECK_FALSE(overlaps(*pill, f.card("card mid")));
}

TEST_CASE("a click on the part of a link that goes round a card selects the link") {
    RowFixture f;
    const auto id = f.m.d.connect(f.m.a, f.m.c);
    f.redraw();
    const Rect mid = f.card("card mid");
    const float centre = mid.origin.x.raw() + mid.extent.w.raw() / 2.f;
    const auto wires = f.all<render::Polyline>();
    REQUIRE(wires.size() == 1);
    const auto over_mid = std::ranges::min_element(wires[0].points, {}, [&](Point p) { return std::abs(p.x.raw() - centre); });
    std::vector<nodes::LinkId> got;
    f.m.d.on_link_click = [&](nodes::LinkId l) { got.push_back(l); };
    f.click(*over_mid);
    CHECK(got == std::vector{id});
}

TEST_CASE("two links going round the same card run side by side, not on top of each other") {
    RowFixture f;   // the card in the way sits lower than the ends, so both links want the lane above it
    const auto from = f.m.d.add({.title = "from", .at = P(20, 300), .tooltip = "card from"});
    f.m.d.add({.title = "lower in the way", .at = P(260, 312), .tooltip = "card low"});
    const auto to = f.m.d.add({.title = "to", .at = P(560, 300), .tooltip = "card to"});
    f.m.d.connect(from, to);
    f.m.d.connect(from, to);
    f.redraw();
    const Rect mid = f.card("card low");
    const float centre = mid.origin.x.raw() + mid.extent.w.raw() / 2.f;
    const auto wires = f.all<render::Polyline>();
    REQUIRE(wires.size() == 2);
    for (const auto& w : wires)
        for (const auto& p : w.points) CHECK_FALSE(strictly_in(mid, p));
    std::vector<float> heights;
    for (const auto& w : wires)
        heights.push_back(std::ranges::min_element(w.points, {}, [&](Point p) { return std::abs(p.x.raw() - centre); })->y.raw());
    CHECK(std::abs(heights[0] - heights[1]) >= 5.f);
}

TEST_CASE("the labels of two parallel links round a card cover neither the card nor each other") {
    RowFixture f;
    f.m.d.connect(f.m.a, f.m.c, {.label = "first"});
    f.m.d.connect(f.m.a, f.m.c, {.label = "second"});
    f.redraw();
    const auto one = pill_behind(f, "first"), two = pill_behind(f, "second");
    REQUIRE(one);
    REQUIRE(two);
    CHECK_FALSE(overlaps(*one, *two));
    CHECK_FALSE(overlaps(*one, f.card("card mid")));
    CHECK_FALSE(overlaps(*two, f.card("card mid")));
}

TEST_CASE("in a left-to-right group of a top-to-bottom diagram, a link leaves the right edge; a hidden one draws nothing") {
    struct Mixed {
        nodes::Diagram d;
        nodes::GroupId row = d.add_group("row", 0, nodes::TidyDirection::left_to_right);
        nodes::CardId a = d.add({.title = "a", .at = P(40, 60), .tooltip = "card a", .group = row});
        nodes::CardId b = d.add({.title = "b", .at = P(300, 60), .tooltip = "card b", .group = row});
        nodes::CardId below = d.add({.title = "below", .at = P(40, 300), .tooltip = "card below"});
        void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    m.d.set_direction(nodes::TidyDirection::top_to_bottom);
    m.d.connect(m.a, m.b);
    m.d.connect(m.a, m.below);
    m.d.connect(m.b, m.below, {.label = "unseen", .style = nodes::LinkStyle::hidden});
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(800, 600, 1);
    snap = tree.build_snapshot(800, 600, 2);
    const auto card = [&](std::string_view tip) {
        for (auto& [id, r] : snap->geometry)
            if (tree.tooltip_of(id) == tip) return r;
        return Rect{};
    };
    std::vector<render::Polyline> wires;
    bool label = false;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands) {
            if (auto* w = std::get_if<render::Polyline>(&c)) wires.push_back(*w);
            if (auto* t = std::get_if<TextCmd>(&c)) label = label || t->text == "unseen";
        }
    REQUIRE(wires.size() == 2);
    CHECK_FALSE(label);
    const Rect a = card("card a"), b = card("card b"), below = card("card below");
    CHECK(wires[0].points.front().x.raw() == doctest::Approx(a.origin.x.raw() + a.extent.w.raw()).epsilon(0.02));
    CHECK(wires[0].points.back().x.raw() == doctest::Approx(b.origin.x.raw()).epsilon(0.02));
    CHECK(wires[1].points.front().y.raw() == doctest::Approx(a.origin.y.raw() + a.extent.h.raw()).epsilon(0.02));
    CHECK(wires[1].points.back().y.raw() == doctest::Approx(below.origin.y.raw()).epsilon(0.02));
}

TEST_CASE("a link goes round the frame of a group that holds neither of its ends") {
    struct Framed {
        nodes::Diagram d;
        nodes::GroupId other = d.add_group("other");
        nodes::CardId a = d.add({.title = "a", .at = P(20, 100), .tooltip = "card a"});
        nodes::CardId high = d.add({.title = "high", .at = P(300, 60), .group = other});
        nodes::CardId low = d.add({.title = "low", .at = P(300, 220), .group = other});
        nodes::CardId c = d.add({.title = "c", .at = P(600, 130), .tooltip = "card c"});
        void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    m.d.connect(m.a, m.c);
    m.d.connect(m.a, m.low);
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(900, 600, 1);
    snap = tree.build_snapshot(900, 600, 2);
    std::vector<render::Polyline> wires;
    std::optional<Rect> frame;   // the first rounded rectangle wide enough to hold both cards
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands) {
            if (auto* w = std::get_if<render::Polyline>(&c)) wires.push_back(*w);
            if (auto* r = std::get_if<RoundedRect>(&c); r && !frame && r->rect.extent.h.raw() > 180.f && r->rect.extent.h.raw() < 400.f) frame = r->rect;
        }
    REQUIRE(frame);
    REQUIRE(wires.size() == 2);
    for (const auto& p : wires[0].points) CHECK_FALSE(strictly_in(*frame, p));
    CHECK(strictly_in(*frame, wires[1].points[wires[1].points.size() - 2]));   // its own target's group is no obstacle
}

namespace {
// A board of `d`, laid out and drawn.
struct Drawn {
    nodes::Diagram& d;
    WidgetTree tree;
    std::unique_ptr<SceneSnapshot> snap;
    explicit Drawn(nodes::Diagram& diagram) : d(diagram), tree(*this) {
        for (std::uint64_t v = 1; v < 3; ++v) snap = tree.build_snapshot(1000, 700, v);
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    template <class Cmd>
    std::vector<Cmd> all() const {
        std::vector<Cmd> out;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* x = std::get_if<Cmd>(&c)) out.push_back(*x);
        return out;
    }
    std::vector<std::vector<Point>> wires() const {   // more than a head's points
        std::vector<std::vector<Point>> out;
        for (auto& p : all<render::Polyline>())
            if (p.points.size() > 5) out.push_back(p.points);
        return out;
    }
    std::optional<Rect> box_of(std::string_view text) const {
        for (auto& t : all<TextCmd>())
            if (t.text == text) return Rect{t.origin, {Width{ui::text_width(nullptr, t.text, t.size)}, Height{t.size}}};
        return std::nullopt;
    }
};

bool passes_under(const std::vector<Point>& path, const Rect& r) {
    for (std::size_t i = 1; i < path.size(); ++i)
        for (int k = 0; k <= 20; ++k) {
            const float f = static_cast<float>(k) / 20.f;
            const Point p{X{path[i - 1].x.raw() + f * (path[i].x.raw() - path[i - 1].x.raw())}, Y{path[i - 1].y.raw() + f * (path[i].y.raw() - path[i - 1].y.raw())}};
            if (strictly_in(r, p)) return true;
        }
    return false;
}

bool overlap(const Rect& p, const Rect& q) {
    return p.origin.x.raw() < q.origin.x.raw() + q.extent.w.raw() && q.origin.x.raw() < p.origin.x.raw() + p.extent.w.raw() &&
           p.origin.y.raw() < q.origin.y.raw() + q.extent.h.raw() && q.origin.y.raw() < p.origin.y.raw() + p.extent.h.raw();
}
}

TEST_CASE("the labels of three or more links between the same cards touch no wire of the others") {
    for (const auto direction : {nodes::TidyDirection::left_to_right, nodes::TidyDirection::top_to_bottom})
        for (const int n : {3, 4, 5}) {
            CAPTURE(n);
            const bool down = direction == nodes::TidyDirection::top_to_bottom;
            nodes::Diagram d;
            d.set_direction(direction);
            const auto a = d.add({.title = "a", .at = P(300, 40)}), b = d.add({.title = "b", .at = down ? P(300, 400) : P(700, 40)});
            for (int k = 0; k < n; ++k) d.connect(a, b, {.label = "says " + std::to_string(k)});
            const Drawn drawn{d};
            const auto wires = drawn.wires();
            REQUIRE(wires.size() == static_cast<std::size_t>(n));
            for (int k = 0; k < n; ++k) {
                const auto label = drawn.box_of("says " + std::to_string(k));
                REQUIRE(label);
                for (const auto& wire : wires) CHECK_FALSE(passes_under(wire, *label));
            }
        }
}

TEST_CASE("three parallel links stay close where a card is in the way of going apart") {
    nodes::Diagram d;
    const auto a = d.add({.title = "a", .at = P(20, 100)}), b = d.add({.title = "b", .at = P(500, 100)});
    d.add({.title = "near", .at = P(250, 140), .tooltip = "near"});
    for (int k = 0; k < 3; ++k) d.connect(a, b, {.label = "l" + std::to_string(k)});
    const Drawn drawn{d};
    std::optional<Rect> close_by;   // not `near`: windows.h defines it
    for (auto& [id, r] : drawn.snap->geometry)
        if (drawn.tree.tooltip_of(id) == "near") close_by = r;
    REQUIRE(close_by);
    for (const auto& wire : drawn.wires()) CHECK_FALSE(passes_under(wire, *close_by));
}

TEST_CASE("a label does not cover a group's title") {
    nodes::Diagram d;
    const auto group = d.add_group("a group's long title, over the wire");
    const auto a = d.add({.title = "a", .at = P(20, 92)});
    const auto in = d.add({.title = "in", .at = P(300, 140), .group = group});
    d.add({.title = "beside", .at = P(520, 140), .group = group});
    const auto out = d.add({.title = "out", .at = P(800, 92)});
    d.connect(a, out, {.label = "goes over"});
    d.connect(a, in, {.label = "goes in here"});
    const Drawn drawn{d};
    const auto title = drawn.box_of("a group's long title, over the wire");
    REQUIRE(title);
    for (const auto* label : {"goes over", "goes in here"}) {
        CAPTURE(label);
        REQUIRE(drawn.box_of(label));
        CHECK_FALSE(overlap(*title, *drawn.box_of(label)));
    }
}

TEST_CASE("two links of a card do not cross as they leave it when one goes round something") {
    nodes::Diagram d;
    const auto a = d.add({.title = "a", .at = P(20, 200)});
    d.add({.title = "wall", .at = P(260, 60)});
    d.add({.title = "wall", .at = P(260, 110)});
    d.add({.title = "wall", .at = P(260, 160)});
    const auto high = d.add({.title = "high", .at = P(600, 150)});    // straight behind the wall: from under it
    const auto low = d.add({.title = "low", .at = P(600, 190)});
    d.connect(a, high);
    d.connect(a, low);
    const Drawn drawn{d};
    const auto wires = drawn.wires();
    REQUIRE(wires.size() == 2);
    const auto y_at = [](const std::vector<Point>& path, float x) {
        for (std::size_t i = 1; i < path.size(); ++i)
            if (path[i].x.raw() >= x) return path[i].y.raw();
        return path.back().y.raw();
    };
    const bool first_above = wires[0].front().y < wires[1].front().y;
    for (const float x : {180.f, 220.f, 255.f}) CHECK((y_at(wires[0], x) < y_at(wires[1], x)) == first_above);
}

TEST_CASE("a link of a whole group leaves its frame, and enters another's") {
    nodes::Diagram d;
    const auto left = d.add_group("left"), right = d.add_group("right");
    const auto a = d.add({.title = "a", .at = P(40, 60), .group = left});
    d.add({.title = "b", .at = P(40, 160), .group = left});
    const auto c = d.add({.title = "c", .at = P(500, 60), .group = right});
    d.add({.title = "e", .at = P(500, 220), .group = right});
    d.connect(a, c, {.from_group = left, .to_group = right});
    d.connect(a, c, {.from_group = right});   // not the group of a: as if not said
    const Drawn drawn{d};
    const auto wires = drawn.wires();
    REQUIRE(wires.size() == 2);
    CHECK(wires[0].front().x > wires[1].front().x);
    CHECK(wires[0].back().x < wires[1].back().x);
    CHECK(wires[0].back().y.raw() > wires[1].back().y.raw() + 20.f);   // half way down the frame, not at the card
    CHECK(d.link_options(d.links_between(a, c)[0]).to_group == right);
}

TEST_CASE("a link of a whole group that goes back runs clear of its frame") {
    nodes::Diagram d;
    const auto group = d.add_group("group");
    const auto a = d.add({.title = "a", .at = P(60, 60)});
    const auto b = d.add({.title = "b", .at = P(500, 60), .group = group});
    d.add({.title = "c", .at = P(500, 160), .group = group});
    d.connect(b, a, {.from_group = group});
    const Drawn drawn{d};
    REQUIRE(drawn.wires().size() == 1);
    const auto wire = drawn.wires()[0];
    CHECK(wire.front().y.raw() > 160.f);   // from under the frame, not under b
}

TEST_CASE("a board in a scroll area is as tall as said") {
    struct Page {
        nodes::Diagram d;
        WidgetId board = 0;
        void view(WidgetTree::ViewBuilder& vb) {
            vb.scroll([&] { board = vb.diagram(d).min_size(Height{250.f}); });
        }
    } m;
    m.d.add({.title = "a", .at = P(20, 20)});
    WidgetTree tree{m};
    for (std::uint64_t v = 1; v < 3; ++v) (void)tree.build_snapshot(600, 400, v);
    REQUIRE(tree.laid_out_at(m.board));
    CHECK(tree.laid_out_at(m.board)->extent.h.raw() == 250.f);
    CHECK(tree.laid_out_at(m.board)->extent.w.raw() > 500.f);
}

namespace {
struct Counting : ui::TextMeasurer {
    mutable int of_label = 0;
    float width(std::string_view text, float size, render::FontStyle) const override {
        of_label += text == "a label";
        return static_cast<float>(text.size()) * size / 2.f;
    }
    float line_height(float size, render::FontStyle) const override { return 1.4f * size; }
};
}

TEST_CASE("links are routed again when something of theirs changes, not at every publish") {
    nodes::Diagram d;
    const auto a = d.add({.title = "a", .at = P(20, 20)}), b = d.add({.title = "b", .at = P(500, 60)});
    const auto link = d.connect(a, b, {.label = "a label"});
    const Counting measurer;
    Drawn drawn{d};
    drawn.tree.set_text_measurer(&measurer);
    std::uint64_t v = 10;
    const auto measured = [&] {
        const int before = measurer.of_label;
        drawn.snap = drawn.tree.build_snapshot(1000, 700, ++v);
        drawn.tree.clear_dirty();
        return measurer.of_label - before;
    };
    measured();
    measured();
    CHECK(measured() == 0);
    const auto start = drawn.wires()[0].front();
    const Point label = drawn.box_of("a label")->origin;
    route_event(drawn.tree, drawn.snap.get(), MouseButton{P(300, 400), buttons::left, true});
    route_event(drawn.tree, drawn.snap.get(), MouseMove{P(330, 410), 1});
    route_event(drawn.tree, drawn.snap.get(), MouseButton{P(330, 410), buttons::left, false});
    CHECK(measured() == 0);   // a pan: all moved alike
    CHECK(drawn.wires()[0].front().x.raw() == doctest::Approx(start.x.raw() + 30.f));
    CHECK(drawn.box_of("a label")->origin.y.raw() == doctest::Approx(label.y.raw() + 10.f));
    d.set_link_emphasis(link, nodes::Emphasis::flagged);
    CHECK(measured() > 0);
    d.connect(b, a);
    CHECK(measured() > 0);
}

TEST_CASE("the open and the lost head are lines, and both ways draws two") {
    const auto count = [](nodes::LinkOptions opt) {
        nodes::Diagram d;
        const auto a = d.add({.title = "a", .at = P(40, 60)}), b = d.add({.title = "b", .at = P(500, 60)});
        d.connect(a, b, opt);
        const Drawn drawn{d};
        const auto lines = drawn.all<render::Polyline>().size() - drawn.wires().size();
        return std::pair{lines, drawn.all<render::FilledPolygon>().size()};
    };
    using nodes::LinkHead;
    const std::size_t bare = count({.head = LinkHead::none}).second;
    CHECK(count({.head = LinkHead::open}) == std::pair{std::size_t{1}, bare});
    CHECK(count({.head = LinkHead::cross}) == std::pair{std::size_t{2}, bare});
    CHECK(count({.head = LinkHead::arrow, .both_ways = true}) == std::pair{std::size_t{0}, bare + 2});
    CHECK(count({.head = LinkHead::open, .both_ways = true}).first == 2);
}

namespace {
struct Uses {
    nodes::Diagram diagram;
    nodes::CardId app = diagram.add({.title = "app", .at = P(20, 20)});
    nodes::CardId core = diagram.add({.title = "core", .at = P(300, 120)});
    nodes::CardId ui = diagram.add({.title = "ui", .at = P(300, 260)});
    Uses() {
        diagram.set_dependencies(true);
        diagram.link(app, ui, 5);
        diagram.link(ui, core, 9);
        diagram.link(app, core, 7);   // through ui already
        diagram.link(core, app, 1);   // closes a circle
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.diagram(diagram); }
};
}

TEST_CASE("in a map of dependencies an implied link is faint, one that closes a circle in the error colour") {
    using nodes::LinkRole;
    Uses m;
    const auto role = [&](nodes::CardId a, nodes::CardId b) { return m.diagram.link_roles().at(m.diagram.links_between(a, b).front()); };
    CHECK(role(m.app, m.ui) == LinkRole::needed);
    CHECK(role(m.app, m.core) == LinkRole::implied);
    CHECK(role(m.core, m.app) == LinkRole::backward);
    WidgetTree tree{m};
    const auto count = [&](Color c) {
        const auto snap = tree.build_snapshot(800, 600, 1);
        std::size_t n = 0;
        for (auto& dl : snap->draw_lists)
            for (auto& cmd : dl->commands)
                if (auto* line = std::get_if<render::Polyline>(&cmd); line && line->color == c) ++n;
        return n;
    };
    CHECK(count(tree.theme().error) == 1);
    CHECK(count(tree.theme().node_wires[0]) == 2);
    float faint = 0.f, least = 1e9f;   // the implied link weighs more than app to ui, and is drawn thinner
    const auto drawn = tree.build_snapshot(800, 600, 2);
    for (auto& dl : drawn->draw_lists)
        for (auto& cmd : dl->commands)
            if (auto* line = std::get_if<render::Polyline>(&cmd)) {
                if (line->color == tree.theme().node_wires[0]) least = std::min(least, line->thickness);
                else if (line->color != tree.theme().error) faint = std::max(faint, line->thickness);
            }
    CHECK(faint > 0.f);
    CHECK(faint < least);
    m.diagram.link(m.ui, m.app, 40);   // now the heavy way round
    CHECK(role(m.app, m.ui) == LinkRole::backward);
    m.diagram.set_dependencies(false);
    CHECK(m.diagram.link_roles().empty());
}

TEST_CASE("with a card selected the links it has no part in are faint") {
    Fixture f;
    f.m.diagram.link(f.m.main, f.m.parse);
    f.m.diagram.link(f.m.load, f.m.run);
    f.frame();
    const auto strong = [&] {
        std::size_t n = 0;
        for (auto& line : f.all<render::Polyline>())
            if (line.color == f.tree.theme().node_wires[0]) ++n;
        return n;
    };
    CHECK(strong() == 2);
    f.click(f.on_title("main"));
    CHECK(strong() == 1);
    f.click(P(500, 500));
    CHECK(strong() == 2);
}

TEST_CASE("the legend says what the colours in sight mean, in the board's corner") {
    using nodes::Emphasis;
    Fixture f;
    auto& d = f.m.diagram;
    d.connect(f.m.main, f.m.parse);
    const auto unsure = d.connect(f.m.main, f.m.load, {.emphasis = Emphasis::flagged});
    d.set_legend({.links = {{Emphasis::normal, "found in the code"}, {Emphasis::flagged, "not found"}, {Emphasis::muted, "not checked"}},
                  .families = {{"function", "functions"}, {"class", "classes"}}});
    f.frame();
    CHECK(f.text_at("found in the code"));
    CHECK(f.text_at("functions"));
    CHECK_FALSE(f.text_at("not checked"));   // no such link
    CHECK_FALSE(f.text_at("classes"));
    const auto last = f.text_at("functions");
    CHECK(last->x.raw() < 60.f);
    CHECK(last->y.raw() > 560.f);
    d.set_link_emphasis(unsure, Emphasis::muted);
    f.frame();
    CHECK(f.text_at("not checked"));
    CHECK_FALSE(f.text_at("not found"));
    f.click(f.on_title("main"));   // selecting greys other links: it changes no meaning
    CHECK(f.text_at("found in the code"));
}

TEST_CASE("a fit leaves the legend's strip free of cards; a board too low has no legend") {
    Fixture f;
    auto& d = f.m.diagram;
    d.connect(f.m.main, f.m.parse);
    d.add({.title = "deep", .at = P(20, 900)});
    d.set_legend({.links = {{nodes::Emphasis::normal, "found in the code"}}});
    d.request_fit();
    for (int i = 0; i < 4; ++i) f.frame();
    REQUIRE(f.text_at("found in the code"));
    REQUIRE(f.text_at("deep"));
    CHECK(f.text_at("deep")->y.raw() + 10.f < f.text_at("found in the code")->y.raw());
    const auto low = f.tree.build_snapshot(800, 90, 99);
    for (auto& dl : low->draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c)) CHECK(t->text != "found in the code");
}
