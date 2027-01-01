// Tree nodes with a checkbox (TreeSource::checked/set_checked) and nodes renamed in place
// (TreeSource::rename): F2 or a double-click opens an editor, Enter commits, Escape cancels.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <map>
#include <string>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
// Three roots, no children. Node 3 has no checkbox; names must not be empty.
struct Tasks {
    std::map<TreeNodeId, std::string> names{{1, "wash"}, {2, "cook"}, {3, "rest"}};
    std::map<TreeNodeId, bool> done{{1, false}, {2, true}};
    std::map<TreeNodeId, std::vector<std::string>> actions_of{{1, {"+", "x"}}, {2, {"+"}}};   // node 3 has none
    std::vector<std::pair<TreeNodeId, std::size_t>> ran;   // what run_action was called with
    TreeSource source() {
        return {.root_count = [] { return std::size_t{3}; },
                .root_at = [](std::size_t i) { return static_cast<TreeNodeId>(i + 1); },
                .child_count = [](TreeNodeId) { return std::size_t{0}; },
                .child_at = [](TreeNodeId, std::size_t) { return TreeNodeId{0}; },
                .label = [this](TreeNodeId id) { return names.at(id); },
                .has_children = [](TreeNodeId) { return false; },
                .checked = [this](TreeNodeId id) -> std::optional<bool> {
                    if (auto it = done.find(id); it != done.end()) return it->second;
                    return std::nullopt;
                },
                .set_checked = [this](TreeNodeId id, bool on) { done[id] = on; },
                .rename = [this](TreeNodeId id, std::string_view to) {
                    if (to.empty()) return false;
                    names[id] = std::string(to);
                    return true;
                },
                .actions = [this](TreeNodeId id) -> std::vector<std::string> {
                    if (auto it = actions_of.find(id); it != actions_of.end()) return it->second;
                    return {};
                },
                .run_action = [this](TreeNodeId id, std::size_t i) { ran.push_back({id, i}); }};
    }
};

struct Page {
    Tasks tasks;
    TreeController ctrl{tasks.source()};
    void view(WidgetTree::ViewBuilder& vb) { vb.tree(ctrl, false); }
};

struct Fixture {
    Page p;
    WidgetTree tree{p};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(300, 200, 1);
    uint64_t v = 1;
    void frame() { snap = tree.build_snapshot(300, 200, ++v); }
    static float row_y(std::size_t i) { return Widget<TreeRow>::row_h.raw() * (static_cast<float>(i) + 0.5f); }
    // A mouse: it is over the row before it presses.
    void click(float x, float y, uint8_t clicks = 1) {
        route_event(tree, snap.get(), MouseMove{Point{X{x}, Y{y}}, 0});
        tap(x, y, clicks);
    }
    // A finger: nothing is hovered first.
    void tap(float x, float y, uint8_t clicks = 1) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true, 0, clicks});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false, 0, clicks});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
    void type(std::string s) { route_event(tree, snap.get(), TextInput{std::move(s)}); frame(); }
    bool shows(std::string_view text) const {
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
    // The width of the row showing `text`, from the snapshot's per-widget geometry.
    float row_width(std::string_view text) const {
        for (std::size_t i = 0; i < snap->draw_lists.size(); ++i)
            for (auto& c : snap->draw_lists[i]->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text)
                    return snap->geometry[i].second.extent.w.raw();
        return 0.f;
    }
};
}

TEST_CASE("rows carry their checkbox state; a node without one has none") {
    Page p;
    REQUIRE(p.ctrl.rows.size() == 3);
    CHECK(p.ctrl.rows[0].checked == std::optional<bool>{false});
    CHECK(p.ctrl.rows[1].checked == std::optional<bool>{true});
    CHECK_FALSE(p.ctrl.rows[2].checked.has_value());
}

TEST_CASE("a node with some of its children ticked shows a dash, and a click ticks it") {
    Fixture f;
    f.p.ctrl.refresh();
    bool some = true;
    auto source = f.p.tasks.source();
    source.partly_checked = [&](TreeNodeId id) { return some && id > 0; };
    CHECK(tree_detail::make_row(source, 1, 0, {}, {}).partly_checked);
    CHECK_FALSE(tree_detail::make_row(source, 2, 0, {}, {}).partly_checked);   // ticked: that says it all
    CHECK_FALSE(tree_detail::make_row(source, 3, 0, {}, {}).partly_checked);   // no box
    Field<TreeRow> row{tree_detail::make_row(source, 1, 0, {}, {})};
    AccessInfo said;
    Widget<TreeRow>::describe(row, said);
    CHECK(said.name == "wash, partly checked");
    f.click(Widget<TreeRow>::check_x(row.get()) + 4.f, Fixture::row_y(0));
    CHECK(f.p.ctrl.rows[0].checked == std::optional<bool>{true});
}

