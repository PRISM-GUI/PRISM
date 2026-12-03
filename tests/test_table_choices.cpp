// Table cells edited with a drop-down of choices (TableSource::cell_choices): starting an edit
// opens the list instead of the text editor; picking hands the choice to set_cell.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
// Option name (read-only) and its value, picked among three.
struct Options {
    std::vector<std::string> names{"buildtype", "name"};
    std::vector<std::string> values{"debug", "app"};
    std::vector<std::pair<size_t, std::string>> sets;
    size_t column_count() const { return 2; }
    size_t row_count() const { return names.size(); }
    std::string cell_text(size_t r, size_t c) const { return c == 0 ? names[r] : values[r]; }
    std::string_view header(size_t c) const { return c == 0 ? "Option" : "Value"; }
    bool editable(size_t c) const { return c == 1; }
    std::vector<std::string> cell_choices(size_t r, size_t c) const {
        return r == 0 && c == 1 ? std::vector<std::string>{"plain", "debug", "release"} : std::vector<std::string>{};
    }
    bool set_cell(size_t r, size_t c, std::string_view t) {
        if (c == 1) values[r] = std::string(t);
        sets.emplace_back(r, std::string(t));
        return true;
    }
};

struct Page {
    Options options;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(options); }
};

struct Fixture {
    Page p;
    WidgetTree tree{p};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(400, 300, 1);
    uint64_t v = 1;
    TableState& ts() {
        auto find = [](auto& self, WidgetNode& n) -> WidgetNode* {
            if (n.layout_kind == LayoutKind::Table) return &n;
            for (auto& c : n.children)
                if (auto* t = self(self, c)) return t;
            return nullptr;
        };
        return **std::any_cast<std::shared_ptr<TableState>>(&find(find, tree.root())->edit_state);
    }
    float row_y(size_t r) { return ts().row_height.raw() * (static_cast<float>(r) + 1.5f); }
    float value_x() { return column_edges(ts())[1] + 10.f; }
    float option_y(size_t i) { return ts().row_height.raw() * 2.f + 28.f * (static_cast<float>(i) + 0.5f); }   // the list opened on row 0
    void frame() { snap = tree.build_snapshot(400, 300, ++v); }
    void click(float x, float y, uint8_t clicks = 1) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true, 0, clicks});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false, 0, clicks});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
    void type(std::string_view s) { route_event(tree, snap.get(), TextInput{std::string(s)}); frame(); }
    bool list_shows(std::string_view text) const {
        for (auto& c : snap->overlay.commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
    void open_list() { click(value_x(), row_y(0), 2); }
};
}

TEST_CASE("a double-click on a choice cell opens the list, not the text editor") {
    Fixture f;
    f.open_list();
    REQUIRE(f.ts().choosing);
    CHECK_FALSE(f.ts().editing);
    CHECK(f.ts().choosing->highlighted == 1);   // the current value, "debug"
    CHECK(f.list_shows("plain"));
    CHECK(f.list_shows("release"));
}

TEST_CASE("clicking the second choice hands it to set_cell and closes the list") {
    Fixture f;
    f.open_list();
    f.click(f.value_x(), f.option_y(1));
    REQUIRE(f.p.options.sets.size() == 1);
    CHECK(f.p.options.sets[0] == std::pair<size_t, std::string>{0, "debug"});
    CHECK_FALSE(f.ts().choosing);
    CHECK_FALSE(f.list_shows("plain"));
}

TEST_CASE("F2, the arrows and Enter pick a choice") {
    Fixture f;
    f.click(300, f.row_y(0));
    f.key(keys::f2);
    REQUIRE(f.ts().choosing);
    f.key(keys::down);
    f.key(keys::enter);
    REQUIRE(f.p.options.sets.size() == 1);
    CHECK(f.p.options.sets[0].second == "release");
    CHECK(f.p.options.values[0] == "release");
}

TEST_CASE("a typed letter jumps to the next choice starting with it") {
    Fixture f;
    f.open_list();
    f.type("p");
    CHECK(f.ts().choosing->highlighted == 0);
    f.type("R");
    CHECK(f.ts().choosing->highlighted == 2);
    f.key(keys::enter);
    CHECK(f.p.options.values[0] == "release");
}

TEST_CASE("Escape closes the list and calls nothing") {
    Fixture f;
    f.open_list();
    f.key(keys::escape);
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.p.options.sets.empty());
}

TEST_CASE("a press outside the list closes it and calls nothing") {
    Fixture f;
    f.open_list();
    f.click(f.value_x(), 280);
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.p.options.sets.empty());
}

TEST_CASE("a cell with no choices still edits as text") {
    Fixture f;
    f.click(300, f.row_y(1));
    f.key(keys::f2);
    CHECK_FALSE(f.ts().choosing);
    REQUIRE(f.ts().editing);
    CHECK(f.ts().editing->row == 1);
}

TEST_CASE("an editable choice cell draws a drop-down arrow, and only that one") {
    Fixture f;
    auto arrows = [&] {
        std::size_t n = 0;
        for (auto& dl : f.snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == "\xe2\x96\xbe") ++n;
        return n;
    };
    CHECK(arrows() == 1);   // row 0's value; row 1 and the names have none
}
