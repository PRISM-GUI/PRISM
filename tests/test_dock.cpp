#include <thread>
// Docking (doc/design/drag-and-docking.md, part 2): a layout value the app owns, built into
// splits and tab groups.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/dock_builder.hpp>
#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/dock.hpp>

#include <deque>
#include <map>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

TEST_CASE("a layout is fitted to the panels the app has") {
    DockLayout saved{dock_split(false, {dock_group({"files", "gone"}), dock_group({"editor"})})};
    auto fit = fitted(saved, {"files", "editor", "search"});
    // "gone" no longer exists; "search" is new and joins the first group.
    CHECK(fit.root == dock_split(false, {dock_group({"files", "search"}), dock_group({"editor"})}));
    // A group left empty disappears, and a split left with one part becomes that part.
    auto lone = fitted(saved, {"editor"});
    CHECK(lone.root == dock_group({"editor"}));
    // Nothing saved: every panel in one group.
    CHECK(fitted(DockLayout{}, {"a", "b"}).root == dock_group({"a", "b"}));
}

TEST_CASE("sizes and the shown tab are not structure") {
    auto a = dock_split(false, {dock_group({"x", "y"}), dock_group({"z"})});
    auto b = a;
    b.sizes = {100.f, 300.f};
    b.parts[0].active = 1;
    CHECK(same_structure(a, b));
    b.parts[0].panels = {"y", "x"};
    CHECK_FALSE(same_structure(a, b));
}

TEST_CASE("move_panel: the middle joins a group, an edge splits it") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search"})})};
    // search into files' group
    CHECK(same_structure(move_panel(l, "search", "files", DockZone::Middle).root,
                         dock_split(false, {dock_group({"files", "search"}), dock_group({"editor"})})));
    CHECK(move_panel(l, "search", "files", DockZone::Middle).root.parts[0].active == 1);   // shown
    // search to the right of files: files' group splits side by side
    CHECK(move_panel(l, "search", "files", DockZone::Right).root ==
          dock_split(false, {dock_split(false, {dock_group({"files"}), dock_group({"search"})}), dock_group({"editor"})}));
    // search below editor, in its own group
    CHECK(move_panel(l, "search", "editor", DockZone::Bottom).root ==
          dock_split(false, {dock_group({"files"}), dock_split(true, {dock_group({"editor"}), dock_group({"search"})})}));
    // files above editor: its group, now empty, goes, and the outer split with it
    CHECK(move_panel(l, "files", "editor", DockZone::Top).root ==
          dock_split(true, {dock_group({"files"}), dock_group({"editor", "search"})}));
    // onto its own lone group: nothing to do
    CHECK(move_panel(l, "files", "files", DockZone::Left) == l);
}

TEST_CASE("insert_panel: a tab put before another, in its own group (a reorder) or from another") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search", "log"})})};
    auto first = insert_panel(l, "log", "editor", 0);
    CHECK(first.root.parts[1].panels == std::vector<std::string>{"log", "editor", "search"});
    CHECK(first.root.parts[1].active == 0);   // shown
    auto last = insert_panel(l, "editor", "search", 3);   // past the last tab
    CHECK(last.root.parts[1].panels == std::vector<std::string>{"search", "log", "editor"});
    CHECK(last.root.parts[1].active == 2);
    // From another group: its group, left empty, goes, and the split with it.
    auto moved = insert_panel(l, "files", "search", 1).root;
    CHECK(is_group(moved));
    CHECK(moved.panels == std::vector<std::string>{"editor", "files", "search", "log"});
    // Before itself or right after itself: where it is already.
    CHECK(insert_panel(l, "search", "editor", 1) == l);
    CHECK(insert_panel(l, "search", "editor", 2) == l);
}

TEST_CASE("close_panel keeps a panel aside, fitted leaves it there, show_panel brings it back") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search"})})};
    auto closed = close_panel(l, "files");
    CHECK(closed.root == dock_group({"editor", "search"}));
    CHECK(closed.closed == std::vector<std::string>{"files"});
    CHECK(fitted(closed, {"files", "editor", "search"}).root == dock_group({"editor", "search"}));   // not back
    auto shown = show_panel(closed, "files");
    CHECK(shown.closed.empty());
    CHECK(shown.root.panels == std::vector<std::string>{"editor", "search", "files"});
    CHECK(shown.root.active == 2);
    CHECK(show_panel(l, "files") == l);   // not closed: nothing to do
    // The last one closed leaves an empty dock, and showing one fills it again.
    auto none = close_panel(close_panel(closed, "editor"), "search");
    CHECK(none.root.panels.empty());
    CHECK(show_panel(none, "search").root == dock_group({"search"}));
    // A floating panel closes too.
    DockLayout floating{dock_group({"editor"}), {"files"}};
    CHECK(close_panel(floating, "files").floating.empty());
    CHECK(close_panel(floating, "files").closed == std::vector<std::string>{"files"});
}

TEST_CASE("the zone of a drop: the middle, or the edge it is nearest within a quarter") {
    Size s{Width{400}, Height{200}};
    auto at = [&](float x, float y) { return dock_zone(DropPlace{Point{X{x}, Y{y}}, s}); };
    CHECK(at(200, 100) == DockZone::Middle);
    CHECK(at(20, 100) == DockZone::Left);
    CHECK(at(390, 100) == DockZone::Right);
    CHECK(at(200, 10) == DockZone::Top);
    CHECK(at(200, 190) == DockZone::Bottom);
}

TEST_CASE("the guide: five buttons in a cross at the group's centre, not overlapping") {
    Size s{Width{400}, Height{200}};
    auto guide = dock_guide(s);
    CHECK(guide[0].first == DockZone::Middle);
    CHECK(guide[0].second.center() == Point{X{200}, Y{100}});   // the group's centre
    CHECK(guide[0].second.extent.w.raw() == doctest::Approx(32.f));
    for (std::size_t i = 0; i < guide.size(); ++i) {
        [[maybe_unused]] auto& [zone, r] = guide[i];
        // every button inside the group
        CHECK(r.origin.x.raw() >= 0.f);
        CHECK(r.extent.w.raw() > 0.f);
        CHECK(r.origin.x.raw() + r.extent.w.raw() <= s.w.raw());
        CHECK(r.origin.y.raw() + r.extent.h.raw() <= s.h.raw());
        for (std::size_t j = i + 1; j < guide.size(); ++j) {
            auto cut = r.intersect(guide[j].second);
            CHECK(cut.extent.w.raw() * cut.extent.h.raw() == 0.f);
        }
    }
    // Left/Right in the middle row, Top/Bottom in the middle column.
    CHECK(guide[1].first == DockZone::Left);
    CHECK(guide[2].first == DockZone::Right);
    CHECK(guide[3].first == DockZone::Top);
    CHECK(guide[4].first == DockZone::Bottom);
    CHECK(guide[1].second.center().y.raw() == doctest::Approx(100.f));
    CHECK(guide[2].second.center().y.raw() == doctest::Approx(100.f));
    CHECK(guide[3].second.center().x.raw() == doctest::Approx(200.f));
    CHECK(guide[4].second.center().x.raw() == doctest::Approx(200.f));
    // A small group still gets a cross that fits.
    auto tight = dock_guide(Size{Width{90}, Height{90}});
    CHECK(tight[4].second.origin.y.raw() + tight[4].second.extent.h.raw() <= 90.f);
}

TEST_CASE("a drop on a guide button is that button's zone, even inside the middle region") {
    Size s{Width{400}, Height{200}};
    auto guide = dock_guide(s);
    auto at = [&](Point p) { return dock_zone(DropPlace{p, s}); };
    for (auto& [zone, r] : guide) CHECK(at(r.center()) == zone);
    // The Left button is nowhere near the group's edge: the old rule would say Middle there.
    Point left = guide[1].second.center();
    CHECK(left.x.raw() > s.w.raw() * 0.25f);
    CHECK(left.y.raw() > s.h.raw() * 0.25f);
    CHECK(left.y.raw() < s.h.raw() * 0.75f);
    // Between the buttons, the edge rule still decides.
    CHECK(at(Point{X{200}, Y{40}}) == DockZone::Top);
    CHECK(at(Point{X{200}, Y{100}}) == DockZone::Middle);
    CHECK(at(Point{X{30}, Y{100}}) == DockZone::Left);
}

TEST_CASE("dock_panel_at_edge: a new group along that whole side of the dock") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search"})})};
    CHECK(dock_panel_at_edge(l, "search", DockZone::Left).root ==
          dock_split(false, {dock_group({"search"}),
                             dock_split(false, {dock_group({"files"}), dock_group({"editor"})})}));
    CHECK(dock_panel_at_edge(l, "files", DockZone::Top).root ==
          dock_split(true, {dock_group({"files"}), dock_group({"editor", "search"})}));
    // The dock's only panel: nothing to split it with.
    DockLayout lone{dock_group({"a"})};
    CHECK(dock_panel_at_edge(lone, "a", DockZone::Right) == lone);
    // An unknown, or floating, panel is left where it is.
    CHECK(dock_panel_at_edge(l, "gone", DockZone::Left) == l);
    DockLayout floating{dock_split(false, {dock_group({"files"}), dock_group({"editor"})}), {"search"}};
    CHECK(dock_panel_at_edge(floating, "search", DockZone::Left) == floating);
}

TEST_CASE("one step in from each edge button, a button sends the panel to that edge's side bar") {
    Size s{Width{600}, Height{400}};
    auto bars = dock_side_bar_guide(s);
    REQUIRE(bars.size() == 4);
    CHECK(bars[0].first == DockSide::Left);
    CHECK(bars[0].second.center() == Point{X{60}, Y{200}});
    CHECK(bars[1].first == DockSide::Right);
    CHECK(bars[1].second.center() == Point{X{540}, Y{200}});
    CHECK(bars[2].first == DockSide::Top);
    CHECK(bars[2].second.center() == Point{X{300}, Y{60}});
    CHECK(bars[3].first == DockSide::Bottom);
    CHECK(bars[3].second.center() == Point{X{300}, Y{340}});
    CHECK(dock_side_bar_zone(DropPlace{Point{X{60}, Y{200}}, s}) == DockSide::Left);
    CHECK_FALSE(dock_side_bar_zone(DropPlace{Point{X{24}, Y{200}}, s}));   // the edge button
    CHECK_FALSE(dock_edge_zone(DropPlace{Point{X{60}, Y{200}}, s}));
}

TEST_CASE("the edge buttons: one at the middle of each of the dock's sides") {
    Size s{Width{600}, Height{400}};
    auto guide = dock_edge_guide(s);
    REQUIRE(guide.size() == 4);
    CHECK(guide[0].first == DockZone::Left);
    CHECK(guide[0].second.center() == Point{X{24}, Y{200}});
    CHECK(guide[1].first == DockZone::Right);
    CHECK(guide[1].second.center() == Point{X{576}, Y{200}});
    CHECK(guide[2].first == DockZone::Top);
    CHECK(guide[2].second.center() == Point{X{300}, Y{24}});
    CHECK(guide[3].first == DockZone::Bottom);
    CHECK(guide[3].second.center() == Point{X{300}, Y{376}});
    // Anywhere else on the dock: no edge button.
    CHECK_FALSE(dock_edge_zone(DropPlace{Point{X{300}, Y{200}}, s}));
    CHECK(dock_edge_zone(DropPlace{Point{X{24}, Y{200}}, s}) == DockZone::Left);
    CHECK(dock_edge_zone(DropPlace{Point{X{300}, Y{376}}, s}) == DockZone::Bottom);
}

namespace dock_test {
struct Ide {
    Field<Label<>> files{{"FILES"}};
    Field<TextField<>> editor{{.value = "code"}};
    Field<Label<>> search{{"SEARCH"}};
    Field<DockLayout> layout{{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search"})})}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"files", "Files", [&](WidgetTree::ViewBuilder& p) { p.widget(files); }},
            {"editor", "Editor", [&](WidgetTree::ViewBuilder& p) { p.widget(editor); }},
            {"search", "Search", [&](WidgetTree::ViewBuilder& p) { p.widget(search); }},
        });
    }
};
}  // namespace dock_test

using namespace dock_test;

