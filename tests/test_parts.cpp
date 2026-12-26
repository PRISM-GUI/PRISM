// ViewBuilder::part (one of the parts of a page: outlined, its note, a bar while it is chosen, told of the
// presses in it) and with_corner (tools over the top right corner of what they are for).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Page {
    Field<bool> first{false}, second{false}, tools{false};
    Field<std::string> count{"[1]"};
    Field<Label<>> above{{"ABOVE"}}, below{{"BELOW"}};
    Field<Button> run{{"RUN"}};
    std::vector<int> pressed_above, pressed_below;
    int ran = 0;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.with_corner([&] { vb.part([&] { vb.widget(above); }).chosen(first).note(count).on_press([this](int n) { pressed_above.push_back(n); }); },
                           [&] { vb.visible_if(tools, [&] { vb.widget(run); }); });
            vb.part([&] { vb.widget(below); }).chosen(second).on_press([this](int n) { pressed_below.push_back(n); });
        });
    }
};

struct Shown {
    Page model;
    WidgetTree tree{model};
    std::uint64_t version = 0;
    std::shared_ptr<SceneSnapshot> snap;
    Shown() { frame(); }
    void frame() { snap = tree.build_snapshot(400, 300, ++version); tree.clear_dirty(); }
    std::optional<Rect> text(std::string_view words) const {
        for (std::size_t i = 0; i < snap->draw_lists.size(); ++i)
            for (auto& c : snap->draw_lists[i]->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == words) return snap->geometry[i].second;
        return std::nullopt;
    }
    void press(Point p, std::uint8_t clicks = 1) {
        MouseButton b{p, buttons::left, true};
        b.clicks = clicks;
        route_event(tree, snap.get(), b);
        b.pressed = false;
        route_event(tree, snap.get(), b);
        frame();
    }
    int bars() const {   // the chosen parts': filled, in the accent colour
        int n = 0;
        for (const auto& list : snap->draw_lists)
            for (auto& c : list->commands) {
                if (auto* r = std::get_if<RoundedRect>(&c); r && r->thickness <= 0.f && r->color == tree.theme().accent) ++n;
                if (auto* r = std::get_if<FilledRect>(&c); r && r->color == tree.theme().accent) ++n;
            }
        return n;
    }
};
} // namespace

TEST_CASE("a part draws its note, and a bar while it is chosen") {
    Shown s;
    CHECK(s.text("[1]"));
    CHECK(s.bars() == 0);
    s.model.first.set(true);
    s.frame();
    CHECK(s.bars() == 1);
    s.model.count.set("[2]");
    s.model.first.set(false);
    s.model.second.set(true);
    s.frame();
    CHECK(s.text("[2]"));
    CHECK_FALSE(s.text("[1]"));
    CHECK(s.bars() == 1);
}

TEST_CASE("a page scrolls to the part one asks for, and to the top of one taller than it") {
    struct Results {
        Field<Label<>> small{{"SMALL"}}, tall{{"TALL"}}, last{{"LAST"}};
        Field<bool> more{false};
        Field<int> to_small{0}, to_tall{0};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.scroll([&] {
                vb.gap(600);
                vb.part([&] { vb.widget(small); vb.visible_if(more, [&] { vb.gap(100); }); vb.widget(last); }).reveal(to_small);
                vb.part([&] { vb.widget(tall); vb.gap(2000); }).reveal(to_tall);
            });
        }
    } model;
    WidgetTree tree(model);
    std::uint64_t version = 0;
    auto frames = [&](std::chrono::milliseconds after = std::chrono::seconds{1}) {
        static_cast<void>(tree.build_snapshot(400, 300, ++version));
        tree.tick(std::chrono::steady_clock::now() + after);
        return tree.build_snapshot(400, 300, ++version);
    };
    auto top_of = [&](const SceneSnapshot& s, std::string_view words) -> float {
        for (std::size_t i = 0; i < s.draw_lists.size(); ++i)
            for (auto& c : s.draw_lists[i]->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == words) return s.geometry[i].second.origin.y.raw();
        return -1.f;
    };
    CHECK(top_of(*frames(), "SMALL") == -1.f);
    model.to_small.set(1);
    CHECK(top_of(*frames(std::chrono::milliseconds{50}), "SMALL") > 200.f);   // at the bottom of the page: no further than it has to
    model.more.set(true);   // what it shows came just after
    CHECK(top_of(*frames(std::chrono::milliseconds{100}), "LAST") > 200.f);
    CHECK(top_of(*frames(), "SMALL") < 180.f);
    model.to_tall.set(1);
    const float top = top_of(*frames(), "TALL");
    CHECK(top >= 0.f);
    CHECK(top < 40.f);
}

TEST_CASE("a flat button has no box until the pointer is on it, and all of it takes a press") {
    struct Tools {
        Field<Button> flat{{.text = "+", .primary = false, .flat = true}}, boxed{{.text = "-", .primary = false}};
        int pressed = 0;
        void view(WidgetTree::ViewBuilder& vb) { vb.hstack(flat, boxed); }
    } model;
    WidgetTree tree{model};
    const auto ids = tree.leaf_ids();
    auto snap = tree.build_snapshot(200, 50, 1);
    const Rect place = *find_widget_rect(*snap, ids[0]);
    CHECK(place.extent.w.raw() < find_widget_rect(*snap, ids[1])->extent.w.raw());
    auto click = model.flat.on_change().connect([&](const Button&) { ++model.pressed; });
    const Point corner{place.origin.x + DX{2}, place.origin.y + DY{2}};
    route_event(tree, snap.get(), MouseButton{corner, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{corner, buttons::left, false});
    CHECK(model.pressed == 1);
}

TEST_CASE("a part is told of the presses in it, on a widget or beside, and of a double click") {
    Shown s;
    s.press(s.text("BELOW")->center());
    CHECK(s.model.pressed_below == std::vector{1});
    s.press(s.text("BELOW")->center(), 2);
    CHECK(s.model.pressed_below == std::vector{1, 2});
    CHECK(s.model.pressed_above.empty());
    const Rect frame = *s.text("[1]");
    s.press(Point{frame.origin.x + DX{20}, frame.origin.y + DY{10}});   // in the margin
    CHECK(s.model.pressed_above == std::vector{1});
}

TEST_CASE("the tools in a corner lie over it, take their presses, and are out of the way while hidden") {
    Shown s;
    CHECK_FALSE(s.text("RUN"));
    const Rect above = *s.text("[1]"), below = *s.text("BELOW");
    s.model.tools.set(true);
    s.frame();
    const auto run = s.text("RUN");
    REQUIRE(run);
    CHECK(s.text("BELOW")->origin == below.origin);   // nothing moved
    CHECK(run->origin.x.raw() + run->extent.w.raw() <= 400.f);
    CHECK(run->origin.x.raw() > 200.f);
    CHECK(run->origin.y.raw() < above.origin.y.raw() + above.extent.h.raw());
    auto click = s.model.run.on_change().connect([&](const Button&) { ++s.model.ran; });
    s.press(run->center());
    CHECK(s.model.ran == 1);
    CHECK(s.model.pressed_above.empty());   // they are not in the part
}
