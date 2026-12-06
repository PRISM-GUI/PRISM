// Hidden widgets: no space in the layout, no paint, no input, out of the focus chain.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/access_tree.hpp>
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

// --- splits that were dragged or restored, trailing and all-hidden panes ---

namespace {
struct Engaged {
    Field<SplitSizes> sizes{{.value = {100.f, 100.f, 100.f}}};
    Field<bool> show_middle{true};
    Field<Button> a{{"A"}};
    Field<Button> b{{"B"}};
    Field<Button> c{{"C"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.remember_split(sizes);
            vb.widget(a);
            vb.handle();
            vb.widget(b).visible(show_middle);
            vb.handle();
            vb.widget(c);
        });
    }
};

struct EngagedFixture {
    Engaged model;
    WidgetTree tree{model};
    uint64_t v = 0;
    std::unique_ptr<SceneSnapshot> snap;
    EngagedFixture() { settle(); }
    void settle() {
        for (int i = 0; i < 4; ++i) {
            snap = tree.build_snapshot(500, 100, ++v);
            tree.clear_dirty();
        }
    }
    float right_of_c() const {
        auto r = *find_widget_rect(*snap, tree.leaf_ids().back());
        return r.origin.x.raw() + r.extent.w.raw();
    }
};
}

TEST_CASE("an engaged split with a hidden pane leaves no blank space, and refills when it returns") {
    EngagedFixture f;
    const float full = f.right_of_c();
    f.model.show_middle.set(false);
    f.settle();
    CHECK(f.right_of_c() == doctest::Approx(full).epsilon(0.01));
    f.model.show_middle.set(true);
    f.settle();
    CHECK(f.right_of_c() == doctest::Approx(full).epsilon(0.01));
    CHECK(find_widget_rect(*f.snap, f.tree.leaf_ids()[1]).has_value());
}

namespace {
struct Trailing {
    Field<bool> never{false};
    Field<Button> a{{"A"}};
    Field<Button> b{{"B"}};
    Field<Button> c{{"C"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.widget(a);
            vb.handle();
            vb.widget(b).visible(never);
            vb.handle();
            vb.widget(c).visible(never);
        });
    }
};
struct Alone {
    Field<Button> a{{"A"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.hstack([&] { vb.widget(a); }); }
};
struct AllHidden {
    Field<bool> never{false};
    Field<Button> a{{"A"}};
    Field<Button> b{{"B"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.widget(a).visible(never);
            vb.handle();
            vb.widget(b).visible(never);
        });
    }
};
struct Empty {
    Field<Button> a{{"A"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.hstack([&] {}); }
};
template <typename M>
std::size_t drawn_entries() {
    M model;
    WidgetTree tree{model};
    return tree.build_snapshot(500, 100, 1)->geometry.size();
}
}

TEST_CASE("the last panes hidden take their handles with them: no handle dangles at the edge") {
    CHECK(drawn_entries<Trailing>() == drawn_entries<Alone>());
}

TEST_CASE("a split whose panes are all hidden draws nothing, handles included") {
    CHECK(drawn_entries<AllHidden>() == drawn_entries<Empty>());
}

// --- what else a hidden widget must not do ---

namespace {
struct Extras {
    Field<bool> show{true};
    Field<Button> save{{.text = "Save", .shortcut = {keys::s, mods::ctrl}}};
    Field<Button> other{{"Other"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(save).visible(show).tooltip("Write the file").drag_source([] { return 1; });
            vb.widget(other);
        });
    }
};
struct ExtrasFixture {
    Extras model;
    WidgetTree tree{model};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(500, 400, 1);
    uint64_t v = 1;
    WidgetId save() const { return tree.leaf_ids()[0]; }
    void frame() { snap = tree.build_snapshot(500, 400, ++v); }
};
}

TEST_CASE("a hidden button's shortcut does nothing") {
    ExtrasFixture f;
    f.model.show.set(false);
    f.frame();
    route_event(f.tree, f.snap.get(), KeyPress{keys::s, mods::ctrl});
    CHECK(f.model.save.get().click_count == 0);
}

TEST_CASE("the shortcut of a shown button still works") {
    ExtrasFixture f;
    route_event(f.tree, f.snap.get(), KeyPress{keys::s, mods::ctrl});
    CHECK(f.model.save.get().click_count == 1);
}

