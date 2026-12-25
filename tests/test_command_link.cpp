// A line to click: an icon, what it does, a note and its key (ui::CommandLink).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <algorithm>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Page {
    Field<CommandLink> find{{.text = "Find in Files", .note = "every file of the project", .keys = "Ctrl+Shift+F"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.vstack(find); }
};

struct Fixture {
    Page m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap;
    float width;
    uint64_t v = 0;

    explicit Fixture(float w) : width{w} {
        tree.set_theme(classic_dark_theme());
        frame();
    }
    void frame() { snap = tree.build_snapshot(width, 100, ++v); }
    void click(float x, float y) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false});
        frame();
    }
    std::vector<std::string> words() const {
        std::vector<std::string> out;
        for (const auto& c : snap->draw_lists.front()->commands)
            if (const auto* t = std::get_if<TextCmd>(&c)) out.push_back(t->text);
        return out;
    }
};
}

TEST_CASE("a command link says what it does, a note and its key") {
    const Fixture f{600};
    CHECK(f.words() == std::vector<std::string>{"Find in Files", "every file of the project", "Ctrl+Shift+F"});
}

TEST_CASE("a click anywhere on its line counts, one beside it does not") {
    Fixture f{900};
    f.click(10, 10);
    f.click(Widget<CommandLink>::widest.raw() - 10, 10);
    CHECK(f.m.find.get().click_count == 2);
    f.click(Widget<CommandLink>::widest.raw() + 10, 10);
    CHECK(f.m.find.get().click_count == 2);
}

TEST_CASE("Enter clicks the one with the focus") {
    Fixture f{600};
    route_event(f.tree, f.snap.get(), KeyPress{keys::tab, 0});
    route_event(f.tree, f.snap.get(), KeyPress{keys::enter, 0});
    CHECK(f.m.find.get().click_count == 1);
}

TEST_CASE("without room the note is cut, not what it does nor its key") {
    const Fixture f{260};
    const auto words = f.words();
    CHECK(words.front() == "Find in Files");
    CHECK(words.back() == "Ctrl+Shift+F");
    CHECK(std::ranges::find(words, std::string{"every file of the project"}) == words.end());
}
