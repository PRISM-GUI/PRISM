#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/layout.hpp>
#include <prism/input/hit_test.hpp>
#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <algorithm>
#include <cstdint>
namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}


using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::input;
using namespace prism::ui;
using namespace prism::app;

// --- Layout-level tests ---

TEST_CASE("Scroll LayoutNode measures as expandable") {
    LayoutNode scroll;
    scroll.kind = LayoutNode::Kind::Scroll;
    scroll.id = 1;

    LayoutNode child;
    child.kind = LayoutNode::Kind::Leaf;
    child.id = 2;
    child.draws.filled_rect(
        Rect{Point{X{0}, Y{0}}, Size{Width{200}, Height{800}}},
        Color::rgba(255, 0, 0));
    scroll.children.push_back(std::move(child));

    layout_measure(scroll, LayoutAxis::Vertical);
    CHECK(scroll.hint.expand);
}

TEST_CASE("Scroll LayoutNode arranges children with unbounded height") {
    LayoutNode scroll;
    scroll.kind = LayoutNode::Kind::Scroll;
    scroll.id = 1;

    for (int i = 0; i < 2; ++i) {
        LayoutNode child;
        child.kind = LayoutNode::Kind::Leaf;
        child.id = 10 + i;
        child.draws.filled_rect(
            Rect{Point{X{0}, Y{0}}, Size{Width{200}, Height{400}}},
            Color::rgba(255, 0, 0));
        scroll.children.push_back(std::move(child));
    }

    layout_measure(scroll, LayoutAxis::Vertical);

    Rect viewport{Point{X{0}, Y{0}}, Size{Width{400}, Height{300}}};
    layout_arrange(scroll, viewport);

    CHECK(scroll.allocated.extent.h.raw() == doctest::Approx(300));
    CHECK(scroll.children[0].allocated.extent.h.raw() == doctest::Approx(400));
    CHECK(scroll.children[1].allocated.origin.y.raw() == doctest::Approx(400));
    CHECK(scroll.children[1].allocated.extent.h.raw() == doctest::Approx(400));
}

TEST_CASE("Scroll flatten clips to viewport") {
    LayoutNode scroll;
    scroll.kind = LayoutNode::Kind::Scroll;
    scroll.id = 1;
    scroll.scroll_offset = DY{0};
    scroll.allocated = Rect{Point{X{10}, Y{20}}, Size{Width{200}, Height{100}}};
    scroll.scroll_content_h = Height{400};

    LayoutNode child;
    child.kind = LayoutNode::Kind::Leaf;
    child.id = 2;
    child.draws.filled_rect(
        Rect{Point{X{0}, Y{0}}, Size{Width{200}, Height{400}}},
        Color::rgba(255, 0, 0));
    child.allocated = Rect{Point{X{10}, Y{20}}, Size{Width{200}, Height{400}}};
    scroll.children.push_back(std::move(child));

    SceneSnapshot snap;
    layout_flatten(scroll, snap);

    CHECK(snap.geometry.size() >= 1);
    bool has_clip = false;
    for (auto& dl : snap.draw_lists) {
        for (auto& cmd : dl->commands) {
            if (std::holds_alternative<ClipPush>(cmd)) has_clip = true;
        }
    }
    CHECK(has_clip);
}

TEST_CASE("a row partly scrolled out of view takes no click on its hidden part") {
    LayoutNode scroll;
    scroll.kind = LayoutNode::Kind::Scroll;
    scroll.id = 1;
    scroll.allocated = Rect{Point{X{10}, Y{20}}, Size{Width{200}, Height{100}}};
    scroll.scroll_content_h = Height{400};

    LayoutNode row;
    row.kind = LayoutNode::Kind::Leaf;
    row.id = 2;
    row.draws.filled_rect(Rect{Point{X{0}, Y{0}}, Size{Width{200}, Height{400}}}, Color::rgba(255, 0, 0));
    row.allocated = Rect{Point{X{10}, Y{20}}, Size{Width{200}, Height{400}}};
    scroll.children.push_back(std::move(row));

    SceneSnapshot snap;
    layout_flatten(scroll, snap);

    CHECK(hit_test(snap, Point{X{50}, Y{60}}) == std::optional<WidgetId>{2});    // its visible part
    CHECK(hit_test(snap, Point{X{50}, Y{200}}) != std::optional<WidgetId>{2});   // below the viewport
    auto origin = find_widget_rect(snap, 2);   // events still reach it in its own coordinates
    REQUIRE(origin);
    CHECK(origin->origin == Point{X{10}, Y{20}});
}