namespace {
// Where the text itself is drawn (inside a tab bar, the tab's own spot).
std::optional<Point> text_at(const SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return t->origin;
    for (auto& c : snap.overlay.commands)   // an open menu's items: the popup's overlay
        if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return t->origin;
    return std::nullopt;
}

std::optional<Rect> text_rect(const SceneSnapshot& snap, std::string_view text) {
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i)
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return snap.geometry[i].second;
    return std::nullopt;
}

// The drop targets as the tree has them: a group (the one showing `title`'s tab) or the dock.
template <typename Pred>
std::optional<Rect> drop_rect(WidgetTree& tree, WidgetNode& n, Pred&& pred) {
    if (pred(n))
        if (auto r = tree.drop_area_rect(n.id)) return r;
    for (auto& c : n.children)
        if (auto r = drop_rect(tree, c, pred)) return r;
    return std::nullopt;
}

std::optional<Rect> group_rect(WidgetTree& tree, const SceneSnapshot& snap, std::string_view title) {
    auto tab = text_at(snap, title);
    if (!tab) return std::nullopt;
    return drop_rect(tree, tree.root(), [&](WidgetNode& n) {
        auto r = n.drag.zones ? tree.drop_area_rect(n.id) : std::nullopt;
        return r && r->contains(*tab);
    });
}

std::optional<Rect> dock_rect(WidgetTree& tree) {
    return drop_rect(tree, tree.root(), [](WidgetNode& n) { return n.drag.edge_zones; });
}
}

TEST_CASE("the dock builds the layout: groups side by side, a group of two shows tabs") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto files = text_rect(*snap, "FILES"), code = text_rect(*snap, "code");
    REQUIRE(files);
    REQUIRE(code);
    CHECK(code->origin.x.raw() > files->origin.x.raw());   // the second group, on the right
    CHECK(text_rect(*snap, "Editor"));                      // its tab bar
    CHECK(text_rect(*snap, "Search"));
    CHECK_FALSE(text_rect(*snap, "SEARCH"));                // not the shown tab
    CHECK(text_rect(*snap, "Files"));                       // a lone panel has its tab too: its handle
}

TEST_CASE("a nested column of three groups, each a scroll view, shows all three, one above the other") {
    struct Rack {
        Field<Label<>> a{{"AAA"}}, b{{"BBB"}}, c{{"CCC"}}, main{{"MAIN"}};
        Field<Label<>> foot{{"FOOT"}};
        Field<DockLayout> layout{{dock_split(true, {
            dock_split(false, {dock_group({"main"}),
                dock_split(true, {dock_group({"a"}), dock_group({"b"}), dock_group({"c"})}, {0.3f, 0.4f, 0.3f})},
                {0.6f, 0.4f}),
            dock_group({"foot"})}, {0.85f, 0.15f})}};
        void view(WidgetTree::ViewBuilder& vb) {
            auto scrolled = [](Field<Label<>>& f) {
                return [&f](WidgetTree::ViewBuilder& p) { p.scroll([&] { p.widget(f); }); };
            };
            vb.dock(layout, {{"main", "Main", scrolled(main)}, {"a", "A", scrolled(a)},
                             {"b", "B", scrolled(b)}, {"c", "C", scrolled(c)},
                             {"foot", "Foot", scrolled(foot)}});
        }
    } model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(1000, 700, 1);   // right from the first frame (an app's launch, a capture)
    auto a = text_rect(*snap, "AAA"), b = text_rect(*snap, "BBB"), c = text_rect(*snap, "CCC");
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(c);
    CHECK(a->origin.y.raw() < b->origin.y.raw());
    CHECK(b->origin.y.raw() < c->origin.y.raw());
    CHECK(a->origin.x.raw() > 500.f);
    float first = b->origin.y.raw() - a->origin.y.raw(), second = c->origin.y.raw() - b->origin.y.raw();
    CHECK(second == doctest::Approx(first * 4.f / 3.f).epsilon(0.05));   // 0.3 : 0.4 kept
}

TEST_CASE("a new layout rebuilds the dock") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    model.layout.set({dock_split(false, {dock_group({"editor", "search"}), dock_group({"files"})})});
    snap = tree.build_snapshot(600, 400, 2);
    auto files = text_rect(*snap, "FILES"), code = text_rect(*snap, "code");
    REQUIRE(files);
    REQUIRE(code);
    CHECK(files->origin.x.raw() > code->origin.x.raw());   // swapped
}

TEST_CASE("picking a tab writes it into the layout, without rebuilding the dock") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto editor_id = tree.leaf_ids();   // ids before
    auto tab = text_at(*snap, "Search");
    REQUIRE(tab);
    Point p{tab->x + DX{5}, tab->y + DY{5}};
    route_event(tree, snap.get(), MouseButton{p, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{p, buttons::left, false});
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(model.layout.get().root.parts[1].active == 1);
    CHECK(text_rect(*snap, "SEARCH"));
    CHECK(tree.leaf_ids().front() == editor_id.front());   // the files panel was not rebuilt
}

TEST_CASE("dragging the split handle writes the sizes into the layout") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto files = text_rect(*snap, "FILES");
    REQUIRE(files);
    float edge = files->origin.x.raw() + files->extent.w.raw() + 3.f;   // on the handle
    Point p{X{edge}, Y{200}};
    route_event(tree, snap.get(), MouseButton{p, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{X{edge + 40}, Y{200}}});
    route_event(tree, snap.get(), MouseButton{Point{X{edge + 40}, Y{200}}, buttons::left, false});
    auto sizes = model.layout.get().root.sizes;
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] == doctest::Approx(files->extent.w.raw() + 40.f).epsilon(0.05));
}

TEST_CASE("dragging a tab onto a group's edge moves the panel there") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    auto files = text_rect(*snap, "FILES");
    REQUIRE(tab);
    REQUIRE(files);
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    // the files group's right edge (its area spans the whole left column)
    Point to{X{files->origin.x.raw() + 0.9f * 290.f}, Y{200}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    CHECK(tree.desired_cursor() == CursorShape::Default);
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(model.layout.get().root ==
          dock_split(false, {dock_split(false, {dock_group({"files"}), dock_group({"search"})}), dock_group({"editor"})}));
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(text_rect(*snap, "SEARCH"));   // shown in its new place
}

namespace {
// The insertion line drawn in the overlay while dragging: a thin rectangle taller than wide.
std::optional<Rect> insertion_line(const SceneSnapshot& snap, Color accent) {
    for (auto& c : snap.overlay.commands)
        if (auto* f = std::get_if<FilledRect>(&c); f && f->color == accent && f->rect.extent.w.raw() <= 3.f
            && f->rect.extent.h.raw() > 10.f)
            return f->rect;
    return std::nullopt;
}
} // namespace

TEST_CASE("dragging a tab onto the left half of another in its bar puts it before that one") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto search = text_at(*snap, "Search"), editor = text_at(*snap, "Editor");
    REQUIRE(search);
    REQUIRE(editor);
    Point from{search->x + DX{5}, search->y + DY{5}};
    Point to{editor->x + DX{2}, editor->y + DY{5}};   // the start of the Editor tab: before it
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    snap = tree.build_snapshot(600, 400, 2);
    auto line = insertion_line(*snap, tree.theme().accent);
    REQUIRE(line);
    CHECK(line->origin.x.raw() < editor->x.raw());   // at the Editor tab's left edge
    CHECK(line->origin.x.raw() > editor->x.raw() - 20.f);
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(model.layout.get().root.parts[1].panels == std::vector<std::string>{"search", "editor"});
}

TEST_CASE("dropping a tab on another group's tab bar puts it there, between its tabs") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto files = text_at(*snap, "Files"), search = text_at(*snap, "Search");
    REQUIRE(files);
    REQUIRE(search);
    Point from{files->x + DX{5}, files->y + DY{5}};
    Point to{search->x + DX{40}, search->y + DY{5}};   // the right half of Search: after it
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(model.layout.get().root.panels == std::vector<std::string>{"editor", "search", "files"});
}

namespace dock_test {
// The same IDE, its files and search panels closable.
struct ClosableIde {
    Field<Label<>> files{{"FILES"}};
    Field<TextField<>> editor{{.value = "code"}};
    Field<Label<>> search{{"SEARCH"}};
    Field<DockLayout> layout{{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search"})})}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"files", "Files", [&](WidgetTree::ViewBuilder& p) { p.widget(files); }, true},
            {"editor", "Editor", [&](WidgetTree::ViewBuilder& p) { p.widget(editor); }},
            {"search", "Search", [&](WidgetTree::ViewBuilder& p) { p.widget(search); }, true},
        });
    }
};
// Closable panels for the tab menu: files alone in its group; editor, search and log share one.
struct TabMenuIde {
    Field<Label<>> files{{"FILES"}};
    Field<TextField<>> editor{{.value = "code"}};
    Field<Label<>> search{{"SEARCH"}};
    Field<Label<>> log{{"LOG"}};
    Field<DockLayout> layout{{dock_split(false, {dock_group({"files"}), dock_group({"editor", "search", "log"})})}};
    std::vector<std::string> picked;   // "tab: item", for each item of the app's that was chosen
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"files", "Files", [&](WidgetTree::ViewBuilder& p) { p.widget(files); }, true},
            {"editor", "Editor", [&](WidgetTree::ViewBuilder& p) { p.widget(editor); }},
            {"search", "Search", [&](WidgetTree::ViewBuilder& p) { p.widget(search); }, true},
            {"log", "Log", [&](WidgetTree::ViewBuilder& p) { p.widget(log); }, true},
        }, {}, {.items = [](std::string_view) { return std::vector<MenuItem>{{.text = "Copy path"}}; },
                .picked = [&](std::string_view tab, std::string_view item) {
                    picked.push_back(std::string(tab) + ": " + std::string(item));
                }});
    }
};
} // namespace dock_test

namespace {
// The middle of the close button drawn after `title` in its tab: the crossing of its two lines.
std::optional<Point> close_button(const SceneSnapshot& snap, std::string_view title) {
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i) {
        std::optional<Point> text;
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == title) text = t->origin;
        if (!text) continue;
        float next = 1e9f;   // the next tab's title: the button is before it
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->origin.x.raw() > text->x.raw()) next = std::min(next, t->origin.x.raw());
        std::optional<Point> best;
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* l = std::get_if<Line>(&c); l && l->from.x.raw() > text->x.raw() && l->from.x.raw() < next
                && (!best || l->from.x.raw() < best->x.raw()))
                best = Point{X{(l->from.x.raw() + l->to.x.raw()) / 2.f}, Y{(l->from.y.raw() + l->to.y.raw()) / 2.f}};
        return best;
    }
    return std::nullopt;
}
} // namespace

TEST_CASE("a closable panel's tab shows a close button; a click on it closes the panel") {
    ClosableIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    CHECK_FALSE(close_button(*snap, "Editor"));   // not closable
    auto x = close_button(*snap, "Search");
    REQUIRE(x);
    route_event(tree, snap.get(), MouseButton{*x, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*x, buttons::left, false});
    CHECK(model.layout.get().closed == std::vector<std::string>{"search"});
    snap = tree.build_snapshot(600, 400, 2);
    CHECK_FALSE(text_rect(*snap, "Search"));
    CHECK(text_rect(*snap, "Editor"));
}

TEST_CASE("a middle click on a closable tab closes it; on another, nothing") {
    ClosableIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto editor = text_at(*snap, "Editor"), files = text_at(*snap, "Files");
    REQUIRE(editor);
    REQUIRE(files);
    route_event(tree, snap.get(), MouseButton{*editor, buttons::middle, true});
    route_event(tree, snap.get(), MouseButton{*editor, buttons::middle, false});
    CHECK(model.layout.get().closed.empty());
    route_event(tree, snap.get(), MouseButton{*files, buttons::middle, true});
    route_event(tree, snap.get(), MouseButton{*files, buttons::middle, false});
    CHECK(model.layout.get().closed == std::vector<std::string>{"files"});
}

