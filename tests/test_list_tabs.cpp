// Tabs over a list (vb.tabs(selected, items, title, page)): one tab per item, kept in step with
// the list; .closable() puts a close button on them, .reorderable() lets them be dragged along
// the bar. Both act on the list, the app's own data.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <map>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace list_tabs_test {
struct Files {
    List<std::string> open;
    Field<TabBar<>> current;
    std::map<std::string, Field<Label<>>> bodies;
    Files() {
        for (auto name : {"a.cpp", "b.cpp", "c.cpp", "d.cpp"}) {
            open.push_back(name);
            bodies.emplace(name, Label<>{std::string("BODY ") + name});
        }
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.tabs(current, open, [](const std::string& f) { return f; },
                [this](WidgetTree::ViewBuilder& p, const std::string& f) { p.widget(bodies.at(f)); })
            .closable([this](std::size_t i) { return open[i] != "a.cpp"; })
            .reorderable();
    }
    std::vector<std::string> names() const { return {open.begin(), open.end()}; }
};
} // namespace list_tabs_test

using list_tabs_test::Files;

namespace {
std::optional<Point> text_at(const SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return t->origin;
    return std::nullopt;
}

// The middle of the close button in `title`'s tab: its lines lie before the next tab's title.
std::optional<Point> close_button(const SceneSnapshot& snap, std::string_view title) {
    for (auto& dl : snap.draw_lists) {
        std::optional<Point> text;
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == title) text = t->origin;
        if (!text) continue;
        float next = 1e9f;
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->origin.x.raw() > text->x.raw()) next = std::min(next, t->origin.x.raw());
        for (auto& c : dl->commands)
            if (auto* l = std::get_if<Line>(&c); l && l->from.x.raw() > text->x.raw() && l->from.x.raw() < next)
                return Point{X{(l->from.x.raw() + l->to.x.raw()) / 2.f}, Y{(l->from.y.raw() + l->to.y.raw()) / 2.f}};
    }
    return std::nullopt;
}

void click(WidgetTree& tree, const SceneSnapshot& snap, Point p, uint8_t button = buttons::left) {
    route_event(tree, &snap, MouseButton{p, button, true});
    route_event(tree, &snap, MouseButton{p, button, false});
}
} // namespace

TEST_CASE("a tab per item, titled by the item, and the selected one's page") {
    Files model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    for (auto name : {"a.cpp", "b.cpp", "c.cpp", "d.cpp"}) CHECK(text_at(*snap, name));
    CHECK(text_at(*snap, "BODY a.cpp"));
    CHECK_FALSE(text_at(*snap, "BODY b.cpp"));
}

TEST_CASE("the close button removes the item from the list; a tab it does not allow has none") {
    Files model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    CHECK_FALSE(close_button(*snap, "a.cpp"));
    auto x = close_button(*snap, "b.cpp");
    REQUIRE(x);
    click(tree, *snap, *x);
    CHECK(model.names() == std::vector<std::string>{"a.cpp", "c.cpp", "d.cpp"});
    snap = tree.build_snapshot(600, 400, 2);
    CHECK_FALSE(text_at(*snap, "b.cpp"));
    CHECK(text_at(*snap, "d.cpp"));
}

TEST_CASE("closing keeps the same item shown; closing the shown last one shows the one before") {
    Files model;
    model.current.set({.selected = 2});   // c.cpp
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *close_button(*snap, "b.cpp"));
    CHECK(model.names()[model.current.get().selected] == "c.cpp");

    snap = tree.build_snapshot(600, 400, 2);
    route_event(tree, snap.get(), MouseButton{*text_at(*snap, "d.cpp"), buttons::left, true});
    route_event(tree, snap.get(), MouseButton{*text_at(*snap, "d.cpp"), buttons::left, false});
    snap = tree.build_snapshot(600, 400, 3);
    click(tree, *snap, *close_button(*snap, "d.cpp"));
    CHECK(model.names()[model.current.get().selected] == "c.cpp");
    snap = tree.build_snapshot(600, 400, 4);
    CHECK(text_at(*snap, "BODY c.cpp"));
}

TEST_CASE("a change to the list asks for a publish of the tabs") {
    Files model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    tree.clear_dirty();
    CHECK_FALSE(tree.any_dirty());

    model.open.erase(0);   // the shown tab, removed as its close button would
    CHECK(tree.any_dirty());   // nothing else would publish: the tabs must say so themselves

    snap = tree.build_snapshot(600, 400, 2);
    CHECK(text_at(*snap, "BODY b.cpp"));   // the item that took its place is the one shown
}

TEST_CASE("a middle click closes a tab that allows it") {
    Files model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    click(tree, *snap, *text_at(*snap, "a.cpp"), buttons::middle);
    click(tree, *snap, *text_at(*snap, "c.cpp"), buttons::middle);
    CHECK(model.names() == std::vector<std::string>{"a.cpp", "b.cpp", "d.cpp"});
}

