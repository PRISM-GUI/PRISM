#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app;
}
using namespace prism;
using prism::app::widget_detail::route_event;

namespace {
struct Doc {
    Field<Label<>> title{{"title"}};
    Field<Label<>> body{{"body"}};
    Field<ContextMenu> menu{{.items = {{"Copy"}, {"Paste"}, {"Select all"}}}};
    Field<Menu> file{{.title = "File", .items = {{"A"}, {"B"}, {"C"}, {"D"}, {"E"}, {"F"}, {"G"}, {"H"}, {"I"}, {"J"}}}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(file);
            vb.widget(title);
            vb.widget(body);
            vb.context_menu(menu);
        });
    }
};

struct Fixture {
    Doc model;
    WidgetTree tree{model};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(400, 300, 1);
    void press(float x, float y, uint8_t button) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, button, true});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, button, false});
    }
    void refresh() { snap = tree.build_snapshot(400, 300, 2); }
    std::optional<Rect> area() const { return widget_detail::popup_area(tree, *snap); }
};
}

TEST_CASE("snapshot knows the window size") {
    Fixture f;
    CHECK(f.snap->viewport == Size{Width{400}, Height{300}});
}

TEST_CASE("a right click opens the context menu at the pointer; a left click on an item chooses it") {
    Fixture f;
    f.press(50, 60, buttons::right);
    REQUIRE(f.tree.popup_owner() != 0);
    auto a = f.area();
    REQUIRE(a);
    CHECK(a->origin.x.raw() == doctest::Approx(50.f));
    CHECK(a->origin.y.raw() == doctest::Approx(60.f));

    f.refresh();
    f.press(60, 60 + 28 + 10, buttons::left);   // second row
    CHECK(f.tree.popup_owner() == 0);
    CHECK(f.model.menu.get().chosen == std::optional<size_t>{1});
    CHECK(f.model.menu.get().activations == 1);
}

TEST_CASE("a context menu opened near the bottom-right corner stays inside the window") {
    Fixture f;
    f.press(390, 290, buttons::right);
    auto a = f.area();
    REQUIRE(a);
    CHECK(a->origin.x.raw() + a->extent.w.raw() <= 400.f);
    CHECK(a->origin.y.raw() + a->extent.h.raw() <= 300.f);
    CHECK(a->origin.x.raw() >= 0.f);
    CHECK(a->origin.y.raw() >= 0.f);

    // and the clamped popup is still usable: its first row chooses item 0
    f.refresh();
    f.press(a->origin.x.raw() + 5, a->origin.y.raw() + 5, buttons::left);
    CHECK(f.model.menu.get().chosen == std::optional<size_t>{0});
}

TEST_CASE("a menu too tall for the window below its title is moved up to fit") {
    Fixture f;
    f.press(10, 10, buttons::left);   // File: 10 items * 28 = 280 px below a 30 px title
    auto a = f.area();
    REQUIRE(a);
    CHECK(a->origin.y.raw() + a->extent.h.raw() <= 300.f);
    f.refresh();
    f.press(15, a->origin.y.raw() + 28 * 9 + 5, buttons::left);   // last row
    CHECK(f.model.file.get().chosen == std::optional<size_t>{9});
}

TEST_CASE("a right click outside any context menu's container does nothing") {
    struct Plain {
        Field<Label<>> l{{"x"}};
        void view(WidgetTree::ViewBuilder& vb) { vb.widget(l); }
    } m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 300, 1);
    route_event(tree, snap.get(), MouseButton{Point{X{10}, Y{10}}, buttons::right, true});
    CHECK(tree.popup_owner() == 0);
}

TEST_CASE("a right click on empty space inside the menu's container opens it too") {
    Fixture f;
    f.press(10, 290, buttons::right);   // below the last label, still inside the vstack
    CHECK(f.tree.popup_owner() != 0);
}

TEST_CASE("opening a menu with a click leaves no widget captured") {
    Fixture f;
    f.press(10, 10, buttons::left);   // opens File (press + release)
    REQUIRE(f.tree.popup_owner() != 0);
    CHECK(f.tree.captured_id() == 0);
}