namespace {
void click(WidgetTree& tree, const SceneSnapshot& snap, Point p, uint8_t button) {
    route_event(tree, &snap, MouseButton{p, button, true});
    route_event(tree, &snap, MouseButton{p, button, false});
}

// A point inside the item whose text is drawn at `text`.
Point on_item(Point text) { return Point{text.x + DX{4}, text.y + DY{4}}; }
}

TEST_CASE("a right press on a tab that is not shown, then Close: the panel closes and the shown one stays") {
    TabMenuIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    REQUIRE(tab);
    click(tree, *snap, *tab, buttons::right);
    snap = tree.build_snapshot(600, 400, 2);
    auto item = text_at(*snap, "Close");
    REQUIRE(item);
    click(tree, *snap, on_item(*item), buttons::left);
    CHECK(model.layout.get().closed == std::vector<std::string>{"search"});
    CHECK(model.layout.get().root.parts[1].panels == std::vector<std::string>{"editor", "log"});
    CHECK(model.layout.get().root.parts[1].active == 0);   // the editor is still shown
}

TEST_CASE("Close others closes the other closable tabs of its group, not the tabs of other groups") {
    TabMenuIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *text_at(*snap, "Search"), buttons::right);
    snap = tree.build_snapshot(600, 400, 2);
    auto item = text_at(*snap, "Close others");
    REQUIRE(item);
    click(tree, *snap, on_item(*item), buttons::left);
    CHECK(model.layout.get().closed == std::vector<std::string>{"log"});   // editor is not closable
    CHECK(model.layout.get().root.parts[0].panels == std::vector<std::string>{"files"});
    CHECK(model.layout.get().root.parts[1].panels == std::vector<std::string>{"editor", "search"});
}

TEST_CASE("a tab with no close button has no Close item; Close others is still offered") {
    TabMenuIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *text_at(*snap, "Editor"), buttons::right);
    snap = tree.build_snapshot(600, 400, 2);
    CHECK_FALSE(text_at(*snap, "Close"));
    CHECK(text_at(*snap, "Close others"));
}

TEST_CASE("the app's items come after a separator; picking one reports the tab's name and the item") {
    TabMenuIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *text_at(*snap, "Search"), buttons::right);
    snap = tree.build_snapshot(600, 400, 2);
    auto item = text_at(*snap, "Copy path");
    REQUIRE(item);
    click(tree, *snap, on_item(*item), buttons::left);
    CHECK(model.picked == std::vector<std::string>{"search: Copy path"});
    CHECK(model.layout.get().closed.empty());
}

TEST_CASE("a right press in a panel's content opens no tab menu") {
    TabMenuIde model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *text_at(*snap, "FILES"), buttons::right);
    CHECK(tree.popup_owner() == 0);
}

TEST_CASE("dropping a tab on a group's guide button splits the group that way") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    auto group = group_rect(tree, *snap, "Files");
    REQUIRE(tab);
    REQUIRE(group);
    auto left = dock_guide(group->extent)[1].second;   // the Left button
    Point to{group->origin.x + DX{left.center().x.raw()}, group->origin.y + DY{left.center().y.raw()}};
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(model.layout.get().root ==
          dock_split(false, {dock_split(false, {dock_group({"search"}), dock_group({"files"})}),
                             dock_group({"editor"})}));
}

TEST_CASE("dropping a tab on the dock's edge button docks it along that whole side") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    auto dock = dock_rect(tree);
    REQUIRE(tab);
    REQUIRE(dock);
    auto left = dock_edge_guide(dock->extent)[0].second;
    Point to{dock->origin.x + DX{left.center().x.raw()}, dock->origin.y + DY{left.center().y.raw()}};
    // The button lies over the files group: it still gets the drop, not the group under it.
    auto files_group = group_rect(tree, *snap, "Files");
    REQUIRE(files_group);
    CHECK(files_group->contains(to));
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(model.layout.get().root ==
          dock_split(false, {dock_group({"search"}),
                             dock_split(false, {dock_group({"files"}), dock_group({"editor"})})}));
    snap = tree.build_snapshot(600, 400, 2);
    auto search = text_rect(*snap, "SEARCH"), files = text_rect(*snap, "FILES");
    REQUIRE(search);
    REQUIRE(files);
    CHECK(search->origin.x.raw() < files->origin.x.raw());   // a column of its own, on the left
}

TEST_CASE("dropping a tab on the dock's side bar button auto-hides it on that edge") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    auto dock = dock_rect(tree);
    REQUIRE(tab);
    REQUIRE(dock);
    auto right = dock_side_bar_guide(dock->extent)[1].second;
    Point to{dock->origin.x + DX{right.center().x.raw()}, dock->origin.y + DY{right.center().y.raw()}};
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    REQUIRE(model.layout.get().auto_hidden.size() == 1);
    CHECK(model.layout.get().auto_hidden[0].name == "search");
    CHECK(model.layout.get().auto_hidden[0].side == DockSide::Right);
}

TEST_CASE("a moved panel keeps its widgets: same widget, focus and wiring") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto code = text_rect(*snap, "code");
    REQUIRE(code);
    Point p{code->origin.x + DX{5}, code->origin.y + DY{5}};
    route_event(tree, snap.get(), MouseButton{p, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{p, buttons::left, false});
    auto editor_id = tree.focused_id();
    REQUIRE(editor_id != 0);
    // The editor goes to the left of the files panel: its group is rebuilt elsewhere.
    model.layout.set(move_panel(model.layout.get(), "editor", "files", DockZone::Left));
    snap = tree.build_snapshot(600, 400, 2);
    auto moved = text_rect(*snap, "code");
    REQUIRE(moved);
    CHECK(moved->origin.x.raw() < code->origin.x.raw());   // it did move
    CHECK(tree.focused_id() == editor_id);                  // the same widget, still focused
    route_event(tree, snap.get(), TextInput{"!"});
    CHECK(model.editor.get().value.find('!') != std::string::npos);   // and still wired
}

TEST_CASE("while dragging a tab: the zone is shaded, and the ghost is that tab alone") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    auto files = text_rect(*snap, "FILES");
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{Point{X{files->origin.x.raw() + 0.9f * 290.f}, Y{200}}});
    snap = tree.build_snapshot(600, 400, 2);
    // The right half of the files group, shaded.
    bool shaded = false;
    for (auto& c : snap->overlay.commands)
        if (auto* r = std::get_if<FilledRect>(&c); r && r->color.a < 255 && r->rect.origin.x.raw() > 100.f) shaded = true;
    CHECK(shaded);
    // The drop guide is there too: a button per zone over the group, four on the dock's edges.
    int rounded = 0;
    for (auto& c : snap->overlay.commands) rounded += std::holds_alternative<RoundedRect>(c);
    CHECK(rounded >= 9);
    // The ghost shows "Search" but not the other tab's title.
    int editor_titles = 0, search_titles = 0;
    for (auto& c : snap->overlay.commands)
        if (auto* t = std::get_if<TextCmd>(&c)) {
            editor_titles += t->text == "Editor";
            search_titles += t->text == "Search";
        }
    CHECK(search_titles == 1);
    CHECK(editor_titles == 0);
    route_event(tree, snap.get(), KeyPress{keys::escape, 0});
}

TEST_CASE("the guide is drawn over the dragged tab, on a plate of its own") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    auto group = group_rect(tree, *snap, "Files");
    REQUIRE(tab);
    REQUIRE(group);
    Point centre = group->center();
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{centre});   // on the Middle button
    snap = tree.build_snapshot(600, 400, 2);
    auto& cmds = snap->overlay.commands;
    std::size_t ghost_text = 0, last_button = 0;
    float button = dock_guide(group->extent)[0].second.extent.w.raw();
    bool plate = false;
    for (std::size_t i = 0; i < cmds.size(); ++i) {
        if (auto* t = std::get_if<TextCmd>(&cmds[i]); t && t->text == "Search") ghost_text = i;
        if (auto* r = std::get_if<RoundedRect>(&cmds[i])) {
            last_button = i;
            plate |= r->rect.contains(centre) && r->rect.extent.w.raw() > 2.5f * button;
        }
    }
    CHECK(ghost_text > 0);
    CHECK(last_button > ghost_text);   // the button under the pointer stays visible
    CHECK(plate);                      // the cross reads over any content
    route_event(tree, snap.get(), KeyPress{keys::escape, 0});
}

// --- floating panels ---------------------------------------------------------------------

TEST_CASE("a floating panel is out of the dock's groups; an unknown one is dropped") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor"})}), {"search", "gone"}};
    auto fit = fitted(l, {"files", "editor", "search"});
    CHECK(fit.floating == std::vector<std::string>{"search"});
    CHECK(fit.root == dock_split(false, {dock_group({"files"}), dock_group({"editor"})}));   // not added back
    // A panel both docked and floating counts as docked.
    DockLayout both{dock_group({"files", "search"}), {"search"}};
    CHECK(fitted(both, {"files", "search"}).floating.empty());
}

// --- auto-hidden panels --------------------------------------------------------------------

TEST_CASE("auto_hide_panel takes a panel to the side bar of its nearest edge, remembering its mates") {
    DockLayout l{dock_split(false, {dock_group({"files", "outline"}),
                                    dock_split(true, {dock_group({"editor"}), dock_group({"log"})}),
                                    dock_group({"search"})})};
    CHECK(nearest_side(l.root, "files") == DockSide::Left);
    CHECK(nearest_side(l.root, "search") == DockSide::Right);
    CHECK(nearest_side(l.root, "log") == DockSide::Bottom);
    CHECK(nearest_side(l.root, "editor") == DockSide::Top);
    CHECK(nearest_side(dock_group({"editor"}), "editor") == DockSide::Left);   // no split: the left
    // An IDE: a row of files and editor above a bottom panel. Files touches the top and the left
    // edges: the left, where side panels go; the bottom panel spans the width: the bottom.
    auto ide = dock_split(true, {dock_split(false, {dock_group({"files"}), dock_group({"editor"})}), dock_group({"problems"})});
    CHECK(nearest_side(ide, "files") == DockSide::Left);
    CHECK(nearest_side(ide, "editor") == DockSide::Right);
    CHECK(nearest_side(ide, "problems") == DockSide::Bottom);
    auto hidden = auto_hide_panel(l, "files");
    CHECK(hidden.root.parts[0] == dock_group({"outline"}));
    REQUIRE(hidden.auto_hidden.size() == 1);
    CHECK(hidden.auto_hidden[0] == AutoHidden{"files", DockSide::Left, 0.f, {"outline"}, {}});
    CHECK(auto_hidden_on(hidden, DockSide::Left) == std::vector<std::string>{"files"});
    CHECK(auto_hide_size(hidden.auto_hidden[0]) == 280.f);
    CHECK(auto_hide_size(AutoHidden{"log", DockSide::Bottom}) == 200.f);
    CHECK(auto_hide_size(AutoHidden{"log", DockSide::Bottom, 120.f}) == 120.f);
    // A side asked for, and a place among that side's panels.
    auto two = auto_hide_panel(hidden, "search", DockSide::Left, 0);
    CHECK(auto_hidden_on(two, DockSide::Left) == std::vector<std::string>{"search", "files"});
    // A floating panel, or a closed one, goes too; an unknown one does not.
    DockLayout floating{dock_group({"editor"}), {"files"}};
    CHECK(auto_hide_panel(floating, "files").floating.empty());
    CHECK(auto_hidden_on(auto_hide_panel(floating, "files"), DockSide::Left) == std::vector<std::string>{"files"});
    CHECK(auto_hide_panel(l, "nobody") == l);
}

TEST_CASE("a side tab dropped on another edge moves it there, at the slot") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor"}), dock_group({"search"})})};
    auto both = auto_hide_panel(auto_hide_panel(l, "files"), "search");
    CHECK(auto_hidden_on(both, DockSide::Right) == std::vector<std::string>{"search"});
    auto moved = auto_hide_panel(both, "files", DockSide::Right, 0);
    CHECK(auto_hidden_on(moved, DockSide::Left).empty());
    CHECK(auto_hidden_on(moved, DockSide::Right) == std::vector<std::string>{"files", "search"});
    CHECK(moved.auto_hidden.size() == 2);
    CHECK(moved.root == dock_group({"editor"}));
}

