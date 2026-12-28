// ui::TextHistory and ui::keep_history: a one-line field that remembers what was entered.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/input/hit_test.hpp>
#include <prism/ui/text_history.hpp>
#include <prism/ui/text_input_hooks.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;
using prism::ui::keep_history;
using prism::ui::TextHistory;

// --- the entries, on their own ---

TEST_CASE("an entry joins the history unless it is empty or the one just before it") {
    TextHistory history;
    history.add("a");
    history.add("a");   // pressed Enter twice on the same line
    history.add("");    // Enter on an empty line
    history.add("b");
    history.add("a");   // not the one just before: kept
    CHECK(history.entries() == std::vector<std::string>{"a", "b", "a"});
}

TEST_CASE("past a thousand entries the oldest makes room") {
    TextHistory history;
    for (int i = 0; i < 1005; ++i) history.add(std::to_string(i));
    CHECK(history.size() == TextHistory::most);
    CHECK(history.entries().front() == "5");
    CHECK(history.entries().back() == "1004");
}

TEST_CASE("older walks back from the newest and stops at the oldest") {
    TextHistory history;
    history.add("one");
    history.add("two");
    CHECK(history.older("draft") == "two");
    CHECK(history.older("ignored") == "one");
    CHECK(history.older("ignored") == std::nullopt);
}

TEST_CASE("newer walks forward, gives the draft back, and stops there") {
    TextHistory history;
    history.add("one");
    history.add("two");
    REQUIRE(history.older("draft") == "two");
    REQUIRE(history.older("two") == "one");
    CHECK(history.newer("one") == "two");
    CHECK(history.newer("two") == "draft");
    CHECK(history.newer("draft") == std::nullopt);
}

TEST_CASE("nothing to walk says nothing, either way") {
    TextHistory history;
    CHECK(history.older("draft") == std::nullopt);
    CHECK(history.newer("draft") == std::nullopt);
}

TEST_CASE("an entry edited while walking becomes the draft to come back to") {
    TextHistory history;
    history.add("one");
    history.add("two");
    REQUIRE(history.older("draft") == "two");
    CHECK(history.older("two and more") == "one");
    CHECK(history.newer("one") == "two");
    CHECK(history.newer("two") == "two and more");
}

TEST_CASE("a new entry ends the walk where it was, on the newest one") {
    TextHistory history;
    history.add("one");
    REQUIRE(history.older("draft") == "one");
    history.add("two");
    CHECK(history.older("draft again") == "two");
}

// --- the field, with the keys a user presses ---

namespace {

// A window holding one field, its history: what the app would keep.
struct Window {
    Field<ui::TextField<>> line{{}};
    std::shared_ptr<TextHistory> history = std::make_shared<TextHistory>();
    Connection kept;

    explicit Window(std::vector<std::string> before = {}) {
        for (auto& entry : before) history->add(entry);
        kept = keep_history(line, history);
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(line); }
};

// The window as the user sees it: a frame to route events against, and the keyboard in the field.
struct Shown {
    Window model;
    WidgetTree tree{model};
    std::uint64_t version = 0;
    std::shared_ptr<SceneSnapshot> snap;

    explicit Shown(std::vector<std::string> before = {}) : model(std::move(before)) {
        frame();
        click_the_field();
    }
    void frame() {
        snap = tree.build_snapshot(800, 600, ++version);
        tree.clear_dirty();
    }
    void click_the_field() {
        const auto rect = prism::input::find_widget_rect(*snap, tree.leaf_ids().at(0));
        REQUIRE(rect.has_value());
        const Point at{rect->origin.x + DX{10}, rect->origin.y + DY{rect->extent.h.raw() / 2}};
        route_event(tree, snap.get(), MouseButton{at, buttons::left, true});
        route_event(tree, snap.get(), MouseButton{at, buttons::left, false});
        frame();
    }
    void type(std::string text) {
        route_event(tree, snap.get(), TextInput{std::move(text)});
        frame();
    }
    void key(std::int32_t k) {
        route_event(tree, snap.get(), KeyPress{k, 0});
        frame();
    }
    [[nodiscard]] std::string text() const { return model.line.get().value; }
};

} // namespace

TEST_CASE("Up shows the line before and Down comes back to what was being typed") {
    Shown w({"first", "second"});
    w.model.line.set({.value = "draft"});
    w.key(keys::up);
    CHECK(w.text() == "second");
    w.key(keys::up);
    CHECK(w.text() == "first");
    w.key(keys::up);   // nothing older: the field keeps what it shows
    CHECK(w.text() == "first");
    w.key(keys::down);
    CHECK(w.text() == "second");
    w.key(keys::down);
    CHECK(w.text() == "draft");
    w.key(keys::down);   // past the draft: nothing more
    CHECK(w.text() == "draft");
}

TEST_CASE("the page keys still scroll what the field is in") {
    Shown w;
    CHECK(ui::has_text_key_hook(&w.model.line, KeyPress{keys::up, 0}));
    CHECK_FALSE(ui::has_text_key_hook(&w.model.line, KeyPress{keys::page_down, 0}));
}

TEST_CASE("the page keys are left to the field") {
    Shown w({"first", "second"});
    w.model.line.set({.value = "draft"});
    w.key(keys::page_up);
    CHECK(w.text() == "draft");
}

TEST_CASE("Enter remembers the line, and another line typed after it joins the history") {
    Shown w;
    w.model.line.set({.value = "ls -l"});
    w.key(keys::enter);
    REQUIRE(w.model.history->entries() == std::vector<std::string>{"ls -l"});
    w.model.line.set({});
    w.type("make");
    w.key(keys::enter);
    CHECK(w.model.history->entries() == std::vector<std::string>{"ls -l", "make"});
    w.key(keys::up);
    CHECK(w.text() == "make");
    w.key(keys::up);
    CHECK(w.text() == "ls -l");
}

TEST_CASE("an app whose own on_submit empties the field first still gets the line remembered") {
    struct Emptied {
        Field<ui::TextField<>> line{{.value = "ls -l"}};
        std::shared_ptr<TextHistory> history = std::make_shared<TextHistory>();
        // A prompt's: it takes the line and empties the field, before the history hears of it.
        Connection emptied = ui::on_text_submit(&line, [this](std::string_view) { line.set({}); });
        Connection kept = keep_history(line, history);
        void view(WidgetTree::ViewBuilder& vb) { vb.widget(line); }
    };

    Emptied model;
    WidgetTree tree{model};
    std::uint64_t version = 1;
    auto snap = tree.build_snapshot(800, 600, version);
    const auto rect = prism::input::find_widget_rect(*snap, tree.leaf_ids().at(0));
    REQUIRE(rect.has_value());
    const Point at{rect->origin.x + DX{10}, rect->origin.y + DY{rect->extent.h.raw() / 2}};
    route_event(tree, snap.get(), MouseButton{at, buttons::left, true});
    route_event(tree, snap.get(), MouseButton{at, buttons::left, false});
    snap = tree.build_snapshot(800, 600, ++version);
    route_event(tree, snap.get(), KeyPress{keys::enter, 0});
    CHECK(model.line.get().value.empty());
    CHECK(model.history->entries() == std::vector<std::string>{"ls -l"});
}

TEST_CASE("the one Connection it returns ends the arrows and Enter together") {
    Shown w({"one"});
    w.model.line.set({.value = "two"});
    w.model.kept.disconnect();
    w.key(keys::enter);
    CHECK(w.model.history->entries() == std::vector<std::string>{"one"});
    w.key(keys::up);
    CHECK(w.text() == "two");
}