TEST_CASE("a right click inside an open context menu doesn't move it") {
    Fixture f;
    f.press(50, 60, buttons::right);
    f.refresh();
    f.press(60, 70, buttons::right);
    auto a = f.area();
    REQUIRE(a);
    CHECK(a->origin.x.raw() == doctest::Approx(50.f));
}

TEST_CASE("popup anchors are not listed as leaves") {
    Fixture f;
    CHECK(f.tree.leaf_ids().size() == 3);   // File, title, body
}

TEST_CASE("empty space in a nested container opens that container's menu, not a sibling's") {
    struct TwoPanes {
        Field<Label<>> left{{"left"}};
        Field<Label<>> right{{"right"}};
        Field<ContextMenu> left_menu{{.items = {{"L"}}}};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.hstack([&] {
                vb.vstack([&] {
                    vb.widget(left);
                    vb.context_menu(left_menu);
                });
                vb.vstack([&] { vb.widget(right); });
            });
        }
    } m;
    WidgetTree tree{m};
    (void)tree.build_snapshot(400, 300, 1);
    auto snap = tree.build_snapshot(400, 300, 2);
    route_event(tree, snap.get(), MouseButton{Point{X{10}, Y{250}}, buttons::right, true});
    CHECK(tree.popup_owner() != 0);   // empty area of the left pane
    tree.close_popup();
    route_event(tree, snap.get(), MouseButton{Point{X{390}, Y{250}}, buttons::right, true});
    CHECK(tree.popup_owner() == 0);   // the right pane has no context menu
}

TEST_CASE("a menu away from the window corner is clamped in window coordinates") {
    struct Bar {
        Field<Label<>> pad{{"a long label that pushes the menu to the right edge......."}};
        Field<Menu> help{{.title = "Help", .items = {{"About this application and its many options"}}}};
        void view(WidgetTree::ViewBuilder& vb) { vb.hstack(pad, help); }
    } m;
    WidgetTree tree{m};
    (void)tree.build_snapshot(400, 300, 1);
    auto snap = tree.build_snapshot(400, 300, 2);
    auto title = find_widget_rect(*snap, tree.leaf_ids()[1]);
    REQUIRE(title);
    REQUIRE(title->origin.x.raw() > 100.f);
    route_event(tree, snap.get(), MouseButton{Point{title->origin.x + DX{5}, Y{10}}, buttons::left, true});
    auto a = widget_detail::popup_area(tree, *snap);
    REQUIRE(a);
    CHECK(a->origin.x.raw() + a->extent.w.raw() <= 400.f + 0.01f);
}

// --- flipping at the window edges ---------------------------------------------

namespace {
Rect rect(float x, float y, float w, float h) { return Rect{Point{X{x}, Y{y}}, Size{Width{w}, Height{h}}}; }
const Size window{Width{400}, Height{300}};
const Size popup{Width{100}, Height{80}};
}

TEST_CASE("place_popup: below and left-aligned to its anchor when that fits") {
    auto r = widget_detail::place_popup(popup, rect(20, 10, 60, 30), window);
    CHECK(r.origin.x.raw() == doctest::Approx(20.f));
    CHECK(r.origin.y.raw() == doctest::Approx(40.f));
}

TEST_CASE("place_popup: above its anchor when it does not fit below") {
    auto r = widget_detail::place_popup(popup, rect(20, 250, 60, 30), window);
    CHECK(r.origin.y.raw() + r.extent.h.raw() == doctest::Approx(250.f));   // ends at the anchor's top
}

TEST_CASE("place_popup: right-aligned to its anchor when it does not fit to the right") {
    auto r = widget_detail::place_popup(popup, rect(350, 10, 40, 30), window);
    CHECK(r.origin.x.raw() + r.extent.w.raw() == doctest::Approx(390.f));   // ends at the anchor's right
}

