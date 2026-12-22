// vb.menu_bar: menus in the window, or in the system's menu bar where there is one (macOS).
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
struct Editor {
    Field<Menu> file{{.title = "&File", .items = {{.text = "&Save", .shortcut = {keys::s, mods::ctrl}}, {.text = "Gone", .enabled = false}}}};
    Field<Menu> view_menu{{.title = "&View", .items = {{.text = "Wrap", .checked = false}, {.text = "More", .items = {{.text = "Deep"}}}}}};
    Field<Menu> panel{{.title = "...", .items = {{.text = "Panel item"}}}};
    Field<Button> body{{"Body"}};
    Field<Popup> ask{};
    Field<Button> yes{{"Yes"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.menu_bar(file, view_menu);
            vb.hstack(panel, body);
            vb.popup(ask, [&](WidgetTree::ViewBuilder& p) { p.widget(yes); });
        });
    }
};

struct Fixture {
    Editor m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap;
    uint64_t v = 0;
    Fixture() { frame(); }
    void frame() { snap = tree.build_snapshot(400, 200, ++v); }
    void send(const InputEvent& ev) { route_event(tree, snap.get(), ev); frame(); }
    bool shows(std::string_view text) const {
        for (auto& dl : snap->draw_lists)
            if (dl)
                for (auto& c : dl->commands)
                    if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
};
}

TEST_CASE("without a system menu bar the menus are in the window") {
    Fixture f;
    CHECK(f.shows("File"));
    f.send(KeyPress{keys::s, mods::ctrl});
    CHECK(f.m.file.get().activations == 1);
}

TEST_CASE("with one they leave the window, all but the menus outside the bar") {
    Fixture f;
    f.tree.set_system_menu_bar(true);
    f.frame();
    CHECK_FALSE(f.shows("File"));
    CHECK(f.shows("..."));
    auto bar = f.tree.menu_bar();
    REQUIRE(bar.size() == 2);
    CHECK(bar[0].title == "File");
    CHECK(bar[1].title == "View");
    CHECK(bar[1].items.size() == 2);
    f.tree.set_system_menu_bar(false);
    f.frame();
    CHECK(f.shows("File"));
}

TEST_CASE("a choice there, and a shortcut, reach the app as from the window's own menu") {
    Fixture f;
    f.tree.set_system_menu_bar(true);
    f.frame();
    std::vector<std::vector<std::size_t>> heard;
    auto c = on_choice(f.m.view_menu, [&](const std::vector<std::size_t>& path) { heard.push_back(path); });
    const auto bar = f.tree.menu_bar();
    f.send(MenuChoice{bar[1].id, {0}});
    f.send(MenuChoice{bar[1].id, {1, 0}});
    CHECK(heard == std::vector<std::vector<std::size_t>>{{0}, {1, 0}});
    CHECK(f.tree.menu_bar()[1].items[0].checked == std::optional<bool>{true});
    f.send(KeyPress{keys::s, mods::gui});
    CHECK(f.m.file.get().activations == 1);
    f.send(MenuChoice{bar[0].id, {1}});    // greyed
    f.send(MenuChoice{bar[0].id, {9}});    // the items changed meanwhile
    f.send(MenuChoice{12345, {0}});        // no such menu
    CHECK(f.m.file.get().activations == 1);
}

TEST_CASE("Alt and a letter do not open a menu that is not in the window") {
    Fixture f;
    f.tree.set_system_menu_bar(true);
    f.frame();
    f.send(KeyPress{keys::f, mods::alt});
    CHECK(f.tree.popup_node() == nullptr);
}

TEST_CASE("a dialog over the window greys the menus") {
    Fixture f;
    f.tree.set_system_menu_bar(true);
    show(f.m.ask);
    f.frame();
    const auto bar = f.tree.menu_bar();
    CHECK_FALSE(bar[0].enabled);
    f.send(MenuChoice{bar[0].id, {0}});
    CHECK(f.m.file.get().activations == 0);
}

namespace {
struct FoldedMenu {
    Field<Menu> file{{.title = "&File", .items = {{.text = "Save"}}}};
    Field<bool> shown{false};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] { vb.visible_if(shown, [&] { vb.widget(file); }); });
    }
};
}

TEST_CASE("Alt and a letter do not open a menu the app hid") {
    FoldedMenu m;
    WidgetTree tree{m};
    auto press = [&](uint64_t v) {
        auto snap = tree.build_snapshot(400, 200, v);
        route_event(tree, snap.get(), KeyPress{keys::f, mods::alt});
    };
    press(1);
    CHECK(tree.popup_node() == nullptr);
    m.shown.set(true);
    press(2);
    CHECK(tree.popup_node() != nullptr);
}
