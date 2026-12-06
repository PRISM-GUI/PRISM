// Hidden widgets: no space in the layout, no paint, no input, out of the focus chain.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Panel {
    Field<bool> show_b{false};
    Field<bool> show_group{true};
    Field<Button> a{{"A"}};
    Field<Button> b{{"B"}};
    Field<Button> c{{"C"}};
    Field<Button> d{{"D"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(a);
            vb.widget(b).visible(show_b);
            vb.widget(c);
            vb.visible_if(show_group, [&] { vb.widget(d); });
        });
    }
};

struct Fixture {
    Panel model;
    WidgetTree tree{model};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(500, 400, 1);
    uint64_t v = 1;
    std::vector<WidgetId> ids = tree.leaf_ids();
    WidgetId a() const { return ids[0]; }
    WidgetId b() const { return ids[1]; }
    WidgetId c() const { return ids[2]; }
    WidgetId d() const { return ids[3]; }

    void frame() { snap = tree.build_snapshot(500, 400, ++v); }
    std::optional<Rect> rect(WidgetId id) const { return find_widget_rect(*snap, id); }
    Point centre(Rect r) const {
        return Point{r.origin.x + DX{r.extent.w.raw() / 2}, r.origin.y + DY{r.extent.h.raw() / 2}};
    }
    void click_at(Point p) {
        route_event(tree, snap.get(), MouseButton{p, buttons::left, true});
        route_event(tree, snap.get(), MouseButton{p, buttons::left, false});
    }
    void click(WidgetId id) {
        auto r = rect(id);
        REQUIRE(r);
        click_at(centre(*r));
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); }
};
}

TEST_CASE("a hidden widget takes no space: its neighbours close the gap, spacing once") {
    Fixture f;
    CHECK_FALSE(f.rect(f.b()));
    auto a = *f.rect(f.a());
    auto c = *f.rect(f.c());
    float gap = c.origin.y.raw() - (a.origin.y.raw() + a.extent.h.raw());
    CHECK(gap == doctest::Approx(f.tree.theme().spacing));
}

TEST_CASE("showing it again puts it back where it would have been") {
    Fixture f;
    f.model.show_b.set(true);
    f.frame();
    auto a = *f.rect(f.a());
    auto b = *f.rect(f.b());
    auto c = *f.rect(f.c());
    CHECK(b.origin.y.raw() > a.origin.y.raw());
    CHECK(c.origin.y.raw() > b.origin.y.raw());
    CHECK(b.origin.y.raw() == doctest::Approx(a.origin.y.raw() + a.extent.h.raw() + f.tree.theme().spacing));
}

TEST_CASE("toggling keeps the same widget: no rebuild") {
    Fixture f;
    auto before = f.ids;
    f.model.show_b.set(true);
    f.frame();
    f.model.show_b.set(false);
    f.frame();
    CHECK(f.tree.leaf_ids() == before);
}

TEST_CASE("a hidden button gets no click") {
    Fixture f;
    f.model.show_b.set(true);
    f.frame();
    auto at = f.centre(*f.rect(f.b()));
    f.model.show_b.set(false);
    f.frame();
    f.click_at(at);
    CHECK(f.model.b.get().click_count == 0);
}

TEST_CASE("Tab skips a hidden widget") {
    Fixture f;
    f.click(f.a());
    REQUIRE(f.tree.focused_id() == f.a());
    f.key(keys::tab);
    CHECK(f.tree.focused_id() == f.c());
}

TEST_CASE("hiding the focused widget takes its focus away") {
    Fixture f;
    f.click(f.d());
    REQUIRE(f.tree.focused_id() == f.d());
    f.model.show_group.set(false);
    CHECK(f.tree.focused_id() == 0);
}

TEST_CASE("visible_if hides what its function placed") {
    Fixture f;
    REQUIRE(f.rect(f.d()));
    f.model.show_group.set(false);
    f.frame();
    CHECK_FALSE(f.rect(f.d()));
}

namespace {
struct Split3 {
    Field<bool> show_middle{false};
    Field<Button> a{{"A"}};
    Field<Button> b{{"B"}};
    Field<Button> c{{"C"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.widget(a);
            vb.handle();
            vb.widget(b).visible(show_middle);
            vb.handle();
            vb.widget(c);
        });
    }
};
struct Split2 {
    Field<Button> a{{"A"}};
    Field<Button> c{{"C"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] { vb.widget(a); vb.handle(); vb.widget(c); });
    }
};
float gap_between_first_and_last(WidgetTree& tree) {
    auto snap = tree.build_snapshot(500, 100, 1);
    auto ids = tree.leaf_ids();
    auto first = *find_widget_rect(*snap, ids.front());
    auto last = *find_widget_rect(*snap, ids.back());
    return last.origin.x.raw() - (first.origin.x.raw() + first.extent.w.raw());
}
}

TEST_CASE("a hidden pane of a split takes a handle with it, leaving one between the others") {
    Split3 three;
    WidgetTree tree3{three};
    Split2 two;
    WidgetTree tree2{two};
    const float gap3 = gap_between_first_and_last(tree3);
    const float gap2 = gap_between_first_and_last(tree2);
    INFO("gaps: " << gap3 << " vs " << gap2);
    CHECK(gap3 == doctest::Approx(gap2));
}