TEST_CASE("place_popup: fitting on neither side, it takes the roomier side and stays inside") {
    Size tall{Width{100}, Height{200}};
    auto r = widget_detail::place_popup(tall, rect(20, 130, 60, 30), window);   // 140 below, 130 above
    CHECK(r.origin.y.raw() >= 0.f);
    CHECK(r.origin.y.raw() + r.extent.h.raw() <= 300.f);
    CHECK(r.origin.y.raw() == doctest::Approx(100.f));   // below, pushed up just enough
}

TEST_CASE("a context menu near the bottom-right corner opens up and to the left of the click") {
    Fixture f;
    f.press(390, 290, buttons::right);
    auto a = f.area();
    REQUIRE(a);
    CHECK(a->origin.x.raw() + a->extent.w.raw() == doctest::Approx(390.f));
    CHECK(a->origin.y.raw() + a->extent.h.raw() == doctest::Approx(290.f));
}

namespace {
struct RightMenuBar {
    Field<Label<>> pad{{"a long label that pushes the menu to the right edge......."}};
    Field<Menu> help{{.title = "Help", .items = {{"About this application and its many options"}}}};
    void view(WidgetTree::ViewBuilder& vb) { vb.hstack(pad, help); }
};
}

TEST_CASE("a menu at the right edge lines up with the right of its title") {
    RightMenuBar m;
    WidgetTree tree{m};
    (void)tree.build_snapshot(400, 300, 1);
    auto snap = tree.build_snapshot(400, 300, 2);
    auto title = find_widget_rect(*snap, tree.leaf_ids()[1]);
    REQUIRE(title);
    route_event(tree, snap.get(), MouseButton{Point{title->origin.x + DX{5}, Y{10}}, buttons::left, true});
    auto a = widget_detail::popup_area(tree, *snap);
    REQUIRE(a);
    REQUIRE(title->origin.x.raw() + a->extent.w.raw() > 400.f);   // it would overflow to the right
    float title_right = title->origin.x.raw() + title->extent.w.raw();
    CHECK(a->origin.x.raw() + a->extent.w.raw() == doctest::Approx(std::min(title_right, 400.f)));
}

TEST_CASE("closing a popup any way forgets what it opened from") {
    Fixture f;
    f.press(50, 60, buttons::right);
    REQUIRE(f.tree.popup_node());
    REQUIRE(f.tree.popup_node()->popup_opened_from);
    const WidgetNode* owner = f.tree.popup_node();
    f.tree.close_popup();
    CHECK_FALSE(owner->popup_opened_from);
}

TEST_CASE("menu items with icons draw each icon left of its label, labels aligned") {
    auto dot = *Image::from_rgba(2, 2, std::vector<std::uint8_t>(16, 255));
    Fixture f;
    f.model.menu.set({.items = {{.text = "Copy", .icon = dot}, {"Paste"}, {.text = "Select all", .icon = dot}}});
    f.press(50, 60, buttons::right);
    f.refresh();
    std::vector<Rect> icons;
    std::vector<float> label_x;
    for (auto& cmd : f.snap->overlay.commands) {
        if (auto* im = std::get_if<ImageCmd>(&cmd)) icons.push_back(im->rect);
        if (auto* t = std::get_if<TextCmd>(&cmd)) label_x.push_back(t->origin.x.raw());
    }
    REQUIRE(icons.size() == 2);   // the item without one leaves its slot empty
    REQUIRE(label_x.size() == 3);
    CHECK(label_x[0] == label_x[1]);   // every label starts after the icon slot
    CHECK(label_x[0] >= icons[0].origin.x.raw() + icons[0].extent.w.raw());
    CHECK(icons[1].origin.y.raw() > icons[0].origin.y.raw());   // the third row
}