TEST_CASE("dock_auto_hidden puts it back beside its mates, else along its edge") {
    DockLayout l{dock_split(false, {dock_group({"files", "outline"}), dock_group({"editor"})})};
    auto hidden = toggle_auto_open(auto_hide_panel(l, "files"), "files");
    CHECK(hidden.auto_open == "files");
    auto back = dock_auto_hidden(hidden, "files");
    CHECK(back.auto_hidden.empty());
    CHECK(back.auto_open.empty());
    CHECK(back.root == dock_split(false, {DockNode{.panels = {"outline", "files"}, .active = 1}, dock_group({"editor"})}));
    // Its mates gone too: along the left edge of the dock.
    auto alone = dock_auto_hidden(auto_hide_panel(auto_hide_panel(l, "files"), "outline"), "files");
    CHECK(alone.root == dock_split(false, {dock_group({"files"}), dock_group({"editor"})}));
    CHECK(auto_hidden_on(alone, DockSide::Left) == std::vector<std::string>{"outline"});
}

TEST_CASE("a panel alone in its group docks back beside the part next to it") {
    // An IDE: files beside the editor, above a bottom panel. Files alone in its group: it
    // remembers the editor, and comes back to its left, not along the whole left of the dock.
    DockLayout l{dock_split(true, {dock_split(false, {dock_group({"files"}), dock_group({"editor"})}), dock_group({"problems"})})};
    auto hidden = auto_hide_panel(l, "files");
    REQUIRE(hidden.auto_hidden.size() == 1);
    CHECK(hidden.auto_hidden[0].mates.empty());
    CHECK(hidden.auto_hidden[0].beside == "editor");
    CHECK(dock_auto_hidden(hidden, "files").root == l.root);
    // The bottom panel remembers the row above it.
    auto bottom = auto_hide_panel(l, "problems");
    CHECK(bottom.auto_hidden[0].side == DockSide::Bottom);
    CHECK(dock_auto_hidden(bottom, "problems").root ==
          dock_split(true, {dock_split(false, {dock_group({"files"}), dock_group({"editor"})}), dock_group({"problems"})}));
}

TEST_CASE("toggle_auto_open opens one auto-hidden panel at a time; close_auto_open closes it") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor"}), dock_group({"search"})})};
    auto both = auto_hide_panel(auto_hide_panel(l, "files"), "search");
    CHECK(toggle_auto_open(both, "files").auto_open == "files");
    CHECK(toggle_auto_open(toggle_auto_open(both, "files"), "search").auto_open == "search");   // replaces it
    CHECK(toggle_auto_open(toggle_auto_open(both, "files"), "files").auto_open.empty());       // its own tab
    CHECK(toggle_auto_open(both, "editor").auto_open.empty());                                 // not auto-hidden
    CHECK(close_auto_open(toggle_auto_open(both, "files")).auto_open.empty());
}

TEST_CASE("fitted keeps auto-hidden panels out of the groups and drops unknown ones") {
    DockLayout l{dock_group({"editor"})};
    l.auto_hidden = {{"files", DockSide::Left}, {"gone", DockSide::Right}, {"editor", DockSide::Right}};
    l.auto_open = "gone";
    auto fit = fitted(l, {"files", "editor"});
    CHECK(fit.root == dock_group({"editor"}));   // files not added back; editor docked wins
    REQUIRE(fit.auto_hidden.size() == 1);
    CHECK(fit.auto_hidden[0].name == "files");
    CHECK(fit.auto_open.empty());   // only an auto-hidden panel is open
    l.auto_open = "files";
    CHECK(fitted(l, {"files", "editor"}).auto_open == "files");
}

TEST_CASE("a group tab dropped on a group takes an auto-hidden panel out of its side bar") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"editor", "log"})})};
    auto hidden = toggle_auto_open(auto_hide_panel(l, "files"), "files");
    auto joined = move_panel(hidden, "files", "editor", DockZone::Middle);
    CHECK(joined.auto_hidden.empty());
    CHECK(joined.auto_open.empty());
    CHECK(joined.root.panels == std::vector<std::string>{"editor", "log", "files"});
    auto beside = move_panel(hidden, "files", "editor", DockZone::Left);
    CHECK(beside.root == dock_split(false, {dock_group({"files"}), dock_group({"editor", "log"})}));
    auto inserted = insert_panel(hidden, "files", "editor", 0);
    CHECK(inserted.root.panels == std::vector<std::string>{"files", "editor", "log"});
    CHECK(inserted.auto_hidden.empty());
    auto edge = dock_panel_at_edge(hidden, "files", DockZone::Right);
    CHECK(edge.root == dock_split(false, {dock_group({"editor", "log"}), dock_group({"files"})}));
    CHECK(close_panel(hidden, "files").auto_hidden.empty());
    CHECK(close_panel(hidden, "files").closed == std::vector<std::string>{"files"});
}

TEST_CASE("auto-hiding the dock's last panel leaves an empty root") {
    DockLayout l{dock_group({"files"})};
    auto hidden = auto_hide_panel(l, "files");
    CHECK(hidden.root.panels.empty());
    CHECK(hidden.root.parts.empty());
    CHECK(dock_auto_hidden(hidden, "files").root == dock_group({"files"}));
}

TEST_CASE("a left side bar's tabs run down it: the tab under a point, and where a dropped one goes") {
    Theme theme{};
    SideBar bar{.titles = {"Files", "Outline"}, .side = DockSide::Left};
    auto spans = side_tab_spans(bar, theme);
    REQUIRE(spans.size() == 2);
    CHECK(spans[1].first > spans[0].second);
    auto size = side_bar_size(bar, theme);
    CHECK(size.w.raw() == doctest::Approx(side_bar_thickness(theme)));
    CHECK(size.h.raw() > spans[1].second);
    auto mid = [](std::pair<float, float> s) { return (s.first + s.second) / 2.f; };
    CHECK(side_tab_at(bar, theme, Point{X{5}, Y{mid(spans[0])}}) == 0u);
    CHECK(side_tab_at(bar, theme, Point{X{5}, Y{mid(spans[1])}}) == 1u);
    CHECK_FALSE(side_tab_at(bar, theme, Point{X{5}, Y{size.h.raw() + 10.f}}));
    CHECK(side_tab_slot(bar, theme, Point{X{5}, Y{spans[0].first + 1.f}}) == 0u);
    CHECK(side_tab_slot(bar, theme, Point{X{5}, Y{spans[0].second - 1.f}}) == 1u);
    CHECK(side_tab_slot(bar, theme, Point{X{5}, Y{size.h.raw()}}) == 2u);
    // An icon makes its own tab longer, and only that one.
    SideBar with_icon = bar;
    with_icon.icons = {"F"};
    auto longer = side_tab_spans(with_icon, theme);
    CHECK(longer[0].second > spans[0].second);
    CHECK(longer[1].second - longer[1].first == doctest::Approx(spans[1].second - spans[1].first));
    // A top bar runs across.
    SideBar top{.titles = {"Files"}, .side = DockSide::Top};
    CHECK(side_bar_size(top, theme).h.raw() == doctest::Approx(side_bar_thickness(theme)));
    CHECK(side_tab_at(top, theme, Point{X{mid(side_tab_spans(top, theme)[0])}, Y{5}}) == 0u);
}

TEST_CASE("a side tab's icon is upright, before its title as that one reads, and inside the tab") {
    for (const auto side : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
        CAPTURE(static_cast<int>(side));
        struct Model {
            Field<SideBar> bar;
            void view(WidgetTree::ViewBuilder& vb) { vb.widget(bar); }
        } model;
        model.bar.set({.titles = {"Files"}, .icons = {"@"}, .side = side});
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(400, 400, 1);
        std::optional<TextCmd> icon, title;
        for (auto& list : snap->draw_lists)
            for (auto& c : list->commands)
                if (auto* t = std::get_if<TextCmd>(&c)) (t->text == "@" ? icon : title) = *t;
        REQUIRE(icon);
        REQUIRE(title);
        CHECK(icon->angle == 0.f);
        const bool down = side == DockSide::Left || side == DockSide::Right;
        const auto along = [&](const TextCmd& t) { return down ? t.origin.y.raw() : t.origin.x.raw(); };
        CHECK((side == DockSide::Left ? along(*icon) > along(*title) : along(*icon) < along(*title)));
        const auto span = side_tab_spans(model.bar.get(), Theme{})[0];
        CHECK(along(*icon) - 7.f > span.first);
        CHECK(along(*icon) + 7.f < span.second);
    }
}

namespace {
// Stands in for AppContext: records what the dock asks for.
struct Windows {
    std::vector<std::string> opened;
    std::vector<WidgetId> closed;
    std::vector<std::function<void()>> on_closed;
    std::vector<std::function<void(WidgetTree::ViewBuilder&)>> builds;
    void install(WidgetTree& tree) {
        tree.set_window_opener(
            [this](WidgetTree::WindowRequest r) {
                opened.push_back(r.title);
                on_closed.push_back(r.on_closed);
                builds.push_back(r.build);
                if (r.on_opened) r.on_opened(static_cast<prism::app::WindowId>(100 + opened.size()));
            },
            [this](prism::app::WindowId id) { closed.push_back(id); });
    }
};
}

TEST_CASE("a tab dropped outside the window floats its panel in a window of its own") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    Windows windows;
    windows.install(tree);
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    Point from{tab->x + DX{5}, tab->y + DY{5}};
    Point outside{X{700}, Y{200}};   // past the window's right edge
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{outside});
    route_event(tree, snap.get(), MouseButton{outside, buttons::left, false});
    CHECK(model.layout.get().floating == std::vector<std::string>{"search"});
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(windows.opened == std::vector<std::string>{"Search"});
    CHECK_FALSE(text_at(*snap, "Search"));   // no longer a tab here
    // Closing its window docks it again.
    windows.on_closed.front()();
    snap = tree.build_snapshot(600, 400, 3);
    CHECK(model.layout.get().floating.empty());
    CHECK(text_at(*snap, "Search"));
}

namespace {
// The float button at the right end of the tab bar showing `title`: the rightmost small outline.
std::optional<Point> float_button(const SceneSnapshot& snap, std::string_view title) {
    for (auto& dl : snap.draw_lists) {
        bool bar = false;
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == title) bar = true;
        if (!bar) continue;
        std::optional<Rect> best;
        for (auto& c : dl->commands)
            if (auto* r = std::get_if<RectOutline>(&c); r && r->rect.extent.w.raw() < 16.f
                && (!best || r->rect.origin.x.raw() > best->origin.x.raw()))
                best = r->rect;
        if (best) return Point{best->origin.x + DX{best->extent.w.raw() / 2.f}, best->origin.y + DY{best->extent.h.raw() / 2.f}};
    }
    return std::nullopt;
}
} // namespace

TEST_CASE("a double click on a tab floats its panel in a window of its own") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    Windows windows;
    windows.install(tree);
    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "Search");
    REQUIRE(tab);
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, true, 0, 1});
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, false, 0, 1});
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, true, 0, 2});
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, false, 0, 2});
    CHECK(model.layout.get().floating == std::vector<std::string>{"search"});
}

TEST_CASE("the float button at the end of a tab bar floats the panel shown") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    Windows windows;
    windows.install(tree);
    auto snap = tree.build_snapshot(600, 400, 1);
    auto button = float_button(*snap, "Editor");
    REQUIRE(button);
    CHECK(button->x.raw() > 500.f);   // at the bar's right end, past its tabs
    route_event(tree, snap.get(), MouseButton{*button, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*button, buttons::left, false});
    CHECK(model.layout.get().floating == std::vector<std::string>{"editor"});
}

namespace {
// The auto-hide button of the tab bar over `content`: the small outline left of the float button.
std::optional<Point> auto_hide_button(const SceneSnapshot& snap, std::string_view content) {
    auto shown = text_rect(snap, content);
    if (!shown) return std::nullopt;
    std::vector<Rect> outlines;
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i)
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* r = std::get_if<RectOutline>(&c); r && r->rect.extent.w.raw() < 16.f
                && r->rect.origin.x.raw() >= shown->origin.x.raw() - 1.f
                && r->rect.origin.x.raw() < shown->origin.x.raw() + 300.f)
                outlines.push_back(r->rect);
    std::ranges::sort(outlines, {}, [](const Rect& r) { return r.origin.x.raw(); });
    if (outlines.size() < 3) return std::nullopt;   // the float button draws two
    auto r = outlines[outlines.size() - 3];
    return r.center();
}
} // namespace