TEST_CASE("dragging a tab along the bar moves its item in the list, and shows it") {
    Files model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    auto c = text_at(*snap, "c.cpp"), a = text_at(*snap, "a.cpp");
    REQUIRE(c);
    REQUIRE(a);
    Point from{c->x + DX{5}, c->y + DY{5}}, to{a->x + DX{2}, a->y + DY{5}};   // before a.cpp
    route_event(tree, snap.get(), MouseButton{from, buttons::left, true});
    route_event(tree, snap.get(), MouseMove{Point{from.x - DX{10}, from.y}});
    route_event(tree, snap.get(), MouseMove{to});
    route_event(tree, snap.get(), MouseButton{to, buttons::left, false});
    CHECK(model.names() == std::vector<std::string>{"c.cpp", "a.cpp", "b.cpp", "d.cpp"});
    CHECK(model.current.get().selected == 0);
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(text_at(*snap, "BODY c.cpp"));
    CHECK(text_at(*snap, "c.cpp")->x.raw() < text_at(*snap, "a.cpp")->x.raw());
}

TEST_CASE("an item added to the list gets its tab") {
    Files model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    model.bodies.emplace("e.cpp", Label<>{"BODY e.cpp"});
    model.open.push_back("e.cpp");
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(text_at(*snap, "e.cpp"));
}

TEST_CASE("an item inserted before the shown tab keeps the same item shown") {
    Files model;
    model.current.set({.selected = 1});
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    const auto shown = model.names()[1];
    model.open.insert(0, "new.cpp");
    CHECK(model.names()[model.current.get().selected] == shown);
}

namespace list_tabs_test {
struct LogTabs {
    List<std::string> open;
    Field<TabBar<>> current;
    std::map<std::string, text::Document> logs;
    std::map<std::string, std::weak_ptr<text::Editor>> editors;
    LogTabs() {
        for (auto name : {"a.log", "b.log", "c.log"}) logs.try_emplace(name, "alpha beta\nalpha gamma");
        open.push_back("a.log");
        open.push_back("b.log");
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.tabs(current, open, [](const std::string& f) { return f; },
                [this](WidgetTree::ViewBuilder& p, const std::string& f) { editors[f] = p.log_view(logs.at(f)).editor; });
    }
};
} // namespace list_tabs_test

TEST_CASE("a find bar left open on a log survives the list changing") {
    list_tabs_test::LogTabs model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    const std::weak_ptr<text::Editor> shown = model.editors.at("a.log");
    auto editor = shown.lock();
    REQUIRE(editor);
    editor->open_find("alpha");
    editor.reset();
    model.open.push_back("c.log");   // the strip is rebuilt; the shown page is kept, its editor too
    snap = tree.build_snapshot(600, 400, 2);
    editor = shown.lock();
    REQUIRE(editor);
    REQUIRE(editor->find_bar().has_value());
    CHECK(editor->find_bar()->query.text == "alpha");
    CHECK(editor->find_bar()->matches.size() == 2);
}

namespace list_tabs_test {
struct Chats {
    List<std::string> open;
    Field<TabBar<>> current;
    std::map<std::string, text::Document> chats;
    std::map<std::string, std::weak_ptr<text::Editor>> editors;
    Chats() {
        for (auto name : {"s1", "s2", "s3"}) chats.try_emplace(name, "hello");
        open.push_back("s1");
        open.push_back("s2");
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.tabs(current, open, [](const std::string& f) { return "chat " + f; },
                [this](WidgetTree::ViewBuilder& p, const std::string& f) { editors[f] = p.log_view(chats.at(f)).editor; });
    }
};
} // namespace list_tabs_test

TEST_CASE("the shown page keeps its widgets while the list changes around its item") {
    list_tabs_test::Chats model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    const std::weak_ptr<text::Editor> shown = model.editors.at("s1");
    REQUIRE(!shown.expired());

    model.open.push_back("s3");   // another tab opened
    snap = tree.build_snapshot(600, 400, 2);
    CHECK(!shown.expired());      // the same editor: the page was not built again
    model.open.set(1, "s2");      // another tab retitled, its item the same
    model.open.move(2, 0);        // and moved before it
    snap = tree.build_snapshot(600, 400, 3);
    CHECK(model.open[model.current.get().selected] == "s1");
    CHECK(!shown.expired());
}

namespace {
// /tmp/ptest/tabs_rebuild.py of Candide's: a page builder that counts its calls.
struct Counted {
    List<std::string> open;
    Field<TabBar<>> current;
    Field<Label<>> body{Label<>{"BODY"}};
    std::vector<std::string> built;
    Counted() {
        for (auto name : {"1", "2"}) open.push_back(name);
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.tabs(current, open, [](const std::string& f) { return "T" + f; },
                [this](WidgetTree::ViewBuilder& p, const std::string& f) {
                    built.push_back(f);
                    p.widget(body);
                });
    }
};
} // namespace