namespace {
// Where `text` is drawn: the centre of the entry drawing it.
std::optional<Point> text_at(const SceneSnapshot& snap, std::string_view text) {
    for (std::size_t i = 0; i < snap.draw_lists.size(); ++i)
        for (auto& c : snap.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text)
                return Point{t->origin.x + DX{4}, snap.geometry[i].second.center().y};
    for (auto& c : snap.overlay.commands)   // an open menu's items
        if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return t->origin;
    return std::nullopt;
}

TreeSource four_nodes() {
    return {.root_count = [] { return std::size_t{4}; },
            .root_at = [](std::size_t i) { return static_cast<TreeNodeId>(i + 1); },
            .child_count = [](TreeNodeId) { return std::size_t{0}; },
            .child_at = [](TreeNodeId, std::size_t) { return TreeNodeId{0}; },
            .label = [](TreeNodeId id) { return "node " + std::to_string(id); },
            .has_children = [](TreeNodeId) { return false; }};
}

// A tree, a list and a table, each with a menu whose items name the row it opens on.
struct Rows {
    TreeController files{four_nodes()};
    Field<ContextMenu> file_menu{{.items = {{"?"}}}};
    std::vector<std::optional<TreeNodeId>> seen;   // the selection each time the menu opened
    Connection on_file_menu = on_open(file_menu, [this] {
        seen.push_back(files.selected.get());
        return std::vector<MenuItem>{{"Stage node " + std::to_string(files.selected.get().value_or(0))}};
    });
    List<std::string> names;
    Field<std::optional<std::size_t>> name_picked{std::nullopt};
    Field<ContextMenu> name_menu{{.items = {{"Rename"}}}};
    struct Cols {
        std::vector<std::string> cell = {"ant", "bee", "cat"};
        size_t column_count() const { return 1; }
        size_t row_count() const { return cell.size(); }
        std::string_view header(size_t) const { return "Name"; }
        std::string cell_text(size_t r, size_t) const { return cell[r]; }
    } table;
    Field<std::vector<size_t>> table_picked;
    Field<ContextMenu> table_menu{{.items = {{"Copy"}}}};
    Rows() { for (auto s : {"red", "green", "blue"}) names.push_back(s); }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.vstack([&] { vb.tree(files); vb.context_menu(file_menu); });
            vb.vstack([&] { vb.list(names).selection(name_picked); vb.context_menu(name_menu); });
            vb.vstack([&] { vb.table(table).selection(table_picked); vb.context_menu(table_menu); });
        });
    }
};

struct RowsFixture {
    Rows m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap;
    RowsFixture() { tree.set_theme(classic_dark_theme()); snap = tree.build_snapshot(900, 400, 1); }
    void right_click(std::string_view text) {
        auto at = text_at(*snap, text);
        REQUIRE(at);
        route_event(tree, snap.get(), MouseButton{*at, buttons::right, true});
        route_event(tree, snap.get(), MouseButton{*at, buttons::right, false});
        snap = tree.build_snapshot(900, 400, 2);
    }
};
} // namespace

TEST_CASE("a right click on a tree row selects it, and the menu opens with the items set for it") {
    RowsFixture f;
    f.right_click("node 3");
    CHECK(f.m.files.selected.get() == std::optional<TreeNodeId>{3});
    REQUIRE(f.m.seen.size() == 1);
    CHECK(f.m.seen[0] == std::optional<TreeNodeId>{3});   // selected before the menu opened
    REQUIRE(f.tree.popup_owner() != 0);
    CHECK(text_at(*f.snap, "Stage node 3"));   // the items the app set are the ones shown
}

TEST_CASE("a right click on a row of a multiple selection keeps the selection") {
    RowsFixture f;
    f.m.files.selection.set({2, 4});
    f.right_click("node 4");
    CHECK(f.m.files.selection.get() == std::vector<TreeNodeId>{2, 4});
}

TEST_CASE("a right click on a list row or a table row selects it") {
    RowsFixture f;
    f.right_click("green");
    CHECK(f.m.name_picked.get() == std::optional<std::size_t>{1});
    f.tree.close_overlays();
    f.right_click("cat");
    CHECK(f.m.table_picked.get() == std::vector<size_t>{2});
}

// --- in a popup that holds widgets ---