// --- side bars: auto-hidden panels in the dock -------------------------------------------

namespace {
// Files auto-hidden on the left; it shared its group with Search.
struct Edges {
    Field<Label<>> files{{"FILES"}};
    Field<TextField<>> editor{{.value = "code"}};
    Field<TextField<>> search{{.value = "query"}};
    Field<DockLayout> layout{
        {auto_hide_panel(DockLayout{dock_split(false, {dock_group({"files", "search"}), dock_group({"editor"})})}, "files")}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"files", "Files", [&](WidgetTree::ViewBuilder& p) { p.widget(files); }},
            {"editor", "Editor", [&](WidgetTree::ViewBuilder& p) { p.widget(editor); }},
            {"search", "Search", [&](WidgetTree::ViewBuilder& p) { p.widget(search); }},
        });
    }
};

// Every place `text` is drawn, with the widget drawing it.
std::vector<std::pair<WidgetId, Rect>> drawn(const SceneSnapshot& snap, std::string_view text) {
    std::vector<std::pair<WidgetId, Rect>> out;
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i)
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text && snap.geometry[i].second.extent.w.raw() > 0.f)
                out.push_back(snap.geometry[i]);
    return out;
}

std::optional<Point> tab_text_center(const SceneSnapshot& snap, std::string_view text, bool right = false) {
    std::optional<Point> best;
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text && t->anchor == TextAnchor::Center
                && (!best || (right ? t->origin.x.raw() > best->x.raw() : t->origin.x.raw() < best->x.raw())))
                best = t->origin;
    return best;
}

void press(WidgetTree& tree, const SceneSnapshot& snap, Point p) {
    route_event(tree, &snap, MouseButton{p, buttons::left, true});
    route_event(tree, &snap, MouseButton{p, buttons::left, false});
}
} // namespace

TEST_CASE("a panel auto-hidden shows a side tab, not its group") {
    Edges model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    auto tab = tab_text_center(*snap, "Files");
    REQUIRE(tab);
    CHECK(tab->x.raw() < 30.f);   // on the bar at the window's left edge
    CHECK(drawn(*snap, "FILES").empty());
    CHECK_FALSE(drawn(*snap, "code").empty());
}

TEST_CASE("pressing the side tab opens the panel over the dock, pressing it again closes it") {
    Edges model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    CHECK(model.layout.get().auto_open == "files");
    snap = tree.build_snapshot(900, 400, 2);
    auto files = drawn(*snap, "FILES");
    REQUIRE(files.size() == 1);
    CHECK(files[0].second.origin.x.raw() < 320.f);   // over the dock's left side
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    CHECK(model.layout.get().auto_open.empty());
    snap = tree.build_snapshot(900, 400, 3);
    CHECK(drawn(*snap, "FILES").empty());
}

TEST_CASE("a press in the editor closes the open panel and reaches the editor") {
    Edges model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    snap = tree.build_snapshot(900, 400, 2);
    auto code = drawn(*snap, "code");
    REQUIRE(code.size() == 1);
    Point in_editor{X{800}, code[0].second.center().y};
    press(tree, *snap, in_editor);
    CHECK(model.layout.get().auto_open.empty());
    CHECK(tree.focused_id() == code[0].first);
}

TEST_CASE("Escape in the open panel closes it, and the focus goes with it") {
    Edges model;
    model.layout.set(auto_hide_panel(model.layout.get(), "search"));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    press(tree, *snap, *tab_text_center(*snap, "Search"));   // a text field: it takes the focus
    snap = tree.build_snapshot(900, 400, 2);
    auto search = drawn(*snap, "query");
    REQUIRE(search.size() == 1);
    press(tree, *snap, search[0].second.center());
    REQUIRE(tree.focused_id() == search[0].first);
    REQUIRE(model.layout.get().auto_open == "search");   // a press inside keeps it open
    route_event(tree, snap.get(), KeyPress{keys::escape, 0});
    CHECK(model.layout.get().auto_open.empty());
    CHECK(tree.focused_id() == 0);
}

TEST_CASE("the pin button docks it back beside its mates") {
    Edges model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    snap = tree.build_snapshot(900, 400, 2);
    auto pin = float_button(*snap, "Files");   // the card's own bar: its button docks the panel back
    REQUIRE(pin);
    press(tree, *snap, *pin);
    CHECK(model.layout.get().auto_hidden.empty());
    CHECK(model.layout.get().root ==
          dock_split(false, {DockNode{.panels = {"search", "files"}, .active = 1}, dock_group({"editor"})}));
}

TEST_CASE("dragging a side tab onto the right bar moves it there") {
    Edges model;
    model.layout.set(auto_hide_panel(model.layout.get(), "search", DockSide::Right));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    auto from = tab_text_center(*snap, "Files");
    auto search = tab_text_center(*snap, "Search", true);
    REQUIRE(from);
    REQUIRE(search);
    CHECK(search->x.raw() > 870.f);
    Point to{search->x, search->y - DY{8}};   // the first half of Search's tab: before it
    route_event(tree, snap.get(), MouseButton{*from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from->x + DX{12}, from->y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(auto_hidden_on(model.layout.get(), DockSide::Left).empty());
    CHECK(auto_hidden_on(model.layout.get(), DockSide::Right) == std::vector<std::string>{"files", "search"});
}

TEST_CASE("a group's auto-hide button sends its shown panel to the side bar") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    auto button = auto_hide_button(*snap, "FILES");
    REQUIRE(button);
    press(tree, *snap, *button);
    CHECK(auto_hidden_on(model.layout.get(), DockSide::Left) == std::vector<std::string>{"files"});
    CHECK(model.layout.get().root == dock_group({"editor", "search"}));
}

TEST_CASE("an open panel keeps its widgets across hide and show") {
    Edges model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    snap = tree.build_snapshot(900, 400, 2);
    auto before = drawn(*snap, "FILES");
    REQUIRE(before.size() == 1);
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    snap = tree.build_snapshot(900, 400, 3);
    press(tree, *snap, *tab_text_center(*snap, "Files"));
    snap = tree.build_snapshot(900, 400, 4);
    auto after = drawn(*snap, "FILES");
    REQUIRE(after.size() == 1);
    CHECK(after[0].first == before[0].first);
}

struct SideButton {
    Field<Button> branch{{"main"}};
    Field<Label<>> editor{{"code"}};
    Field<TabBar<>> pages{};
    Field<DockLayout> layout{{auto_hide_panel(DockLayout{dock_split(false, {dock_group({"git"}), dock_group({"editor"})})}, "git")}};
    bool in_tabs = false;
    void view(WidgetTree::ViewBuilder& vb) {
        const auto row = [this](WidgetTree::ViewBuilder& p) { p.hstack([&] { p.widget(branch); p.spacer(); }); };
        vb.dock(layout, {
            {"git", "Git", [this, row](WidgetTree::ViewBuilder& p) {
                if (in_tabs) p.tabs(pages, [&] { p.tab("Changes", row); });
                else p.vstack([&] { row(p); });
            }},
            {"editor", "Editor", [&](WidgetTree::ViewBuilder& p) { p.widget(editor); }},
        });
    }
};

TEST_CASE("a button changed while its side panel is closed shows its new text when it opens") {
    SideButton model;
    SUBCASE("in a page of tabs") { model.in_tabs = true; }
    SUBCASE("in a row") {}
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    std::uint64_t frame = 2;
    const auto toggled = [&] {
        press(tree, *snap, *tab_text_center(*snap, "Git"));
        snap = tree.build_snapshot(900, 400, frame++);
    };
    toggled();
    REQUIRE(drawn(*snap, "main").size() == 1);
    toggled();
    model.branch.set(Button{"a much longer name"});
    SUBCASE("a frame drawn meanwhile") { snap = tree.build_snapshot(900, 400, frame++); }
    SUBCASE("none") {}
    toggled();
    CHECK(drawn(*snap, "a much longer name").size() == 1);
    CHECK(drawn(*snap, "main").empty());
}

TEST_CASE("the pointer resting on a side tab opens its panel") {
    Edges model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto now = TooltipState::clock::time_point{} + std::chrono::hours{1};
    tree.set_clock([&] { return now; });
    auto snap = tree.build_snapshot(900, 400, 1);
    route_event(tree, snap.get(), MouseMove{*tab_text_center(*snap, "Files")});
    now += std::chrono::milliseconds{450};
    tree.tick(now);
    CHECK(model.layout.get().auto_open == "files");
}

TEST_CASE("place_card keeps where a floating panel's card sits; fitted forgets places of docked panels") {
    DockLayout l{dock_group({"editor", "search"})};
    l = float_panel(l, "search");
    CHECK(card_place(l, "search").name == "search");   // a default place, until moved
    l = place_card(l, "search", 50.f, 60.f);
    CHECK(card_place(l, "search").x == 50.f);
    CHECK(card_place(l, "search").y == 60.f);
    l = place_card(l, "search", 70.f, 80.f);
    CHECK(l.places.size() == 1);
    CHECK(card_place(l, "search").x == 70.f);
    CHECK(fitted(dock_panel(l, "search"), {"editor", "search"}).places.empty());
}

namespace {
// Floats `name` with a double click on its tab: in a card, with no window opener.
void float_by_double_click(WidgetTree& tree, std::unique_ptr<SceneSnapshot>& snap, std::string_view name) {
    auto tab = text_at(*snap, name);
    REQUIRE(tab);
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, true, 0, 2});
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, false, 0, 2});
}
} // namespace

TEST_CASE("with no window to open (the browser), a floating panel is a card over the dock") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    CHECK(float_button(*snap, "Editor"));   // floating works here too
    float_by_double_click(tree, snap, "Search");
    CHECK(model.layout.get().floating == std::vector<std::string>{"search"});
    snap = tree.build_snapshot(600, 400, 2);
    snap = tree.build_snapshot(600, 400, 3);
    auto title = text_rect(*snap, "Search"), body = text_rect(*snap, "SEARCH");
    REQUIRE(title);   // the card's title bar
    REQUIRE(body);    // and the panel itself, shown
    CHECK(body->origin.y.raw() > title->origin.y.raw());
    CHECK(text_rect(*snap, "Editor"));   // the dock is still there, under it
}

TEST_CASE("a card lies over the dock: a click on it reaches its widgets") {
    Ide model;
    model.layout.set(place_card(float_panel(model.layout.get(), "editor"), "editor", 20.f, 20.f));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    snap = tree.build_snapshot(600, 400, 2);
    auto code = text_at(*snap, "code");   // the editor's text field, in the card over the files group
    REQUIRE(code);
    route_event(tree, snap.get(), MouseButton{*code, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*code, buttons::left, false});
    route_event(tree, snap.get(), KeyPress{keys::end, 0});
    route_event(tree, snap.get(), TextInput{"!"});
    CHECK(model.editor.get().value == "code!");
}

