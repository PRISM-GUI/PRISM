// Light dismiss (a container told when a press or the focus lands outside it, or Escape inside)
// and resting hover (a container told when the pointer has rested on it a moment): what the
// dock's auto-hidden panels open and close with.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <chrono>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using namespace std::chrono_literals;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Panel {
    Field<TextField<>> outside{{.value = "outside"}};
    Field<TextField<>> inside{{.value = "inside"}};
    Field<Label<>> tab{{"TAB"}};
    int dismissed = 0, rested = 0;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(outside);
            vb.dismissable([this] { ++dismissed; }, [&] { vb.widget(inside); });
            vb.rests([this] { ++rested; }, [&] { vb.widget(tab); });
        });
    }
};

std::optional<Point> centre_of(const SceneSnapshot& snap, std::string_view text) {
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i)
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return snap.geometry[i].second.center();
    return std::nullopt;
}

void click(WidgetTree& tree, const SceneSnapshot& snap, Point p) {
    route_event(tree, &snap, MouseButton{p, buttons::left, true});
    route_event(tree, &snap, MouseButton{p, buttons::left, false});
}
}  // namespace

TEST_CASE("a press outside a dismissable runs its on_outside, and the press still reaches its target") {
    Panel m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 300, 1);
    auto out = centre_of(*snap, "outside");
    REQUIRE(out);
    click(tree, *snap, *out);
    CHECK(m.dismissed == 1);
    CHECK(tree.focused_id() != 0);   // the text field got the press: it has the focus
}

TEST_CASE("a press inside a dismissable does not run it") {
    Panel m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 300, 1);
    auto in = centre_of(*snap, "inside");
    REQUIRE(in);
    click(tree, *snap, *in);
    CHECK(m.dismissed == 0);
}

TEST_CASE("focus moving out of a dismissable with Tab runs it") {
    Panel m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 300, 1);
    click(tree, *snap, *centre_of(*snap, "inside"));
    REQUIRE(m.dismissed == 0);
    route_event(tree, snap.get(), KeyPress{keys::tab, 0});   // to the next field: wraps to "outside"
    CHECK(m.dismissed == 1);
}

TEST_CASE("Escape with the focus inside a dismissable runs it; outside it does not") {
    Panel m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 300, 1);
    click(tree, *snap, *centre_of(*snap, "inside"));
    route_event(tree, snap.get(), KeyPress{keys::escape, 0});
    CHECK(m.dismissed == 1);
    click(tree, *snap, *centre_of(*snap, "outside"));   // runs it once more, as a press outside
    REQUIRE(m.dismissed == 2);
    route_event(tree, snap.get(), KeyPress{keys::escape, 0});
    CHECK(m.dismissed == 2);
}

TEST_CASE("the pointer resting 400 ms on a node runs its on_rest once; leaving before does not") {
    Panel m;
    WidgetTree tree{m};
    auto t0 = TooltipState::clock::time_point{} + 1h;
    auto now = t0;
    tree.set_clock([&] { return now; });
    auto snap = tree.build_snapshot(400, 300, 1);
    auto tab = centre_of(*snap, "TAB");
    auto out = centre_of(*snap, "outside");
    REQUIRE(tab);
    route_event(tree, snap.get(), MouseMove{*tab});
    REQUIRE(tree.next_wake());
    CHECK(*tree.next_wake() <= t0 + 400ms);
    now = t0 + 300ms;
    tree.tick(now);
    CHECK(m.rested == 0);
    now = t0 + 400ms;
    tree.tick(now);
    CHECK(m.rested == 1);
    now = t0 + 900ms;
    tree.tick(now);
    CHECK(m.rested == 1);   // once
    // Leaving before the delay: nothing.
    route_event(tree, snap.get(), MouseMove{*out});
    now = t0 + 1s;
    route_event(tree, snap.get(), MouseMove{*tab});
    now = t0 + 1s + 200ms;
    route_event(tree, snap.get(), MouseMove{*out});
    now = t0 + 3s;
    tree.tick(now);
    CHECK(m.rested == 1);
}

TEST_CASE("a press cancels the rest under way: a click is not also a rest") {
    Panel m;
    WidgetTree tree{m};
    auto t0 = TooltipState::clock::time_point{} + 1h;
    auto now = t0;
    tree.set_clock([&] { return now; });
    auto snap = tree.build_snapshot(400, 300, 1);
    auto tab = centre_of(*snap, "TAB");
    REQUIRE(tab);
    route_event(tree, snap.get(), MouseMove{*tab});
    now = t0 + 100ms;
    click(tree, *snap, *tab);
    now = t0 + 600ms;
    tree.tick(now);
    CHECK(m.rested == 0);
}

namespace {
// A side part, there when there is room for it; `narrow_with_it` makes the parts fight: the side part takes the room
// that made it appear.
struct Roomy {
    Field<Label<>> main{{"MAIN"}};
    Field<Label<>> side{{"SIDE"}};
    Field<bool> wide{false};
    std::vector<float> told;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.measured([this](float w) { told.push_back(w); wide.set(w >= 500.f); }, [&] {
            vb.widget(main);
            vb.visible_if(wide, [&] { vb.widget(side); });
        });
    }
};
struct Restless {
    Field<TextField<>> main{{.value = "MAIN"}};
    Field<TextField<>> side{{.value = "SIDE"}};
    Field<bool> wide{false};
    int told = 0;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.measured([this](float w) { ++told; wide.set(w >= 390.f); }, [&] { vb.widget(main); });
            vb.visible_if(wide, [&] { vb.vstack([&] { vb.widget(side); }); });
        });
    }
};
}  // namespace

TEST_CASE("a measured column tells its width once, and again when it changes") {
    Roomy m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(700, 300, 1);
    CHECK(m.told.size() == 1);
    CHECK_FALSE(centre_of(*snap, "SIDE"));
    tree.clear_dirty();
    CHECK(tree.any_dirty());   // the next frame shows what the callback set
    snap = tree.build_snapshot(700, 300, 2);
    CHECK(centre_of(*snap, "SIDE"));
    CHECK(m.told.size() == 1);
    tree.clear_dirty();
    CHECK_FALSE(tree.any_dirty());
    (void)tree.build_snapshot(400, 300, 3);
    CHECK(m.told.size() == 2);
    CHECK_FALSE(m.wide.get());
}

TEST_CASE("a layout whose width goes back and forth is left alone after a few frames") {
    Restless m;
    WidgetTree tree{m};
    for (int i = 1; i <= 40; ++i) {
        (void)tree.build_snapshot(400, 300, static_cast<std::uint64_t>(i));
        tree.clear_dirty();
    }
    CHECK(m.told > 3);
    CHECK(m.told < 12);
    const int before = m.told;
    (void)tree.build_snapshot(900, 300, 41);   // room for both: told again
    CHECK(m.told > before);
}
