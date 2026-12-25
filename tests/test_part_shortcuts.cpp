// Shortcuts of one part of the window (ViewBuilder::shortcuts): they act while the focus is in it.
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
Shortcut keys_of(std::string_view text) { return *parse_shortcut(text); }

struct App {
    std::vector<std::string> ran;
    std::string renamed_key = "F2";
    Field<Menu> edit{{.title = "Edit", .items = {
        {.text = "Delete", .shortcut = {keys::delete_, 0}},
        {.text = "Duplicate", .shortcut = {keys::d, mods::ctrl}},
        {.text = "Settings", .shortcut = *parse_shortcut("Ctrl+K Ctrl+S")},
    }}};
    Field<Button> outside{{"Outside"}};
    Field<Button> file{{"File"}};
    Field<TextField<>> filter{{}};
    Field<Button> line{{"Line"}};
    Field<Popup> popup{};
    Field<Button> in_popup{{"In popup"}};

    std::function<void()> says(std::string what) {
        return [this, what = std::move(what)] { ran.push_back(what); };
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.widget(edit);
        vb.widget(outside);
        vb.shortcuts({{keys_of("Delete"), says("delete file")}, {keys_of("Ctrl+D"), says("panel")}}, [&] {
            vb.widget(file);
            vb.widget(filter);
            vb.shortcuts([this] { return std::vector<KeyAction>{{keys_of(renamed_key), says("rename")},
                                                                {keys_of("Ctrl+D"), says("line")},
                                                                {keys_of("Ctrl+K Ctrl+C"), says("comment")},
                                                                {keys_of("J"), says("next")}}; },
                         [&] { vb.widget(line); });
            vb.popup(popup, [&](WidgetTree::ViewBuilder& in) {
                in.shortcuts({{keys_of("F6"), says("popup's")}}, [&] { in.widget(in_popup); });
            });
        });
    }
};

struct Fixture {
    App model;
    WidgetTree tree{model};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(500, 400, 1);
    std::vector<WidgetId> ids = tree.leaf_ids();   // edit, outside, file, filter, line
    void key(std::string_view text) {
        const auto s = keys_of(text);
        route_event(tree, snap.get(), KeyPress{s.key, s.mods});
    }
    std::vector<std::string> ran_in(std::size_t focus, std::string_view text) {
        tree.set_focused(ids[focus]);
        key(text);
        return std::exchange(model.ran, {});
    }
    std::uint64_t menu_runs() const { return static_cast<std::uint64_t>(model.edit.get().activations); }
};
using Ran = std::vector<std::string>;
}

TEST_CASE("a part's shortcut acts while the focus is in it, the window's elsewhere") {
    Fixture f;
    CHECK(f.ran_in(2, "Delete") == Ran{"delete file"});
    CHECK(f.menu_runs() == 0);
    CHECK(f.ran_in(1, "Delete").empty());
    CHECK(f.menu_runs() == 1);
    f.tree.clear_focus();
    f.key("Delete");
    CHECK(f.menu_runs() == 2);
    CHECK(f.model.ran.empty());
}

TEST_CASE("the innermost part's shortcut wins, and what it lacks is asked of the parts around it") {
    Fixture f;
    CHECK(f.ran_in(4, "Ctrl+D") == Ran{"line"});
    CHECK(f.ran_in(2, "Ctrl+D") == Ran{"panel"});
    CHECK(f.ran_in(4, "Delete") == Ran{"delete file"});
    CHECK(f.menu_runs() == 0);
}

TEST_CASE("a text field in the part keeps its own keys") {
    Fixture f;
    CHECK(f.ran_in(3, "Delete").empty());
    CHECK(f.menu_runs() == 0);
    CHECK(f.ran_in(3, "Ctrl+D") == Ran{"panel"});
}

TEST_CASE("a part's keys are asked at each press") {
    Fixture f;
    CHECK(f.ran_in(4, "F2") == Ran{"rename"});
    f.model.renamed_key = "F7";
    CHECK(f.ran_in(4, "F2").empty());
    CHECK(f.ran_in(4, "F7") == Ran{"rename"});
}

TEST_CASE("a two-key shortcut of a part, and one of the window starting the same way") {
    Fixture f;
    CHECK(f.ran_in(4, "Ctrl+K").empty());
    CHECK(f.tree.shortcut_started());
    f.key("Ctrl+C");
    CHECK(std::exchange(f.model.ran, {}) == Ran{"comment"});
    f.key("Ctrl+K");
    f.key("Ctrl+S");
    CHECK(f.model.ran.empty());
    CHECK(f.menu_runs() == 1);
    f.ran_in(2, "Ctrl+K");   // outside the inner part: the menu's alone
    f.key("Ctrl+C");
    CHECK(f.model.ran.empty());
}

TEST_CASE("the text a lone letter also sends is dropped") {
    Fixture f;
    CHECK(f.ran_in(4, "J") == Ran{"next"});
    CHECK(f.tree.swallows_text_input());
}

TEST_CASE("in a popup, only the shortcuts of its own parts act") {
    Fixture f;
    auto shown = f.model.popup.get();
    shown.open = true;
    f.model.popup.set(shown);
    for (std::uint64_t v = 2; v < 4; ++v) f.snap = f.tree.build_snapshot(500, 400, v);
    REQUIRE(f.tree.popup_owner() != 0);
    f.tree.set_focused(f.tree.focus_ring().front());   // the popup's, while it is open
    f.key("F6");
    CHECK(std::exchange(f.model.ran, {}) == Ran{"popup's"});
    f.key("Ctrl+D");
    CHECK(f.model.ran.empty());
    CHECK(f.menu_runs() == 0);
}

TEST_CASE("a window that is one part with shortcuts has them") {
    struct Alone {
        int ran = 0;
        Field<Button> only{{"Only"}};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.shortcuts({{keys_of("F2"), [this] { ++ran; }}}, [&] { vb.widget(only); });
        }
    } m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(300, 200, 1);
    tree.set_focused(tree.leaf_ids()[0]);
    route_event(tree, snap.get(), KeyPress{keys::f1 + 1, 0});
    CHECK(m.ran == 1);
}