TEST_CASE("a hidden widget cannot be given the focus from code") {
    ExtrasFixture f;
    f.model.show.set(false);
    f.tree.set_focused(f.save());
    CHECK(f.tree.focused_id() == 0);
}

TEST_CASE("a tooltip armed for a widget that gets hidden is dismissed") {
    ExtrasFixture f;
    f.tree.hover_tooltip(f.save(), Point{X{5}, Y{5}}, TooltipState::clock::now());
    REQUIRE(f.tree.tooltip_wake());
    f.model.show.set(false);
    CHECK_FALSE(f.tree.tooltip_wake());
}

TEST_CASE("a drag whose source gets hidden is cancelled") {
    ExtrasFixture f;
    const auto rect = *find_widget_rect(*f.snap, f.save());
    const Point at{rect.origin.x + DX{3}, rect.origin.y + DY{3}};
    f.tree.arm_drag(f.save(), at, Placed{rect});
    REQUIRE(f.tree.start_drag_at(Point{at.x + DX{40}, at.y}));
    REQUIRE(f.tree.dragging());
    f.model.show.set(false);
    CHECK_FALSE(f.tree.dragging());
}

TEST_CASE("a hidden widget is not announced to assistive technology") {
    ExtrasFixture f;
    auto names = [&] {
        std::vector<std::string> out;
        for (const auto& n : prism::app::build_access_tree(f.tree).children) out.push_back(n.info.name);
        return out;
    };
    REQUIRE(names().size() == 2);
    f.model.show.set(false);
    CHECK(names().size() == 1);
}

namespace {
struct Anchored {
    Field<bool> show{false};
    Field<Popup> prefs{{.open = false, .modal = false}};
    Field<Button> ok{{"OK"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.visible_if(show, [&] { vb.popup(prefs, [&](WidgetTree::ViewBuilder& p) { p.widget(ok); }); });
        });
    }
};
}

TEST_CASE("a popup the model opens for a hidden anchor does not show") {
    Anchored model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(500, 400, 1);
    model.prefs.set({.open = true, .modal = false});
    snap = tree.build_snapshot(500, 400, 2);
    CHECK(snap->overlay_geometry.empty());
}

// --- containers that read their children by position ---

namespace {
struct Stacked {
    Field<bool> show{false};
    Field<Button> base{{"Base"}};
    Field<Button> first{{"First"}};
    Field<Button> second{{"Second"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.layers(
            [] {
                return std::vector<Rect>{Rect{Point{X{10}, Y{10}}, Size{Width{80}, Height{30}}},
                                         Rect{Point{X{200}, Y{100}}, Size{Width{80}, Height{30}}}};
            },
            [&] {
                vb.widget(base);
                vb.widget(first).visible(show);
                vb.widget(second);
            });
    }
};
}

TEST_CASE("hiding a layer leaves the later layers where they were") {
    auto second_layer = [](bool show_first) {
        Stacked model;
        model.show.set(show_first);
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(500, 400, 1);
        return *find_widget_rect(*snap, tree.leaf_ids()[2]);
    };
    const auto shown = second_layer(true);
    const auto hidden = second_layer(false);
    CHECK(hidden.origin.x.raw() == doctest::Approx(shown.origin.x.raw()));
    CHECK(hidden.origin.y.raw() == doctest::Approx(shown.origin.y.raw()));
}

// --- inside a scroll view ---

namespace {
struct Scrolled {
    Field<bool> show{false};
    Field<Button> a{{"A"}};
    Field<Button> b{{"B"}};
    Field<Button> c{{"C"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] {
            vb.widget(a);
            vb.widget(b).visible(show);
            vb.widget(c);
        });
    }
};
}

TEST_CASE("in a scroll view a hidden widget takes no room either") {
    auto gap_a_to_next = [](bool show_b) {
        Scrolled model;
        model.show.set(show_b);
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(500, 400, 1);
        auto ids = tree.leaf_ids();
        const auto a = *find_widget_rect(*snap, ids[0]);
        const auto next = *find_widget_rect(*snap, ids[show_b ? 1 : 2]);
        return next.origin.y.raw() - (a.origin.y.raw() + a.extent.h.raw());
    };
    Scrolled hidden;
    WidgetTree tree{hidden};
    auto snap = tree.build_snapshot(500, 400, 1);
    CHECK_FALSE(find_widget_rect(*snap, tree.leaf_ids()[1]));
    CHECK(gap_a_to_next(false) == doctest::Approx(gap_a_to_next(true)));
}
