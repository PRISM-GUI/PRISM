// ViewBuilder::with_bar: tools over a content, in the middle at the top until the user drags them by their grip.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <string_view>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Page {
    Field<FloatingBar> bar{};
    Field<Label<>> under{{"UNDER"}};
    Field<Button> step{{"STEP"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.with_bar(bar, [&] { vb.widget(under); vb.spacer(); }, [&] { vb.widget(step); });
    }
};

struct Shown {
    Page model;
    WidgetTree tree{model};
    std::uint64_t version = 0;
    std::shared_ptr<SceneSnapshot> snap;
    Shown() { frame(); }
    void frame(float w = 600, float h = 300) {
        snap = tree.build_snapshot(w, h, ++version);
        tree.clear_dirty();
    }
    std::optional<Rect> text(std::string_view words) const {
        for (std::size_t i = 0; i < snap->draw_lists.size(); ++i)
            for (auto& c : snap->draw_lists[i]->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == words) return snap->geometry[i].second;
        return std::nullopt;
    }
    Rect step() const { auto r = text("STEP"); REQUIRE(r); return *r; }
    Point grip() const { const Rect r = step(); return {r.origin.x - DX{12.f}, r.origin.y + DY{10.f}}; }   // just before the first tool
    void press(Point p, bool down, std::uint8_t clicks = 1) {
        MouseButton b{p, buttons::left, down};
        b.clicks = clicks;
        route_event(tree, snap.get(), b);
        frame();
    }
    void drag(Point from, DX dx, DY dy) {
        press(from, true);
        for (int part = 1; part <= 4; ++part) {   // the bar moves under the pointer on the way
            const float f = float(part) / 4.f;
            route_event(tree, snap.get(), MouseMove{{from.x + DX{dx.raw() * f}, from.y + DY{dy.raw() * f}}});
            frame();
        }
        press({from.x + dx, from.y + dy}, false);
    }
};
}   // namespace

TEST_CASE("the bar lies over the content, in the middle at the top, and its tools are hit first") {
    Shown s;
    const Rect step = s.step();
    CHECK(step.origin.x.raw() > 200.f);
    CHECK(step.origin.x.raw() + step.extent.w.raw() < 420.f);
    CHECK(step.origin.y.raw() < 10.f);
    CHECK(s.text("UNDER")->origin.y.raw() < 10.f);   // the content is not pushed down
    const Point in{step.origin.x + DX{5}, step.origin.y + DY{5}};
    s.press(in, true);
    s.press(in, false);
    CHECK(s.model.step.get().click_count == 1);
}

TEST_CASE("a drag by the grip moves it as far as the pointer, and it stays inside") {
    Shown s;
    const Rect before = s.step();
    s.drag(s.grip(), DX{100}, DY{50});
    CHECK(s.step().origin.x.raw() == doctest::Approx(before.origin.x.raw() + 100.f).epsilon(0.01));
    CHECK(s.step().origin.y.raw() == doctest::Approx(before.origin.y.raw() + 50.f).epsilon(0.02));
    s.drag(s.grip(), DX{2000}, DY{-900});
    CHECK(s.model.bar.get().across == 1.f);
    CHECK(s.model.bar.get().down == 0.f);
    CHECK(s.step().origin.x.raw() + s.step().extent.w.raw() <= 600.f);
    s.drag(s.grip(), DX{-30}, DY{0});   // from where it is seen, not from where the pointer went
    CHECK(s.model.bar.get().across < 1.f);
    s.frame(300, 200);
    CHECK(s.step().origin.x.raw() + s.step().extent.w.raw() <= 300.f);
}

TEST_CASE("a double click on the grip brings it back") {
    Shown s;
    s.drag(s.grip(), DX{-120}, DY{60});
    CHECK(s.model.bar.get() != FloatingBar{});
    s.press(s.grip(), true, 2);
    s.press(s.grip(), false, 2);
    CHECK(s.model.bar.get() == FloatingBar{});
}

TEST_CASE("hidden, its tools are neither drawn nor reached by Tab") {
    Shown s;
    s.model.bar.set({.shown = false});
    s.frame();
    CHECK(!s.text("STEP"));
    s.tree.focus_next();
    CHECK(s.tree.focused_id() == 0);
    s.model.bar.set({.shown = true});
    s.frame();
    CHECK(s.text("STEP"));
}