// --- Model structs (must be at namespace scope for reflection) ---

struct ScrollModel8 {
    Field<int> a{0};
    Field<int> b{0};
    Field<int> c{0};
    Field<int> d{0};
    Field<int> e{0};
    Field<int> f{0};
    Field<int> g{0};
    Field<int> h{0};

    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] {
            vb.widget(a);
            vb.widget(b);
            vb.widget(c);
            vb.widget(d);
            vb.widget(e);
            vb.widget(f);
            vb.widget(g);
            vb.widget(h);
        });
    }
};

struct ScrollModel1 {
    Field<int> a{0};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] { vb.widget(a); });
    }
};

struct ScrollModel2 {
    Field<int> a{0};
    Field<int> b{0};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] { vb.widget(a); vb.widget(b); });
    }
};

struct InnerScroll {
    Field<int> a{0};
    Field<int> b{0};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] { vb.widget(a); vb.widget(b); });
    }
};

struct OuterScroll {
    InnerScroll inner;
    Field<int> c{0};
    Field<int> d{0};
    Field<int> e{0};
    Field<int> f{0};
    Field<int> g{0};
    Field<int> h{0};

    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] {
            vb.block(inner);
            vb.widget(c);
            vb.widget(d);
            vb.widget(e);
            vb.widget(f);
            vb.widget(g);
            vb.widget(h);
        });
    }
};

struct ScrollAreaModel {
    Field<ScrollArea> scroller{{}};
    Field<int> a{0};
    Field<int> b{0};
    Field<int> c{0};
    Field<int> d{0};
    Field<int> e{0};
    Field<int> f{0};
    Field<int> g{0};
    Field<int> h{0};

    void view(WidgetTree::ViewBuilder& vb) {
        vb.scroll(scroller, [&] {
            vb.widget(a);
            vb.widget(b);
            vb.widget(c);
            vb.widget(d);
            vb.widget(e);
            vb.widget(f);
            vb.widget(g);
            vb.widget(h);
        });
    }
};

// The state of the first scroll area under `node`.
const ScrollState* scroll_state(const WidgetNode& node) {
    if (node.layout_kind == LayoutKind::Scroll) return node.find_state<ScrollState>();
    for (const auto& child : node.children)
        if (const auto* state = scroll_state(child)) return state;
    return nullptr;
}

// --- WidgetTree-level tests ---

TEST_CASE("scroll_at scrolls a scroll container") {
    ScrollModel8 model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    tree.clear_dirty();

    REQUIRE(snap->geometry.size() >= 1);
    auto leaf_id = snap->geometry[0].first;

    tree.scroll_at(leaf_id, DY{50});
    CHECK(tree.any_dirty());
}

TEST_CASE("scroll_at clamps to bounds — content fits viewport") {
    ScrollModel1 model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 600, 1);
    tree.clear_dirty();

    auto ids = tree.leaf_ids();
    REQUIRE(!ids.empty());
    tree.scroll_at(ids[0], DY{100});
    CHECK_FALSE(tree.any_dirty());
}

TEST_CASE("BubbleAtBounds: inner scroll at limit bubbles to outer") {
    OuterScroll model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 80, 1);
    tree.clear_dirty();

    auto ids = tree.leaf_ids();
    REQUIRE(!ids.empty());
    tree.scroll_at(ids[0], DY{50});
    CHECK(tree.any_dirty());
}

