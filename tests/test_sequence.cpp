// Sequence diagrams (nodes::Diagram::set_sequence): where heads and rows go, and what the board draws.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/nodes/diagram.hpp>

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
namespace nodes = prism::nodes;
using Kind = nodes::SequenceStep::Kind;

namespace {

float x_of(const std::map<std::uint32_t, Point>& heads, std::uint32_t id) { return heads.at(id).x.raw(); }

const std::map<std::uint32_t, Size> hundred_wide{{1, {Width{100}, Height{30}}}, {2, {Width{100}, Height{30}}}, {3, {Width{100}, Height{30}}}};

struct Talk {
    nodes::Diagram d;
    nodes::CardId user = d.add({.title = "User"});
    nodes::CardId app = d.add({.title = "App"});
    nodes::CardId store = d.add({.title = "Store"});
    nodes::LinkId ask = d.connect(user, app, {.label = "ask"});
    nodes::LinkId think = 0, read = 0, answer = 0;
    std::vector<nodes::LinkId> pressed;
    Talk() {
        d.set_sequence(true);
        d.open_frame("loop until found");
        think = d.connect(app, app, {.label = "think"});
        read = d.connect(app, store, {.label = "read"});
        d.add_section("else");
        d.add_note("no\nluck", store, store, nodes::NoteSide::right);
        d.close_frame();
        answer = d.connect(app, user, {.label = "answer", .style = nodes::LinkStyle::dashed});
        d.on_link_click = [this](nodes::LinkId id) { pressed.push_back(id); };
        d.tidy();
        d.request_fit();
    }
    void view(app::WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
};

struct Board {
    Talk m;
    app::WidgetTree tree{m};
    std::chrono::steady_clock::time_point now{};
    std::unique_ptr<SceneSnapshot> snap;
    std::uint64_t version = 0;
    Board() {
        tree.set_clock([this] { return now; });
        for (int i = 0; i < 20; ++i) frame();   // the sizes settle, the tidy glides, the fit follows
    }
    void frame() {
        snap = tree.build_snapshot(900, 700, ++version);
        now += std::chrono::milliseconds(50);
    }
    Point text(std::string_view wanted) const {
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == wanted) return t->origin;
        FAIL("not drawn: " << wanted);
        return {};
    }
};

} // namespace

TEST_CASE("heads stand in their order, further apart for a long message") {
    const std::vector<std::uint32_t> cards{3, 1, 2};
    const auto usual = nodes::sequence_heads(cards, hundred_wide, {});
    CHECK(x_of(usual, 3) == 0.f);
    CHECK(x_of(usual, 3) < x_of(usual, 1));
    CHECK(x_of(usual, 1) < x_of(usual, 2));
    const nodes::SequenceStep across{.from = 3, .to = 2, .text = std::string(80, 'w')};
    const auto wide = nodes::sequence_heads(cards, hundred_wide, {across});
    CHECK(x_of(wide, 1) == x_of(usual, 1));   // the one between needs no more room
    CHECK(x_of(wide, 2) - x_of(wide, 3) > 80 * 6.f);
}

TEST_CASE("a note beside the first or the last head, and an unknown card, are taken as they come") {
    const std::vector<std::uint32_t> cards{1, 2};
    using nodes::NoteSide;
    const auto heads = nodes::sequence_heads(cards, hundred_wide,
        {{.kind = Kind::note, .from = 1, .to = 1, .text = "left", .side = NoteSide::left},
         {.kind = Kind::note, .from = 2, .to = 2, .text = "right", .side = NoteSide::right},
         {.kind = Kind::note, .from = 2, .to = 2, .text = "over"},
         {.from = 7, .to = 9, .text = "nobody"}});
    CHECK(heads.size() == 2);
    CHECK(nodes::sequence_heads({}, {}, {}).empty());
}