TEST_CASE("dragging a card's title bar moves the card there") {
    Ide model;
    model.layout.set(place_card(float_panel(model.layout.get(), "search"), "search", 40.f, 40.f));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    snap = tree.build_snapshot(600, 400, 2);
    auto title = text_at(*snap, "Search");
    REQUIRE(title);
    Point from{title->x + DX{4}, title->y + DY{4}}, to{from.x + DX{100}, from.y + DY{50}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(card_place(model.layout.get(), "search").x == doctest::Approx(140.f));
    CHECK(card_place(model.layout.get(), "search").y == doctest::Approx(90.f));
    snap = tree.build_snapshot(600, 400, 3);
    CHECK(text_at(*snap, "Search")->x.raw() == doctest::Approx(title->x.raw() + 100.f));
}

TEST_CASE("dock_floating: a floating panel joins a group, beside it, or along a side of the dock") {
    DockLayout l{dock_split(false, {dock_group({"files", "x"}), dock_group({"editor"})})};
    l = place_card(float_panel(l, "x"), "x", 10.f, 10.f);
    REQUIRE(l.floating == std::vector<std::string>{"x"});
    auto middle = dock_floating(l, "x", "editor", DockZone::Middle);
    CHECK(middle.floating.empty());
    CHECK(middle.places.empty());
    CHECK(middle.root.parts[1].panels == std::vector<std::string>{"editor", "x"});
    CHECK(dock_floating(l, "x", "files", DockZone::Bottom).root ==
          dock_split(false, {dock_split(true, {dock_group({"files"}), dock_group({"x"})}), dock_group({"editor"})}));
    CHECK(dock_floating_at_edge(l, "x", DockZone::Left).root ==
          dock_split(false, {dock_group({"x"}), dock_split(false, {dock_group({"files"}), dock_group({"editor"})})}));
}

namespace {
// Drags the card titled `title` by its title bar and lets it go at `to`.
void drag_card(WidgetTree& tree, std::unique_ptr<SceneSnapshot>& snap, std::string_view title, Point to,
               bool release = true) {
    auto t = text_at(*snap, title);
    REQUIRE(t);
    Point from{t->x + DX{4}, t->y + DY{4}};
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    if (release) route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
}

// A floating "search" card over the IDE, its place away from the groups' centres.
std::unique_ptr<SceneSnapshot> with_search_card(Ide& model, WidgetTree& tree) {
    model.layout.set(place_card(float_panel(model.layout.get(), "search"), "search", 10.f, 300.f));
    auto snap = tree.build_snapshot(600, 400, 1);
    return tree.build_snapshot(600, 400, 2);
}
} // namespace

TEST_CASE("a card let go on a group's middle button joins that group") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = with_search_card(model, tree);
    auto group = group_rect(tree, *snap, "Files");
    REQUIRE(group);
    drag_card(tree, snap, "Search", group->center());
    CHECK(model.layout.get().floating.empty());
    CHECK(model.layout.get().root.parts[0].panels == std::vector<std::string>{"files", "search"});
}

TEST_CASE("a card let go on a group's side button goes beside it") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = with_search_card(model, tree);
    auto group = group_rect(tree, *snap, "Editor");
    REQUIRE(group);
    auto bottom = dock_guide(group->extent)[4].second;   // Bottom
    drag_card(tree, snap, "Search", Point{group->origin.x + DX{bottom.center().x.raw()}, group->origin.y + DY{bottom.center().y.raw()}});
    CHECK(model.layout.get().root ==
          dock_split(false, {dock_group({"files"}), dock_split(true, {dock_group({"editor"}), dock_group({"search"})})}));
}

TEST_CASE("a card let go on one of the dock's edge buttons docks along that side") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = with_search_card(model, tree);
    auto dock = dock_rect(tree);
    REQUIRE(dock);
    auto right = dock_edge_guide(dock->extent)[1].second;
    drag_card(tree, snap, "Search", Point{dock->origin.x + DX{right.center().x.raw()}, dock->origin.y + DY{right.center().y.raw()}});
    CHECK(model.layout.get().floating.empty());
    CHECK(model.layout.get().root.parts.back() == dock_group({"search"}));
}

TEST_CASE("a card dragged over a group shows that group's guide, and moves when let go off it") {
    Ide model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = with_search_card(model, tree);
    auto group = group_rect(tree, *snap, "Files");
    REQUIRE(group);
    Point off{group->origin.x + DX{20}, group->origin.y + DY{60}};   // in the group, far from its guide
    drag_card(tree, snap, "Search", off, false);
    snap = tree.build_snapshot(600, 400, 3);
    float button = dock_guide(group->extent)[0].second.extent.w.raw();
    bool plate = false;
    for (auto& c : snap->overlay.commands)
        if (auto* r = std::get_if<RoundedRect>(&c)) plate |= r->rect.contains(group->center()) && r->rect.extent.w.raw() > 2.5f * button;
    CHECK(plate);
    route_event(tree, snap.get(), MouseButton{off, buttons::left, false});
    CHECK(model.layout.get().floating == std::vector<std::string>{"search"});   // moved, not docked
}

TEST_CASE("a card's dock button puts its panel back in the dock") {
    Ide model;
    model.layout.set(float_panel(model.layout.get(), "search"));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    snap = tree.build_snapshot(600, 400, 2);
    auto button = float_button(*snap, "Search");   // on a card: the same icon, docking it back
    REQUIRE(button);
    route_event(tree, snap.get(), MouseButton{*button, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*button, buttons::left, false});
    CHECK(model.layout.get().floating.empty());
}

TEST_CASE("docking a floating panel from code closes its window") {
    Ide model;
    model.layout.set(float_panel(model.layout.get(), "search"));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    Windows windows;
    windows.install(tree);
    auto snap = tree.build_snapshot(600, 400, 1);
    REQUIRE(windows.opened.size() == 1);
    model.layout.set(dock_panel(model.layout.get(), "search"));
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(windows.closed == std::vector<WidgetId>{101});
    CHECK(text_at(*snap, "Search"));
}

// What a requested window shows, as AppContext builds it: the request's build in a tree of its own.
struct WindowView {
    std::function<void(WidgetTree::ViewBuilder&)> build;
    void view(WidgetTree::ViewBuilder& vb) { build(vb); }
};

TEST_CASE("a floating panel's window has the dock button: it puts the panel back and closes the window") {
    Ide model;
    model.layout.set(float_panel(model.layout.get(), "search"));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    Windows windows;
    windows.install(tree);
    auto snap = tree.build_snapshot(600, 400, 1);
    REQUIRE(windows.builds.size() == 1);

    WindowView shown{windows.builds[0]};
    WidgetTree window{shown};
    window.set_theme(classic_dark_theme());
    auto in_window = window.build_snapshot(480, 360, 1);
    CHECK(text_at(*in_window, "SEARCH"));   // the panel itself, under its bar
    auto button = float_button(*in_window, "Search");
    REQUIRE(button);
    route_event(window, in_window.get(), MouseButton{*button, buttons::left, true});
    route_event(window, in_window.get(), MouseButton{*button, buttons::left, false});
    CHECK(model.layout.get().floating.empty());

    snap = tree.build_snapshot(600, 400, 2);
    CHECK(windows.closed == std::vector<WidgetId>{101});
    CHECK(text_at(*snap, "Search"));
}

TEST_CASE("open_documents: a new document joins its home's group, shown there") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"a.py", "b.py"})})};
    l.root.parts[1].active = 0;
    auto opened = open_documents(l, {"a.py", "b.py", "c.py"}, "a.py");
    CHECK(same_structure(opened.root, dock_split(false, {dock_group({"files"}), dock_group({"a.py", "b.py", "c.py"})})));
    CHECK(opened.root.parts[1].active == 2);
    // Placed already: left where the user put it.
    CHECK(open_documents(opened, {"a.py", "b.py", "c.py"}, "files") == opened);
}

TEST_CASE("open_documents: with no home in the layout, the first group takes it") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"problems"})})};
    auto opened = open_documents(l, {"a.py"}, "gone.py");
    CHECK(same_structure(opened.root, dock_split(false, {dock_group({"files", "a.py"}), dock_group({"problems"})})));
    CHECK(opened.root.parts[0].active == 1);
}

TEST_CASE("open_documents: the first document takes the start panel's place") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"start"})})};
    auto fit = fitted(open_documents(l, {"a.py"}, "start"), {"files", "a.py"});
    CHECK(fit.root == dock_split(false, {dock_group({"files"}), dock_group({"a.py"})}));
}

TEST_CASE("open_documents: a document kept as closed in a saved layout opens again") {
    DockLayout l{dock_group({"files"})};
    l.closed = {"a.py"};
    auto opened = open_documents(l, {"a.py"}, "files");
    CHECK(opened.closed.empty());
    CHECK(same_structure(opened.root, dock_group({"files", "a.py"})));
}

TEST_CASE("show_docked: the panel's group shows it") {
    DockLayout l{dock_split(false, {dock_group({"files"}), dock_group({"a.py", "b.py"})})};
    CHECK(show_docked(l, "b.py").root.parts[1].active == 1);
    CHECK(show_docked(l, "nowhere") == l);
}

namespace dock_test {
// An editor: fixed panels, then one panel per open file, the start panel while none is open.
struct Editor {
    Field<Label<>> files{{"FILES"}};
    Field<Label<>> problems{{"PROBLEMS"}};
    Field<Label<>> start{{"OPEN A FILE"}};
    std::map<std::string, Field<Label<>>> texts;
    std::string version;   // of every page
    List<std::string> open;
    Field<std::string> current{""};
    Field<DockLayout> layout{{dock_split(true, {dock_split(false, {dock_group({"files"}), dock_group({"start"})}),
                                                dock_group({"problems"})})}};
    void opens(const std::string& name) {
        texts.try_emplace(name, Label<>{"TEXT OF " + name});
        open.push_back(name);
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout,
                {{"files", "Files", [&](WidgetTree::ViewBuilder& p) { p.widget(files); }},
                 {"problems", "Problems", [&](WidgetTree::ViewBuilder& p) { p.widget(problems); }}},
                {.names = &open,
                 .title = [](const std::string& name) { return name + "!"; },
                 .build = [&](WidgetTree::ViewBuilder& p, const std::string& name) { p.widget(texts.at(name + version)); },
                 .start = {"start", "Start", [&](WidgetTree::ViewBuilder& p) { p.widget(start); }},
                 .current = &current});
    }
};
}  // namespace dock_test

TEST_CASE("documents: with files open from the start, the one in front in the saved layout is current, or the one asked for is shown") {
    Editor model;
    for (const char* name : {"a.py", "b.py", "c.py"}) model.opens(name);
    DockLayout saved{.root = dock_group({"a.py", "b.py", "c.py"})};
    saved.root.active = 1;
    model.layout.set(saved);

    SUBCASE("the layout decides") {
        WidgetTree tree{model};
        CHECK(model.current.get() == "b.py");
        CHECK(text_rect(*tree.build_snapshot(600, 400, 1), "TEXT OF b.py"));
    }
    SUBCASE("the app does") {
        model.current.set("a.py");
        WidgetTree tree{model};
        CHECK(model.current.get() == "a.py");
        CHECK(text_rect(*tree.build_snapshot(600, 400, 1), "TEXT OF a.py"));
    }
}

TEST_CASE("documents: the start panel stands in until a file opens in its place, then files join the current one") {
    Editor model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    CHECK(text_rect(*snap, "OPEN A FILE"));

    model.opens("a.py");
    snap = tree.build_snapshot(600, 400, 2);
    CHECK_FALSE(text_rect(*snap, "OPEN A FILE"));
    CHECK(text_rect(*snap, "TEXT OF a.py"));
    CHECK(text_rect(*snap, "a.py!"));
    auto top = model.layout.get().root.parts[0];
    CHECK(top.parts[1].panels == std::vector<std::string>{"a.py"});
    CHECK(model.current.get() == "a.py");

    model.opens("b.py");
    snap = tree.build_snapshot(600, 400, 3);
    top = model.layout.get().root.parts[0];
    CHECK(top.parts[1].panels == std::vector<std::string>{"a.py", "b.py"});
    CHECK(top.parts[1].active == 1);
    CHECK(model.current.get() == "b.py");
    CHECK(text_rect(*snap, "TEXT OF b.py"));

    model.current.set("a.py");   // the app shows a file: its tab comes to the front
    snap = tree.build_snapshot(600, 400, 4);
    CHECK(model.layout.get().root.parts[0].parts[1].active == 0);
    CHECK(text_rect(*snap, "TEXT OF a.py"));
}

TEST_CASE("documents: one closed and opened again between two frames shows its new page") {
    Editor model;
    WidgetTree tree{model};
    model.opens("a.py");
    auto snap = tree.build_snapshot(600, 400, 1);
    REQUIRE(text_rect(*snap, "TEXT OF a.py"));
    model.open.erase(0);
    model.texts.try_emplace("a.py, again", Label<>{"NEW PAGE"});
    model.version = ", again";
    model.open.push_back("a.py");
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(text_rect(*snap, "NEW PAGE"));
}