TEST_CASE("a change to the list that keeps the shown item builds no page, and a page not shown is never built") {
    Counted model;
    WidgetTree tree{model};
    uint64_t v = 0;
    auto snap = tree.build_snapshot(600, 400, ++v);
    const auto after = [&](auto change) {
        model.built.clear();
        change();
        snap = tree.build_snapshot(600, 400, ++v);
        return model.built;
    };
    using Built = std::vector<std::string>;
    CHECK(after([&] { model.open.set(0, model.open[0]); }) == Built{});
    CHECK(after([&] { model.current.set({.selected = 0, .marks = {{"T1", Tone::info}}}); }) == Built{});
    CHECK(after([&] { model.open.erase(1); }) == Built{});
    CHECK(after([&] { model.open.push_back("3"); }) == Built{});
    CHECK(after([&] { model.open.replace_all(std::vector<std::string>{"1", "3"}); }) == Built{});
    CHECK(after([&] { model.current.set({.selected = 1}); }) == Built{"3"});   // shown: built
}

namespace {
struct KeptList {
    List<std::string> open;
    Field<TabBar<>> current;
    List<std::string> rows;
    Field<Label<>> other{Label<>{"OTHER"}};
    KeptList() {
        for (auto name : {"list", "other"}) open.push_back(name);
        for (int i = 0; i < 5; ++i) rows.push_back("row " + std::to_string(i));
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.tabs(current, open, [](const std::string& f) { return f; }, [this](WidgetTree::ViewBuilder& p, const std::string& f) {
            if (f == "list") p.keep_as("list", [&] { p.list(rows); });
            else p.widget(other);
        });
    }
};

int rows_shown(WidgetTree& tree, uint64_t version) {
    const auto snap = tree.build_snapshot(400, 300, version);
    int count = 0;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text.starts_with("row ")) ++count;
    return count;
}
} // namespace

TEST_CASE("a list kept while another tab is shown knows the rows that came and went meanwhile") {
    KeptList model;
    WidgetTree tree(model);
    CHECK(rows_shown(tree, 1) == 5);
    model.current.set({1});
    CHECK(rows_shown(tree, 2) == 0);
    SUBCASE("gone") {
        while (model.rows.size() > 2) model.rows.erase(model.rows.size() - 1);
        model.current.set({0});
        CHECK(rows_shown(tree, 3) == 2);
    }
    SUBCASE("come") {
        model.rows.push_back("row 5");
        model.current.set({0});
        CHECK(rows_shown(tree, 3) == 6);
    }
}

namespace {
struct Shells {
    List<std::string> open;
    Field<TabBar<>> current;
    Field<Label<>> first{Label<>{"FIRST"}}, second{Label<>{"SECOND"}};
    bool again = false;   // the shell of that name now is another
    Shells() { for (auto name : {"sh", "other"}) open.push_back(name); }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.tabs(current, open, [](const std::string& f) { return f; },
                [this](WidgetTree::ViewBuilder& p, const std::string&) { p.widget(again ? second : first); });
    }
};
} // namespace

TEST_CASE("an item closed and opened again under the same name gets a page of its own, not the closed one's") {
    Shells model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(600, 400, 1);
    REQUIRE(text_at(*snap, "FIRST"));
    SUBCASE("closed while shown") { model.open.erase(0); }
    SUBCASE("closed while another tab is shown") {
        model.current.set({.selected = 1});
        (void)tree.build_snapshot(600, 400, 2);
        model.open.erase(0);
    }
    (void)tree.build_snapshot(600, 400, 3);
    model.again = true;
    model.open.push_back("sh");
    model.current.set({.selected = 1});
    snap = tree.build_snapshot(600, 400, 4);
    CHECK(text_at(*snap, "SECOND"));
    CHECK_FALSE(text_at(*snap, "FIRST"));
}

TEST_CASE("the dots of the tabs stay as tabs come, go and move") {
    Files model;
    WidgetTree tree{model};
    (void)tree.build_snapshot(600, 400, 1);
    const std::vector<std::pair<std::string, Tone>> marks{{"c.cpp", Tone::info}};
    model.current.set({.selected = 2, .marks = marks});
    model.open.insert(0, "new.cpp");
    CHECK(model.current.get().selected == 3);
    CHECK(model.current.get().marks == marks);
    model.open.erase(0);
    CHECK(model.current.get().selected == 2);
    CHECK(model.current.get().marks == marks);
    model.open.move(2, 0);
    CHECK(model.current.get().selected == 0);
    CHECK(model.current.get().marks == marks);
}