TEST_CASE("rows follow one another, a note as high as its lines") {
    const auto rows = nodes::sequence_rows({{.from = 1, .to = 2}, {.kind = Kind::note, .text = "one"}, {.kind = Kind::note, .text = "one\ntwo"}, {.from = 1, .to = 1}});
    REQUIRE(rows.top.size() == 4);
    for (std::size_t i = 1; i < 4; ++i) CHECK(rows.top[i] == rows.top[i - 1] + rows.height[i - 1]);
    CHECK(rows.height[2] == rows.height[1] + nodes::note_line);
    CHECK(rows.total > rows.top[3] + rows.height[3]);
    CHECK(nodes::note_lines("").size() == 1);
}

TEST_CASE("the board draws the steps from top to bottom between the lifelines") {
    Board b;
    const auto y = [&](std::string_view s) { return b.text(s).y.raw(); };
    CHECK(y("User") < y("ask"));
    CHECK(y("ask") < y("loop until found"));
    CHECK(y("loop until found") < y("think"));
    CHECK(y("think") < y("read"));
    CHECK(y("read") < y("else"));
    CHECK(y("else") < y("no"));
    CHECK(y("no") < y("luck"));
    CHECK(y("luck") < y("answer"));
    CHECK(b.text("App").x < b.text("think").x);   // beside its loop
    CHECK(b.text("Store").x < b.text("no").x);    // right of its lifeline
}

TEST_CASE("a fit shows every step") {
    Board b;
    for (const auto* s : {"User", "Store", "ask", "loop until found", "luck", "answer"}) {
        const auto at = b.text(s);
        CHECK(at.x.raw() > 0.f);
        CHECK(at.x.raw() < 900.f);
        CHECK(at.y.raw() > 0.f);
        CHECK(at.y.raw() < 700.f);
    }
}

TEST_CASE("a press on a message's label selects and reports it") {
    Board b;
    for (const auto& [label, link] : {std::pair{"read", b.m.read}, {"think", b.m.think}, {"answer", b.m.answer}}) {
        const Point at = b.text(label) + Offset{DX{3.f}, DY{3.f}};
        app::widget_detail::route_event(b.tree, b.snap.get(), input::MouseButton{at, input::buttons::left, true});
        b.frame();
        app::widget_detail::route_event(b.tree, b.snap.get(), input::MouseButton{at, input::buttons::left, false});
        b.frame();
        REQUIRE(!b.m.pressed.empty());
        CHECK(b.m.pressed.back() == link);
        CHECK(b.m.d.selected_link() == link);
    }
}

TEST_CASE("frames left open or closed twice, and an empty diagram, still draw") {
    struct Odd {
        nodes::Diagram d;
        Odd() {
            d.set_sequence(true);
            d.close_frame();
            d.add_section("nowhere");
            const auto a = d.add({.title = "a"});
            d.open_frame("outer");
            d.open_frame("inner");
            d.connect(a, a, {.label = "self"});
        }
        void view(app::WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    app::WidgetTree tree{m};
    CHECK(tree.build_snapshot(800, 600, 1));
    m.d.clear();
    CHECK(tree.build_snapshot(800, 600, 2));
}

TEST_CASE("a message between two heads still in the same place points right") {
    struct Stacked {
        nodes::Diagram d;
        Stacked() {
            d.set_sequence(true);
            const auto a = d.add({.title = "same"}), b = d.add({.title = "same"});
            d.connect(a, b, {.label = "hi"});
        }
        void view(app::WidgetTree::ViewBuilder& vb) { vb.diagram(d); }
    } m;
    app::WidgetTree tree{m};
    const auto snap = tree.build_snapshot(800, 600, 1);
    std::size_t heads = 0;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands)
            if (auto* p = std::get_if<FilledPolygon>(&c); p && p->points.size() == 3) {
                ++heads;
                CHECK(p->points[1].x < p->points[0].x);
                CHECK(p->points[2].x < p->points[0].x);
            }
    CHECK(heads == 1);
}