namespace {
struct Typed {
    std::map<std::string, text::Document> texts;
    List<std::string> open;
    Field<Label<>> start{{"OPEN A FILE"}};
    Field<DockLayout> layout{{dock_group({"start"})}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {}, {.names = &open,
                             .build = [&](WidgetTree::ViewBuilder& p, const std::string& name) { p.text_editor(texts[name]); },
                             .start = {"start", "Start", [&](WidgetTree::ViewBuilder& p) { p.widget(start); }}});
    }
};
}

TEST_CASE("documents: one opened again has the keyboard, not the page that was closed") {
    Typed model;
    WidgetTree tree{model};
    const auto opened = [&] {
        model.open.push_back("a.py");
        model.texts["a.py"].focus();
    };
    opened();
    std::uint64_t version = 0;
    const auto drawn = [&] { (void)tree.build_snapshot(600, 400, ++version); };
    drawn();
    model.open.erase(0);
    SUBCASE("frames after") { drawn(); drawn(); }
    SUBCASE("before a frame") {}
    opened();
    drawn();
    tree.dispatch(tree.focused_id(), TextInput{"z"});
    drawn();
    CHECK(model.texts["a.py"].text() == "z");
}

TEST_CASE("documents: a file moved to another group draws the next file there; picking a tab makes it current") {
    Editor model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    model.opens("a.py");
    model.layout.set(move_panel(fitted(model.layout.get(), {"files", "problems", "a.py"}), "a.py", "problems", DockZone::Middle));
    model.opens("b.py");   // beside a.py, now under Problems
    CHECK(model.layout.get().root.parts[1].panels == std::vector<std::string>{"problems", "a.py", "b.py"});

    auto snap = tree.build_snapshot(600, 400, 1);
    auto tab = text_at(*snap, "a.py!");
    REQUIRE(tab);
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*tab, buttons::left, false});
    CHECK(model.current.get() == "a.py");
}

TEST_CASE("documents: a file's close button takes it out of the list; the file shown in its place is current") {
    Editor model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    model.opens("a.py");
    model.opens("b.py");
    auto snap = tree.build_snapshot(600, 400, 1);
    auto x = close_button(*snap, "b.py!");
    REQUIRE(x);
    route_event(tree, snap.get(), MouseButton{*x, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*x, buttons::left, false});
    CHECK(std::vector<std::string>(model.open.begin(), model.open.end()) == std::vector<std::string>{"a.py"});
    CHECK(model.layout.get().closed.empty());
    CHECK(model.current.get() == "a.py");
    snap = tree.build_snapshot(600, 400, 2);
    CHECK_FALSE(text_rect(*snap, "b.py!"));

    model.open.erase(0);   // the last one: the start panel comes back in its place
    snap = tree.build_snapshot(600, 400, 3);
    CHECK(text_rect(*snap, "OPEN A FILE"));
    CHECK(model.layout.get().root.parts[0].parts[1].panels == std::vector<std::string>{"start"});
    CHECK(model.current.get() == "");
}

TEST_CASE("documents: Close on a tab that is not shown closes its file; the shown one stays") {
    Editor model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    model.opens("a.py");
    model.opens("b.py");
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *text_at(*snap, "a.py!"), buttons::right);
    snap = tree.build_snapshot(600, 400, 2);
    auto item = text_at(*snap, "Close");
    REQUIRE(item);
    click(tree, *snap, on_item(*item), buttons::left);
    CHECK(std::vector<std::string>(model.open.begin(), model.open.end()) == std::vector<std::string>{"b.py"});
    CHECK(model.current.get() == "b.py");
}

namespace {
struct NineWide : TextMeasurer {
    float width(std::string_view s, float, FontStyle) const override { return 9.f * static_cast<float>(s.size()); }
    float line_height(float, FontStyle) const override { return 20.f; }
};
const NineWide nine_wide;
}

TEST_CASE("a split sized in pixels fits the window, the theme's spacing around its handles included") {
    struct Shell {
        Field<Label<>> files{{"FILES"}}, code{{"CODE"}}, bottom{{"BOTTOM"}};
        Field<DockLayout> layout{{dock_split(true, {
            dock_split(false, {dock_group({"files"}), dock_group({"code"})}, {240.f, 960.f}),
            dock_group({"bottom"})}, {720.f, 140.f})}};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.dock(layout, {{"files", "Files", [&](WidgetTree::ViewBuilder& p) { p.widget(files); }},
                             {"code", "Code", [&](WidgetTree::ViewBuilder& p) { p.widget(code); }},
                             {"bottom", "Bottom", [&](WidgetTree::ViewBuilder& p) { p.widget(bottom); }}});
        }
    } model;
    WidgetTree tree{model};   // the default theme: room around a split's handles
    tree.set_text_measurer(&nine_wide);
    std::shared_ptr<const SceneSnapshot> snap;
    for (std::uint64_t v = 1; v < 4; ++v) snap = tree.build_snapshot(800, 500, v);
    for (auto& [id, r] : snap->geometry) {
        CHECK(r.origin.x.raw() + r.extent.w.raw() <= 800.5f);
        CHECK(r.origin.y.raw() + r.extent.h.raw() <= 500.5f);
    }
}

TEST_CASE("open_documents leaves an auto-hidden document on its side bar") {
    DockLayout l{dock_group({"a.py", "b.py"})};
    auto hidden = auto_hide_panel(l, "a.py");
    auto opened = open_documents(hidden, {"a.py", "b.py", "c.py"}, "b.py");
    REQUIRE(opened.auto_hidden.size() == 1);
    CHECK(opened.auto_hidden[0].name == "a.py");
    auto expect = dock_group({"b.py", "c.py"});
    expect.active = 1;
    CHECK(opened.root == expect);
}

namespace {
std::size_t dots(const SceneSnapshot& snap) {
    std::size_t n = 0;
    for (auto& dl : snap.draw_lists)
        for (auto& cmd : dl->commands)
            if (auto* c = std::get_if<Circle>(&cmd); c && c->radius == 3.f) ++n;
    return n;
}
} // namespace

TEST_CASE("a panel with news has a dot on its tab until it is shown") {
    Edges model;
    auto l = auto_hide_panel(model.layout.get(), "search");
    l.news = {"search"};
    model.layout.set(l);
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    CHECK(dots(*snap) == 1);
    press(tree, *snap, *tab_text_center(*snap, "Search"));
    snap = tree.build_snapshot(900, 400, 2);
    CHECK(dots(*snap) == 0);
    press(tree, *snap, *tab_text_center(*snap, "Search"));   // closed again: it was seen
    snap = tree.build_snapshot(900, 400, 3);
    CHECK(dots(*snap) == 0);
    CHECK(model.layout.get().news.empty());
}

TEST_CASE("a tab behind another has the dot, the one shown has none; showing it keeps the user's choice") {
    DockLayout l{dock_group({"a", "b"})};
    l.news = {"a", "b", "gone"};
    auto fit = fitted(l, {"a", "b"});
    CHECK(std::ranges::contains(fit.news, std::string{"b"}));
    CHECK_FALSE(std::ranges::contains(fit.news, std::string{"a"}));
    CHECK(fitted(show_docked(fit, "b"), {"a", "b"}).news == std::vector<std::string>{"gone"});
    l.floating = {"gone"};
    forget_seen(l);
    CHECK(l.news == std::vector<std::string>{"b"});
}

TEST_CASE("the dot of a closable tab stands where its close button shows under the pointer") {
    ClosableIde model;
    auto l = model.layout.get();
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    const auto at = close_button(*snap, "Search");
    REQUIRE(at);
    l = model.layout.get();
    l.news = {"search"};
    model.layout.set(l);
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(dots(*snap) == 1);
    CHECK_FALSE(close_button(*snap, "Search"));
    route_event(tree, snap.get(), MouseButton{*at, buttons::left, true});   // a finger: no move before
    route_event(tree, snap.get(), MouseButton{*at, buttons::left, false});
    CHECK(model.layout.get().closed.empty());
    l = model.layout.get();
    l.news = {"search"};
    model.layout.set(l);
    snap = tree.build_snapshot(600, 400, 2);
    route_event(tree, snap.get(), MouseMove{*at});
    snap = tree.build_snapshot(600, 400, 3);
    CHECK(dots(*snap) == 0);
    CHECK(close_button(*snap, "Search"));
}

namespace {
std::vector<prism::render::Polyline> rings(const SceneSnapshot& snap) {
    std::vector<prism::render::Polyline> out;
    for (auto& dl : snap.draw_lists)
        for (auto& cmd : dl->commands)
            if (auto* p = std::get_if<prism::render::Polyline>(&cmd); p && p->points.size() == 13) out.push_back(*p);
    return out;
}
} // namespace

TEST_CASE("a ring turns on the tab or the side bar icon of a busy panel, shown or not, until the app takes it off") {
    Edges model;   // files on a side bar, search and editor docked
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    CHECK(rings(*snap).empty());
    CHECK_FALSE(tree.next_wake());
    auto l = model.layout.get();
    l.busy = {"files", "search"};
    l.news = {"files"};
    model.layout.set(l);
    snap = tree.build_snapshot(900, 400, 2);
    const auto before = rings(*snap);
    CHECK(before.size() == 2);
    CHECK(dots(*snap) == 0);   // the ring is in its place
    const auto wake = tree.next_wake();
    REQUIRE(wake);
    std::this_thread::sleep_until(*wake);
    tree.tick(*wake + std::chrono::milliseconds(50));
    snap = tree.build_snapshot(900, 400, 3);
    CHECK(rings(*snap).size() == 2);
    CHECK(rings(*snap) != before);   // it turned
    l = model.layout.get();
    l.busy.clear();
    model.layout.set(l);
    snap = tree.build_snapshot(900, 400, 4);
    CHECK(rings(*snap).empty());
    CHECK(dots(*snap) == 1);
    tree.tick(std::chrono::steady_clock::now() + std::chrono::seconds(1));
    snap = tree.build_snapshot(900, 400, 5);
    CHECK_FALSE(tree.next_wake());   // nothing is drawn again for nothing
}

TEST_CASE("the tab of a panel with news says what is new, until it is shown") {
    DockLayout l{dock_group({"a", "b"})};
    l.news = {"b"};
    l.news_says = {{"b", "Two tests failed"}, {"a", "seen already"}};
    auto fit = fitted(l, {"a", "b"});
    forget_seen(fit);
    CHECK(app::dock_builder::group_tabs(fit, 0, {"a", "b"}).says == std::vector<std::string>{"", "Two tests failed"});
    fit = show_docked(fit, "b");
    forget_seen(fit);
    CHECK(fit.news_says.empty());
}

TEST_CASE("the app's text for a panel is read on its tab and on its side bar icon, news first") {
    Edges model;
    auto l = auto_hide_panel(model.layout.get(), "search");
    l.tooltips = {{"search", "3 matches"}, {"files", "branch main"}};
    model.layout.set(l);
    WidgetTree tree{model};
    (void)tree.build_snapshot(800, 600, 1);
    auto fit = fitted(l, {"files", "search"});
    CHECK(app::dock_builder::said_by(fit, {"files", "search"}) == std::vector<std::string>{"branch main", "3 matches"});
    fit.news_says = {{"search", "A new match"}};
    CHECK(app::dock_builder::said_by(fit, {"search"}) == std::vector<std::string>{"A new match"});

    Field<SideBar> bar{{.titles = {"Files", "Search"}, .says = {"", "3 matches"}}};
    WidgetNode node;
    const Theme theme = default_theme();
    node.theme = &theme;
    DrawList dl;
    Widget<SideBar>::record(dl, bar, node);
    const auto spans = side_tab_spans(bar.get(), theme);
    const auto read_at = [&](std::size_t i) { return node.tooltip_at(node, Point{X{4}, Y{spans[i].first + 2.f}}); };
    CHECK(read_at(0).empty());
    CHECK(read_at(1) == "3 matches");
}