TEST_CASE("rows carry their source's actions; a node without any has none") {
    Page p;
    CHECK(p.ctrl.rows[0].actions == std::vector<std::string>{"+", "x"});
    CHECK(p.ctrl.rows[1].actions == std::vector<std::string>{"+"});
    CHECK(p.ctrl.rows[2].actions.empty());
}

TEST_CASE("the action buttons follow the row's words, and stay clear of the scroll bar when those are long") {
    using Row = Widget<TreeRow>;
    const float w = 300.f;
    TreeRow row{.label = "run", .actions = {"+", "x"}, .note = "a program"};
    const float words = Row::words_x(row).raw() + prism::ui::text_width(nullptr, "run", Row::font) + Row::note_gap
                      + prism::ui::text_width(nullptr, "a program", Row::font);
    const float left = Row::actions_x(row, w, nullptr);
    CHECK(left == doctest::Approx(words + Row::action_gap));
    CHECK(Row::action_at(row, left + 11.f, w, nullptr) == std::optional<std::size_t>{0});
    CHECK(Row::action_at(row, left + 33.f, w, nullptr) == std::optional<std::size_t>{1});
    CHECK_FALSE(Row::action_at(row, left - 2.f, w, nullptr).has_value());    // on the words
    CHECK_FALSE(Row::action_at(row, left + 46.f, w, nullptr).has_value());   // past them
    row.label = std::string(80, 'm');
    CHECK(Row::actions_x(row, w, nullptr) + 2 * Row::action_w == doctest::Approx(w - Row::action_margin));
    CHECK(Row::action_margin > prism::ui::scrollbar::track_width.raw() + 2.f);
    row.has_children = true;
    CHECK_FALSE(Row::action_at(row, Row::marker_x(row) + 2.f, 30.f, nullptr).has_value());   // a sliver of a panel: the arrow still opens it
    TreeRow bare;
    CHECK_FALSE(Row::action_at(bare, 100.f, w, nullptr).has_value());
}

TEST_CASE("a click on the box toggles it, without selecting the node") {
    Fixture f;
    f.click(Widget<TreeRow>::check_x(f.p.ctrl.rows[0]) + 8, Fixture::row_y(0));
    CHECK(f.p.tasks.done[1]);
    CHECK(f.p.ctrl.rows[0].checked == std::optional<bool>{true});
    CHECK(f.p.ctrl.selection.get().empty());
    f.click(200, Fixture::row_y(0));   // on the label: selects, the box stays
    CHECK(f.p.tasks.done[1]);
    CHECK(f.p.ctrl.selection.get() == std::vector<TreeNodeId>{1});
}

TEST_CASE("a click on an action runs it, without selecting the node") {
    Fixture f;
    const float w = f.row_width("wash");
    REQUIRE(w > 3 * Widget<TreeRow>::action_w);
    const float left = Widget<TreeRow>::actions_x(f.p.ctrl.rows[0], w, nullptr);
    f.click(left + Widget<TreeRow>::action_w + Widget<TreeRow>::action_w / 2, Fixture::row_y(0));   // "x"
    CHECK(f.p.tasks.ran == std::vector<std::pair<TreeNodeId, std::size_t>>{{1, 1}});
    CHECK(f.p.ctrl.selection.get().empty());
    f.click(left + Widget<TreeRow>::action_w / 2, Fixture::row_y(0));   // "+"
    CHECK(f.p.tasks.ran == std::vector<std::pair<TreeNodeId, std::size_t>>{{1, 1}, {1, 0}});
    f.click(200, Fixture::row_y(0));   // beside them: selects, runs nothing
    CHECK(f.p.tasks.ran.size() == 2);
    CHECK(f.p.ctrl.selection.get() == std::vector<TreeNodeId>{1});
}

TEST_CASE("a tap where a row's buttons are not shown yet selects the row; the next one runs the button") {
    Fixture f;
    const float plus = Widget<TreeRow>::actions_x(f.p.ctrl.rows[0], f.row_width("wash"), nullptr) + Widget<TreeRow>::action_w / 2;
    f.tap(plus, Fixture::row_y(0));
    CHECK(f.p.tasks.ran.empty());
    CHECK(f.p.ctrl.selection.get() == std::vector<TreeNodeId>{1});
    f.tap(plus, Fixture::row_y(0));
    CHECK(f.p.tasks.ran == std::vector<std::pair<TreeNodeId, std::size_t>>{{1, 0}});
}

TEST_CASE("Space toggles the current node's box") {
    Fixture f;
    f.click(200, Fixture::row_y(1));
    f.key(keys::space);
    CHECK_FALSE(f.p.tasks.done[2]);
}