namespace {
struct Branches {
    Field<Label<>> page{{"page"}};
    Field<ContextMenu> page_menu{{.items = {{"Of the page"}}}};
    Field<Popup> pop{{.open = true, .modal = true}};
    List<std::string> names;
    Field<std::optional<std::size_t>> picked{std::nullopt};
    Field<ContextMenu> row_menu{{.items = {{"Rename"}, {"Delete"}}}};
    bool with_menu = true;
    Branches() { for (auto s : {"main", "topic", "old"}) names.push_back(s); }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.widget(page);
            vb.context_menu(page_menu);
            vb.popup(pop, [&](WidgetTree::ViewBuilder& p) {
                p.list(names).selection(picked);
                if (with_menu) p.context_menu(row_menu);
            });
        });
    }
};

struct BranchesFixture {
    Branches m;
    WidgetTree tree;
    std::unique_ptr<SceneSnapshot> snap;
    uint64_t version = 0;
    explicit BranchesFixture(bool with_menu = true) : m(), tree((m.with_menu = with_menu, m)) {
        tree.set_theme(classic_dark_theme());
        frame();
    }
    void frame() { snap = tree.build_snapshot(600, 400, ++version); }
    void press(Point at, uint8_t button) {
        route_event(tree, snap.get(), MouseButton{at, button, true});
        route_event(tree, snap.get(), MouseButton{at, button, false});
        frame();
    }
    void press(std::string_view text, uint8_t button) {
        auto at = text_at(*snap, text);
        REQUIRE(at);
        press(*at + Offset{DX{2}, DY{2}}, button);
    }
};
} // namespace

TEST_CASE("a right click in a modal popup opens the popup's menu over it, on the row under the pointer") {
    BranchesFixture f;
    const auto row = text_at(*f.snap, "topic");
    REQUIRE(row);
    f.press("topic", buttons::right);
    CHECK(f.m.picked.get() == std::optional<std::size_t>{1});
    const auto item = text_at(*f.snap, "Delete");
    REQUIRE(item);
    CHECK(item->x.raw() >= row->x.raw());
    CHECK(item->y.raw() > row->y.raw());
    CHECK(f.snap->viewport.w.raw() > item->x.raw());
    const auto drawn_at = [&](std::string_view text) {
        return std::ranges::find_if(f.snap->overlay.commands, [&](const DrawCmd& c) {
            auto* t = std::get_if<TextCmd>(&c);
            return t && t->text == text;
        });
    };
    CHECK(drawn_at("old") < drawn_at("Rename"));   // over the popup's own content

    f.press("Delete", buttons::left);
    CHECK(f.m.row_menu.get().chosen == std::optional<std::size_t>{1});
    CHECK(f.m.pop.get().open);
    CHECK_FALSE(text_at(*f.snap, "Delete"));
    f.press("main", buttons::left);   // the popup has the mouse again
    CHECK(f.m.picked.get() == std::optional<std::size_t>{0});
}

TEST_CASE("Escape and a press elsewhere close a menu over a popup, not the popup") {
    BranchesFixture f;
    f.press("main", buttons::right);
    REQUIRE(text_at(*f.snap, "Rename"));
    route_event(f.tree, f.snap.get(), KeyPress{keys::escape, 0});
    f.frame();
    CHECK_FALSE(text_at(*f.snap, "Rename"));
    CHECK(f.m.pop.get().open);
    f.press("main", buttons::right);
    f.press(Point{X{2}, Y{2}}, buttons::left);
    CHECK_FALSE(text_at(*f.snap, "Rename"));
    CHECK(f.m.pop.get().open);
}

TEST_CASE("a right click in a popup without a menu does not open the page's") {
    BranchesFixture f{false};
    f.press("topic", buttons::right);
    CHECK_FALSE(text_at(*f.snap, "Of the page"));
    CHECK(f.tree.open_content_popup());
}

TEST_CASE("a right click on a popup's empty space opens its menu") {
    BranchesFixture f;
    const auto card = f.snap->overlay_geometry.front().second;
    f.press(card.origin + Offset{DX{4}, DY{4}}, buttons::right);
    CHECK(text_at(*f.snap, "Rename"));
}