TEST_CASE("a closed auto-hidden panel keeps no focus, and Tab skips it") {
    Edges model;
    model.layout.set(auto_hide_panel(model.layout.get(), "search"));
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    press(tree, *snap, *tab_text_center(*snap, "Search"));
    snap = tree.build_snapshot(900, 400, 2);
    auto search = drawn(*snap, "query");
    REQUIRE(search.size() == 1);
    press(tree, *snap, search[0].second.center());
    REQUIRE(tree.focused_id() == search[0].first);
    press(tree, *snap, *tab_text_center(*snap, "Search"));   // its own tab closes it: no outside press
    REQUIRE(model.layout.get().auto_open.empty());
    snap = tree.build_snapshot(900, 400, 3);
    CHECK(tree.focused_id() != search[0].first);   // keys must not reach a field nobody sees
    auto code = drawn(*snap, "code");
    REQUIRE(code.size() == 1);
    press(tree, *snap, code[0].second.center());
    REQUIRE(tree.focused_id() == code[0].first);
    for (int i = 0; i < 12; ++i) {   // round the whole ring: never into the hidden field
        route_event(tree, snap.get(), KeyPress{keys::tab, 0});
        CHECK(tree.focused_id() != search[0].first);
    }
}

TEST_CASE("a side tab dragged along its own bar lands in the slot it was dropped in") {
    DockLayout l{dock_group({"editor"})};
    for (auto name : {"a", "b", "c"}) l.closed.push_back(name);
    for (auto name : {"a", "b", "c"}) l = auto_hide_panel(l, name, DockSide::Left);
    // The slot before c, counted on the bar that still holds a: 2.
    auto moved = auto_hide_panel(l, "a", DockSide::Left, 2);
    CHECK(auto_hidden_on(moved, DockSide::Left) == std::vector<std::string>{"b", "a", "c"});
    CHECK(auto_hidden_on(auto_hide_panel(l, "a", DockSide::Left, 1), DockSide::Left)
          == std::vector<std::string>{"a", "b", "c"});   // just after itself: where it was
}

TEST_CASE("a side tab dropped after a group's last tab joins it, shown") {
    DockLayout l{dock_group({"x", "y"})};
    l = auto_hide_panel(l, "y");
    l.root = dock_group({"x", "w"});
    auto in = insert_panel(l, "y", "x", 2);
    CHECK(in.root.panels == std::vector<std::string>{"x", "w", "y"});
    CHECK(in.root.active == 2);
}

TEST_CASE("fitted puts a side it does not know (a corrupt file) on the left") {
    DockLayout l{dock_group({"editor"})};
    l.auto_hidden.push_back(AutoHidden{.name = "files", .side = static_cast<DockSide>(7)});
    auto fit = fitted(l, {"editor", "files"});
    REQUIRE(fit.auto_hidden.size() == 1);
    CHECK(fit.auto_hidden[0].side == DockSide::Left);
}

namespace {
// The grip on an open left side panel's inner edge: the tall, thin widget nearest the left (the
// docked split's handle is thin and tall too, further right).
std::optional<Rect> grip_rect(const SceneSnapshot& snap) {
    std::optional<Rect> out;
    for (auto& [id, r] : snap.geometry)
        if (r.extent.w.raw() > 0.f && r.extent.w.raw() <= 8.f && r.extent.h.raw() > 100.f
            && (!out || r.origin.x.raw() < out->origin.x.raw()))
            out = r;
    return out;
}
} // namespace

TEST_CASE("the panels of a side share the size one of them is given, and are dragged on from there") {
    Edges model;
    model.layout.set(auto_hide_panel(auto_hide_panel(model.layout.get(), "files", DockSide::Left), "search", DockSide::Left));
    auto size_of = [&](std::string_view name) {
        return std::ranges::find(model.layout.get().auto_hidden, name, &AutoHidden::name)->size;
    };
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    std::uint64_t version = 0;
    auto drag = [&](const char* name, float by) {
        model.layout.set(toggle_auto_open(model.layout.get(), name));
        auto snap = tree.build_snapshot(900, 400, ++version);
        auto grip = grip_rect(*snap);
        REQUIRE(grip);
        const Point from = grip->center(), to{from.x + DX{by}, from.y};
        route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
        route_event(tree, snap.get(), MouseMove{to});
        snap = tree.build_snapshot(900, 400, ++version);
        route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    };
    drag("files", 60);
    CHECK(size_of("files") == doctest::Approx(340.f));
    CHECK(size_of("search") == doctest::Approx(340.f));
    drag("search", 20);
    CHECK(size_of("files") == doctest::Approx(360.f));
    CHECK(size_of("search") == doctest::Approx(360.f));
}

TEST_CASE("dragging the inner edge of an open side panel resizes it, and the size is kept") {
    Edges model;
    model.layout.set(toggle_auto_open(model.layout.get(), "files"));
    REQUIRE(model.layout.get().auto_hidden[0].side == DockSide::Left);
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    auto grip = grip_rect(*snap);
    REQUIRE(grip);
    Point from = grip->center();
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{30}, from.y}});
    snap = tree.build_snapshot(900, 400, 2);
    route_event(tree, snap.get(), MouseMove{Point{from.x + DX{60}, from.y}});
    route_event(tree, snap.get(), MouseButton{Point{from.x + DX{60}, from.y}, buttons::left, false});
    CHECK(model.layout.get().auto_hidden[0].size == doctest::Approx(340.f));
    CHECK(model.layout.get().auto_open == "files");   // still open
    snap = tree.build_snapshot(900, 400, 3);
    auto moved = grip_rect(*snap);
    REQUIRE(moved);
    CHECK(moved->center().x.raw() == doctest::Approx(from.x.raw() + 60.f));
}

namespace {
// A long scrolled list docked, and a right side panel open over its right edge.
struct Covered {
    std::deque<Field<Label<>>> lines;
    Field<Label<>> side{{"SIDE"}};
    Field<DockLayout> layout{
        {toggle_auto_open(auto_hide_panel(DockLayout{dock_split(false, {dock_group({"list"}), dock_group({"side"})})},
                                          "side", DockSide::Right), "side")}};
    Covered() { for (int i = 0; i < 80; ++i) lines.emplace_back(Label<>{"line"}); }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"list", "List", [&](WidgetTree::ViewBuilder& p) { p.scroll([&] { for (auto& l : lines) p.widget(l); }); }},
            {"side", "Side", [&](WidgetTree::ViewBuilder& p) { p.widget(side); }},
        });
    }
};
} // namespace

TEST_CASE("a side panel open over a scrolled list hides its scroll bar, and a press there reaches the panel") {
    Covered model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    REQUIRE(snap->scrollbar_geometry.size() == 2);   // the list's thumb and track: the side panel does not scroll
    const auto [list, track] = snap->scrollbar_geometry[1];
    auto side = drawn(*snap, "SIDE");
    REQUIRE(side.size() == 1);
    const Point on_track = Point{track.center().x, side[0].second.center().y};
    // The card lies over the track: drawn after the list's thumb, and hit before it.
    CHECK(snap->overlay.commands.empty());
    CHECK_FALSE(hit_test_scrollbar(*snap, on_track).has_value());
    CHECK(hit_test(*snap, on_track) != std::optional<WidgetId>{list});
}

namespace {
// A row of buttons wider than the narrow side panel it is in.
struct Narrow {
    Field<Button> status{{"Status"}}, update{{"Update"}}, all{{"Update all"}}, restore{{"Restore"}};
    Field<Label<>> code{{"code"}};
    Field<DockLayout> layout{{[] {
        auto l = auto_hide_panel(DockLayout{dock_split(false, {dock_group({"tools"}), dock_group({"editor"})})},
                                 "tools", DockSide::Left);
        l.auto_hidden[0].size = 160.f;
        return toggle_auto_open(l, "tools");
    }()}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"tools", "Tools", [&](WidgetTree::ViewBuilder& p) { p.hstack(status, update, all, restore); }},
            {"editor", "Editor", [&](WidgetTree::ViewBuilder& p) { p.widget(code); }},
        });
    }
};

// Nothing for what is out of sight, which is not drawn.
Rect visible_of(const SceneSnapshot& snap, std::string_view text) {
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i)
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text.starts_with(text)) return hit_area(snap, i);
    return {};
}
} // namespace

TEST_CASE("a row too wide for its side panel is cut at the panel's edge, not drawn over the dock") {
    Narrow model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(900, 400, 1);
    auto status = visible_of(*snap, "St");   // its name is cut: the row gives each button less
    auto grip = grip_rect(*snap);   // on the card's inner edge
    REQUIRE(grip);
    const float card_right = grip->origin.x.raw();
    REQUIRE(status.extent.w.raw() > 0.f);
    REQUIRE(status.origin.x.raw() < card_right);
    const auto inside = [&](Rect r) { return r.extent.w.raw() <= 0.f || r.origin.x.raw() + r.extent.w.raw() <= card_right; };
    CHECK(inside(visible_of(*snap, "Up")));
    CHECK(inside(visible_of(*snap, "Re")));
}

TEST_CASE("an open side panel's grip lies on the card's edge, with no gap to reach across") {
    Edges model;
    model.layout.set(toggle_auto_open(model.layout.get(), "files"));
    WidgetTree tree{model};   // the default (modern) look: its stacks space their children
    auto snap = tree.build_snapshot(900, 400, 1);
    auto grip = grip_rect(*snap);
    REQUIRE(grip);
    float card_right = 0.f;   // the right edge of the tall things left of the grip: the card
    for (auto& [id, r] : snap->geometry)
        if (r.extent.h.raw() > 100.f && r.origin.x.raw() < grip->origin.x.raw())
            card_right = std::max(card_right, r.origin.x.raw() + r.extent.w.raw());
    CHECK(grip->origin.x.raw() <= card_right);   // on the card's border, or under its drawn edge
}

TEST_CASE("a panel the app marked has a dot, shown or not, until the app takes it off") {
    DockLayout l{dock_group({"a", "b"})};
    l.marked = {"a"};
    l.news = {"b"};
    CHECK(app::dock_builder::group_tabs(fitted(l, {"a", "b"}), 0, {"a", "b"}).news == std::vector<std::size_t>{0, 1});
    l.marked.clear();
    CHECK(app::dock_builder::group_tabs(fitted(l, {"a", "b"}), 0, {"a", "b"}).news == std::vector<std::size_t>{1});
}

TEST_CASE("the buttons at the end of a row of tabs say what they do") {
    WidgetNode node;
    auto& es = node.get_or_create<TabBarEditState>();
    es.detach = es.auto_hide = [](std::size_t) {};
    es.auto_hide_x_range = {X{100}, X{120}};
    es.detach_x_range = {X{120}, X{140}};
    CHECK(tabs_detail::button_says(node, X{130}, "out", "aside") == "out");
    CHECK(tabs_detail::button_says(node, X{110}, "out", "aside") == "aside");
    CHECK(tabs_detail::button_says(node, X{50}, "out", "aside").empty());
}

namespace dock_test {
struct Agents {
    Field<TextField<>> chat{{.value = "hello"}};
    Field<Label<>> list{{"AGENTS"}};
    Field<DockLayout> layout{{dock_split(false, {dock_group({"list"}), dock_group({"chat"})})}};
    int built = 0;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.dock(layout, {
            {"list", "Agents", [&](WidgetTree::ViewBuilder& p) { p.widget(list); }},
            {"chat", "Chat", [&](WidgetTree::ViewBuilder& p) { ++built; p.widget(chat); }},
        });
    }
};
}  // namespace dock_test

TEST_CASE("a panel's tab takes the layout's title, icon and tone without the panel being built again") {
    Agents model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    auto snap = tree.build_snapshot(600, 400, 1);
    REQUIRE(text_at(*snap, "Chat"));
    const int built = model.built;
    auto l = model.layout.get();
    l.titles["chat"] = "Chat: waiting";
    l.icons["chat"] = "*";
    l.tones["chat"] = Tone::warning;
    model.layout.set(l);
    snap = tree.build_snapshot(600, 400, 2);
    CHECK_FALSE(text_at(*snap, "Chat"));
    const auto title = text_at(*snap, "Chat: waiting");
    const auto icon = text_at(*snap, "*");
    REQUIRE(title);
    REQUIRE(icon);
    CHECK(icon->x.raw() < title->x.raw());
    CHECK(model.built == built);   // the tab alone was drawn again
    l.titles.erase("chat");
    model.layout.set(l);
    snap = tree.build_snapshot(600, 400, 3);
    CHECK(text_at(*snap, "Chat"));
    CHECK(model.built == built);
}
