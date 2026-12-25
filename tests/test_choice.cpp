// A fixed choice among strings known at run time (ui::Choice): a dropdown that, unlike a
// ComboBox, takes nothing else.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <string_view>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Form {
    Field<Choice> port{{.options = {"/dev/ttyUSB0", "/dev/ttyUSB1", "/dev/ttyACM0"}, .placeholder = "Pick a port"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.widget(port); }
};

struct Fixture {
    Form m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(300, 200, 1);
    uint64_t v = 1;
    void frame() { snap = tree.build_snapshot(300, 200, ++v); }
    void click(float x, float y) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
    bool shows(std::string_view text) const {
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        for (auto& c : snap->overlay.commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
};
}

TEST_CASE("nothing chosen shows the placeholder; a click on an option chooses it") {
    Fixture f;
    CHECK(f.shows("Pick a port"));
    f.click(20, 15);                 // opens the list below: rows of 28 from y = 30
    CHECK(f.shows("/dev/ttyACM0"));
    f.click(20, 30 + 28 * 2 + 14);   // the third option
    CHECK(f.m.port.get().selected == std::optional<std::size_t>{2});
    CHECK(f.shows("/dev/ttyACM0"));
    CHECK_FALSE(f.shows("Pick a port"));
}

TEST_CASE("arrow keys step through the options") {
    Fixture f;
    f.tree.set_focused(f.tree.leaf_ids()[0]);
    f.key(keys::down);
    CHECK(f.m.port.get().selected == std::optional<std::size_t>{1});
    f.key(keys::up);
    CHECK(f.m.port.get().selected == std::optional<std::size_t>{0});
}

TEST_CASE("options the app changes at run time; a choice past their end is no choice") {
    Fixture f;
    f.m.port.set({.options = {"a", "b", "c"}, .selected = 2});
    f.frame();
    f.m.port.set({.options = {"a"}, .selected = 2, .placeholder = "none"});   // the port went away
    f.frame();
    CHECK(f.shows("none"));
    f.m.port.set({.options = {}, .placeholder = "No ports"});
    f.frame();
    f.tree.set_focused(f.tree.leaf_ids()[0]);
    f.key(keys::down);   // nothing to step to: no crash, no choice
    f.click(20, 15);
    CHECK_FALSE(f.m.port.get().selected.has_value());
    CHECK(f.shows("No ports"));
}

TEST_CASE("assistive tech hears the chosen option") {
    Field<Choice> c{{.options = {"x", "y"}, .selected = 1}};
    AccessInfo a;
    Widget<Choice>::describe(c, a);
    CHECK(Widget<Choice>::access_role == Role::ComboBox);
    CHECK(a.value == "y");
}

TEST_CASE("set_options keeps the chosen text, at its new index") {
    Choice c{.options = {"a", "b", "c"}, .selected = 1};
    c.set_options({"b", "a", "c"});
    CHECK(c.options == std::vector<std::string>{"b", "a", "c"});
    CHECK(c.selected == std::optional<std::size_t>{0});   // "b", wherever it moved to
    REQUIRE(c.chosen() != nullptr);
    CHECK(*c.chosen() == "b");
}

TEST_CASE("set_options with other names at the same length chooses nothing") {
    Choice c{.options = {"a", "b", "c"}, .selected = 1};
    c.set_options({"x", "y", "z"});
    CHECK_FALSE(c.selected.has_value());
    CHECK_FALSE(c.chosen());
}

TEST_CASE("set_options keeps a name that survives a shorter list") {
    Choice c{.options = {"a", "b", "c"}, .selected = 2};
    c.set_options({"c", "a"});
    CHECK(c.selected == std::optional<std::size_t>{0});
    REQUIRE(c.chosen() != nullptr);
    CHECK(*c.chosen() == "c");
}

TEST_CASE("set_options drops a name the new list does not have") {
    Choice c{.options = {"a", "b", "c"}, .selected = 2};
    c.set_options({"a", "b"});
    CHECK_FALSE(c.selected.has_value());
}

TEST_CASE("set_options keeps a name an appended option leaves in place") {
    Choice c{.options = {"a"}, .selected = 0};
    c.set_options({"a", "b"});
    CHECK(c.selected == std::optional<std::size_t>{0});
}

TEST_CASE("set_options leaves no choice when there was none") {
    Choice c{.options = {"a", "b"}};
    c.set_options({"b", "a"});
    CHECK_FALSE(c.selected.has_value());
}

namespace {
// The width a choice among `options` gets in a row of `row_w`, beside a label.
struct Row {
    Field<Choice> choice;
    Field<Label<>> after{{"after"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.hstack(choice, after); }
};

float width_in_row(std::vector<std::string> options, int row_w) {
    Row m{.choice{{.options = std::move(options), .selected = 0}}};
    WidgetTree tree{m};
    const auto snap = tree.build_snapshot(row_w, 60, 1);
    for (auto& [id, box] : snap->geometry)
        if (id == tree.leaf_ids()[0]) return box.extent.w.raw();
    return 0.f;
}
}  // namespace

TEST_CASE("a choice asks for the room of its longest option, chosen or not, up to twice the usual width") {
    const std::string longer(30, 'm');
    CHECK(width_in_row({"a", "b"}, 1000) == 200.f);
    const float fits = width_in_row({"a", longer}, 1000);
    CHECK(fits > 200.f);
    CHECK(fits < 400.f);
    CHECK(width_in_row({"a", std::string(300, 'm')}, 1000) == 400.f);
}

TEST_CASE("in a row too narrow for it, a choice is cut and leaves its neighbour in the window") {
    CHECK(width_in_row({"a", std::string(300, 'm')}, 260) < 250.f);
}