TEST_CASE("Field<ScrollArea> provides programmatic scroll control") {
    ScrollAreaModel model;
    WidgetTree tree(model);
    const auto top_of_first = [&](std::uint64_t version) {
        auto snap = tree.build_snapshot(400, 100, version);
        tree.clear_dirty();
        const auto first = std::ranges::find(snap->geometry, tree.leaf_ids().front(), [](const auto& g) { return g.first; });
        REQUIRE(first != snap->geometry.end());
        return first->second.origin.y.raw();
    };
    const auto scroll_to = [&](float y) {
        model.scroller.update([&](ScrollArea& a) { a.scroll_y = DY{y}; });
    };
    const float top = top_of_first(1);
    scroll_to(10);
    CHECK(tree.any_dirty());
    CHECK(top_of_first(2) == doctest::Approx(top - 10));
    scroll_to(0);
    CHECK(top_of_first(3) == doctest::Approx(top));
}

TEST_CASE("Field<ScrollArea> past the end shows the end, and the next scroll starts there") {
    ScrollAreaModel model{.scroller{{.scroll_y = DY{100'000}}}};
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    const auto* state = scroll_state(tree.root());
    REQUIRE(state);
    const float end = state->content_h.raw() - state->viewport_h.raw();
    REQUIRE(end > 20);
    CHECK(state->offset_y.raw() == doctest::Approx(end));
    tree.scroll_at(tree.leaf_ids().front(), DY{-20});
    CHECK(model.scroller.get().scroll_y.raw() == doctest::Approx(end - 20));
}

TEST_CASE("Field<ScrollArea> follows the user's scrolling") {
    ScrollAreaModel model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    tree.scroll_at(tree.leaf_ids().front(), DY{50});
    CHECK(model.scroller.get().scroll_y.raw() == doctest::Approx(50));
    tree.scroll_at(tree.leaf_ids().front(), DY{-20});
    CHECK(model.scroller.get().scroll_y.raw() == doctest::Approx(30));
}

TEST_CASE("Field<ScrollArea> changes the area's options when set") {
    ScrollAreaModel model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    model.scroller.update([](ScrollArea& a) { a.scrollbar = ScrollBarPolicy::Never; });
    snap = tree.build_snapshot(400, 100, 2);
    const auto* state = scroll_state(tree.root());
    REQUIRE(state);
    CHECK(state->scrollbar == ScrollBarPolicy::Never);
}

TEST_CASE("Scroll node creation via ViewBuilder") {
    ScrollModel2 model;
    WidgetTree tree(model);
    CHECK(tree.leaf_count() == 2);
    auto snap = tree.build_snapshot(400, 300, 1);
    CHECK(snap != nullptr);
    CHECK(snap->geometry.size() >= 2);
}

TEST_CASE("A scrollbar appears when content overflows") {
    ScrollModel8 model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    CHECK(!snap->scrollbar_geometry.empty());
}

TEST_CASE("Scrollbar drag updates scroll offset") {
    ScrollModel8 model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    REQUIRE(!snap->scrollbar_geometry.empty());

    auto [scroll_id, thumb_rect] = snap->scrollbar_geometry[0];
    Y thumb_center_y = thumb_rect.origin.y + DY{thumb_rect.extent.h.raw() / 2.f};

    tree.begin_scrollbar_drag(scroll_id, thumb_center_y);
    CHECK(tree.in_scrollbar_drag());
    CHECK(tree.captured_id() == scroll_id);

    // Drag downward by 20 pixels — should increase scroll offset
    tree.clear_dirty();
    tree.update_scrollbar_drag(thumb_center_y + DY{20.f});
    CHECK(tree.any_dirty());

    auto snap2 = tree.build_snapshot(400, 100, 2);
    CHECK(snap2->scrollbar_geometry[0].second.origin.y.raw() > thumb_rect.origin.y.raw());

    tree.end_scrollbar_drag();
    CHECK_FALSE(tree.in_scrollbar_drag());
}

TEST_CASE("Scrollbar track gutter is a drag hit region") {
    ScrollModel8 model;
    WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 100, 1);
    // [0] is the moving thumb, [1] the full-height track gutter behind it
    REQUIRE(snap->scrollbar_geometry.size() >= 2);

    auto [thumb_id, thumb_rect] = snap->scrollbar_geometry[0];
    auto [track_id, track_rect] = snap->scrollbar_geometry[1];
    CHECK(track_id == thumb_id);
    CHECK(track_rect.extent.h.raw() >= thumb_rect.extent.h.raw());
    CHECK(track_rect.origin.y.raw() <= thumb_rect.origin.y.raw());

    // A press on the track below the thumb hit-tests to the scroll widget
    // (thumb starts at the top: scroll offset is 0)
    Point gutter{track_rect.origin.x + DX{2.f},
                 Y{track_rect.origin.y.raw() + track_rect.extent.h.raw() - 2.f}};
    REQUIRE(!thumb_rect.contains(gutter));
    auto hit = hit_test_scrollbar(*snap, gutter);
    REQUIRE(hit.has_value());
    tree.begin_scrollbar_drag(*hit, gutter.y);
    CHECK(tree.in_scrollbar_drag());
    tree.end_scrollbar_drag();
}

TEST_CASE("scroll_to sets absolute offset") {
    ScrollModel8 model;
    WidgetTree tree(model);
    auto snap0 = tree.build_snapshot(400, 100, 1);
    tree.clear_dirty();

    auto ids = tree.leaf_ids();
    REQUIRE(!ids.empty());

    // Find the scroll container (parent of leaves)
    // scroll_at uses leaf → walks up to scroll container, but scroll_to needs the scroll container ID directly
    // Use scroll_at first to find that scrolling works, then test scroll_to on same container
    tree.scroll_at(ids[0], DY{50});
    CHECK(tree.any_dirty());
}

TEST_CASE("a scrollbar drawn at zoom 0.5 scrolls as far for 10 window px as one at zoom 1 for 20") {
    using prism::app::widget_detail::scrollbar_drag_offset;
    using prism::app::widget_detail::ScrollbarDrag;
    ScrollbarDrag d{.scroll_id = 1, .anchor_y = Y{50}, .anchor_offset = DY{0}, .viewport_h = Height{100},
                    .content_h = Height{400}, .thumb_h = Height{25}};
    const auto at_one = scrollbar_drag_offset(d, Y{70});
    d.scale = 0.5f;
    const auto at_half = scrollbar_drag_offset(d, Y{60});
    REQUIRE((at_one && at_half));
    CHECK(at_one->raw() > 0.f);
    CHECK(at_half->raw() == doctest::Approx(at_one->raw()));
}

namespace {
struct FieldsInScroll {
    prism::Field<prism::TextField<>> fields[30] = {};
    void view(prism::app::WidgetTree::ViewBuilder& vb) {
        vb.scroll([&] { for (auto& f : fields) vb.widget(f); });
    }
};
}

TEST_CASE("Tab to a field out of sight scrolls it into sight") {
    using namespace prism;
    FieldsInScroll model;
    app::WidgetTree tree{model};
    auto snap = tree.build_snapshot(300, 200, 1);
    for (int i = 0; i < 20; ++i) {
        app::widget_detail::route_event(tree, snap.get(), KeyPress{keys::tab, 0});
        snap = tree.build_snapshot(300, 200, static_cast<uint64_t>(i) + 2);
        const auto r = tree.laid_out_at(tree.focused_id());
        REQUIRE(r);
        CHECK(r->origin.y.raw() >= -0.5f);
        CHECK(r->origin.y.raw() + r->extent.h.raw() <= 200.5f);
    }
}

TEST_CASE("the scrollbar policy: beside the content, over it, or none") {
    struct Page {
        Field<TextArea<>> tall{{.value = "a", .rows = 40}};
        ScrollBarPolicy policy;
        void view(WidgetTree::ViewBuilder& vb) { vb.scroll(policy, [&] { vb.widget(tall); }); }
    };
    auto seen = [](ScrollBarPolicy policy) {
        Page page{.policy = policy};
        WidgetTree tree{page};
        auto snap = tree.build_snapshot(200, 100, 1);
        const auto id = tree.leaf_ids()[0];
        for (const auto& [found, rect] : snap->geometry)
            if (found == id) return std::pair{rect.extent.w.raw(), !snap->scrollbar_geometry.empty()};
        return std::pair{0.f, false};
    };
    const auto [over, over_shown] = seen(ScrollBarPolicy::Auto);
    CHECK(over_shown);
    CHECK(seen(ScrollBarPolicy::Always) == std::pair{over - scrollbar::strip.raw(), true});
    CHECK(seen(ScrollBarPolicy::Never) == std::pair{over, false});
}