TEST_CASE("F2 renames the current node: type, Enter") {
    Fixture f;
    f.click(200, Fixture::row_y(0));
    f.key(keys::f2);
    REQUIRE(f.p.ctrl.renaming());
    f.type("scrub");              // the whole name is selected when the editor opens
    CHECK(f.shows("scrub"));
    f.key(keys::enter);
    CHECK_FALSE(f.p.ctrl.renaming());
    CHECK(f.p.tasks.names[1] == "scrub");
    CHECK(f.p.ctrl.rows[0].label == "scrub");
}

TEST_CASE("Escape keeps the old name; a refused name keeps the editor open, marked") {
    Fixture f;
    f.click(200, Fixture::row_y(2), 2);   // a double-click opens the editor too
    REQUIRE(f.p.ctrl.renaming());
    f.type("nap");
    f.key(keys::escape);
    CHECK(f.p.tasks.names[3] == "rest");

    f.key(keys::f2);
    f.key(keys::backspace);       // empty: refused
    f.key(keys::enter);
    REQUIRE(f.p.ctrl.renaming());
    CHECK(f.p.ctrl.rows[2].rename->rejected);
    CHECK(f.p.tasks.names[3] == "rest");
}

TEST_CASE("while renaming, the keys go to the editor, not to the tree") {
    Fixture f;
    f.click(200, Fixture::row_y(0));
    f.key(keys::f2);
    f.key(keys::down);            // would move the current node
    f.key(keys::tab);             // would move the focus
    CHECK(f.p.ctrl.selected.get() == std::optional<TreeNodeId>{1});
    CHECK(f.p.ctrl.renaming());
}

TEST_CASE("a tree without rename opens no editor") {
    Tasks t;
    auto src = t.source();
    src.rename = nullptr;
    TreeController c{src};
    c.on_row_clicked(0, c.rows[0]);
    c.on_key(KeyPress{keys::f2, 0});
    CHECK_FALSE(c.renaming());
}

TEST_CASE("the mouse in the rename editor places the caret, selects, and drags no row") {
    Fixture f;
    f.click(50.f, Fixture::row_y(0));
    f.key(keys::f2);
    REQUIRE(f.p.ctrl.renaming());
    const auto row = [&] { return f.p.ctrl.rows[0]; };
    const float left = Widget<TreeRow>::rename_box(row(), Width{300}).origin.x.raw() + line_editor_pad;
    const auto at = [&](std::string_view before) { return left + text_width(nullptr, before, Widget<TreeRow>::font); };
    f.click(at("wa"), Fixture::row_y(0));
    CHECK(row().rename->text == TextEdit{"wash", 2, 2});
    const auto press = MouseButton{Point{X{at("w")}, Y{Fixture::row_y(0)}}, buttons::left, true, 0, 1};
    route_event(f.tree, f.snap.get(), press);
    route_event(f.tree, f.snap.get(), MouseMove{.position = Point{X{at("was")}, Y{Fixture::row_y(0)}}, .buttons = buttons::left_mask});
    f.frame();
    CHECK(row().rename->text == TextEdit{"wash", 3, 1});
    route_event(f.tree, f.snap.get(), MouseButton{Point{X{at("was")}, Y{Fixture::row_y(0)}}, buttons::left, false, 0, 1});
    f.type("e");
    f.key(keys::enter);
    CHECK(f.p.tasks.names.at(1) == "weh");
}

TEST_CASE("text dropped on the name being renamed goes where it is dropped") {
    Fixture f;
    f.click(50.f, Fixture::row_y(0));
    f.key(keys::f2);
    const float left = Widget<TreeRow>::rename_box(f.p.ctrl.rows[0], Width{300}).origin.x.raw() + line_editor_pad;
    const float x = left + text_width(nullptr, "wa", Widget<TreeRow>::font);
    route_event(f.tree, f.snap.get(), TextDrop{Point{X{x}, Y{Fixture::row_y(0)}}, "-new-"});
    f.frame();
    CHECK(f.p.ctrl.rows[0].rename->text.text == "wa-new-sh");
    route_event(f.tree, f.snap.get(), TextDrop{Point{X{x}, Y{Fixture::row_y(1)}}, "lost"});   // another row
    CHECK(f.p.ctrl.rows[0].rename->text.text == "wa-new-sh");
    CHECK(f.p.tasks.names.at(2) == "cook");
}

TEST_CASE("text being composed shows in the rename editor until it is typed") {
    Fixture f;
    f.click(50.f, Fixture::row_y(0));
    f.key(keys::f2);
    route_event(f.tree, f.snap.get(), Composition{"ni", 2, 0});
    CHECK(f.p.ctrl.rows[0].rename->view.preedit == "ni");
    CHECK(f.p.ctrl.rows[0].rename->text.text == "wash");
    f.type("\u4f60");
    CHECK(f.p.ctrl.rows[0].rename->view.preedit.empty());
    CHECK(f.p.ctrl.rows[0].rename->text.text == "\u4f60");
}
