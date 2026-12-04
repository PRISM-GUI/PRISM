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
// Option name (read-only) and its value; the rows flagged in `choosy` pick theirs among three.
struct Options {
    std::vector<std::string> names{"buildtype", "name"};
    std::vector<std::string> values{"debug", "app"};
    std::vector<bool> choosy{true, false};
    std::vector<std::pair<size_t, std::string>> sets;
    size_t column_count() const { return 2; }
    size_t row_count() const { return names.size(); }
    std::string cell_text(size_t r, size_t c) const { return c == 0 ? names[r] : values[r]; }
    std::string_view header(size_t c) const { return c == 0 ? "Option" : "Value"; }
    bool editable(size_t c) const { return c == 1; }
    std::vector<std::string> cell_choices(size_t r, size_t c) const {
        return choosy[r] && c == 1 ? std::vector<std::string>{"plain", "debug", "release"} : std::vector<std::string>{};
    }
    bool set_cell(size_t r, size_t c, std::string_view t) {
        if (c == 1) values[r] = std::string(t);
        sets.emplace_back(r, std::string(t));
        return true;
    }
};

Options tall_options() {
    Options o;
    o.names.clear();
    o.values.clear();
    for (int i = 0; i < 8; ++i) {
        o.names.push_back("opt" + std::to_string(i));
        o.values.push_back("debug");
    }
    o.choosy.assign(8, true);
    return o;
}

struct Page {
    Options options;
    bool with_button;
    Field<Button> go{{"Go"}};
    Field<int> rev{0};
    void view(WidgetTree::ViewBuilder& vb) {
        if (with_button) vb.widget(go);
        vb.table(options).depends_on(rev);
    }
};

struct Fixture {
    Page p;
    WidgetTree tree{p};
    std::unique_ptr<SceneSnapshot> snap;
    uint64_t v = 1;
    float w, h;
    explicit Fixture(Options o = {}, bool with_button = false, float w_ = 400, float h_ = 300)
        : p{std::move(o), with_button}, w(w_), h(h_) { snap = tree.build_snapshot(w, h, 1); }
    WidgetNode& table_node() {
        auto find = [](auto& self, WidgetNode& n) -> WidgetNode* {
            if (n.layout_kind == LayoutKind::Table) return &n;
            for (auto& c : n.children)
                if (auto* t = self(self, c)) return t;
            return nullptr;
        };
        return *find(find, tree.root());
    }
    TableState& ts() { return **std::any_cast<std::shared_ptr<TableState>>(&table_node().edit_state); }
    Point origin() { return find_widget_rect(*snap, table_node().id)->origin; }
    float row_y(size_t r) { return origin().y.raw() + ts().row_height.raw() * (static_cast<float>(r) + 1.5f); }
    float value_x() { return origin().x.raw() + column_edges(ts())[1] + 10.f; }
    float option_y(size_t row, size_t i) {   // the list opened on `row`, below it
        return row_y(row) + ts().row_height.raw() / 2.f + 28.f * (static_cast<float>(i) + 0.5f);
    }
    void frame() { snap = tree.build_snapshot(w, h, ++v); }
    void click(float x, float y, uint8_t clicks = 1) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true, 0, clicks});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false, 0, clicks});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
    void type(std::string_view s) { route_event(tree, snap.get(), TextInput{std::string(s)}); frame(); }
    void scroll(float x, float y) {
        route_event(tree, snap.get(), MouseScroll{Point{X{x}, Y{y}}, DX{0}, DY{-1}});
        frame();
    }
    bool list_shows(std::string_view text) const {
        for (auto& c : snap->overlay.commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
    void open_list(size_t row = 0) { click(value_x(), row_y(row), 2); }
    Rect popup_in_window() {
        const WidgetNode* owner = tree.popup_node();
        return Rect{origin() + (owner->popup_area->origin - Point{}), owner->popup_area->extent};
    }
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

TEST_CASE("the open list is the tree's popup, its owner the table") {
    Fixture f;
    f.open_list();
    CHECK(f.tree.popup_owner() == f.table_node().id);
    f.key(keys::escape);
    CHECK(f.tree.popup_owner() == 0);
    CHECK(f.table_node().edit_state.has_value());   // closing the popup leaves the table's state alone
}

TEST_CASE("clicking a choice other than the current one hands it to set_cell and closes the list") {
    Fixture f;
    f.open_list();
    f.click(f.value_x(), f.option_y(0, 2));
    REQUIRE(f.p.options.sets.size() == 1);
    CHECK(f.p.options.sets[0] == std::pair<size_t, std::string>{0, "release"});
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.tree.popup_owner() == 0);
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

TEST_CASE("a letter key press jumps too: the backend's text event after it is swallowed") {
    Fixture f;
    f.open_list();
    f.key('p');
    CHECK(f.ts().choosing->highlighted == 0);
}

TEST_CASE("Escape closes the list and calls nothing") {
    Fixture f;
    f.open_list();
    f.key(keys::escape);
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.p.options.sets.empty());
}

TEST_CASE("a press in the table outside the list closes it and calls nothing") {
    Fixture f;
    f.open_list();
    f.click(f.origin().x.raw() + 10.f, f.row_y(1));   // the first column: the list hangs under the second
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.tree.popup_owner() == 0);
    CHECK(f.p.options.sets.empty());
}

TEST_CASE("a press on another widget closes the list and calls nothing") {
    Fixture f{{}, true};
    f.open_list();
    REQUIRE(f.ts().choosing);
    float y = f.origin().y.raw() / 2.f;   // the button is above the table
    f.click(20.f, y);
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.tree.popup_owner() == 0);
    CHECK_FALSE(f.list_shows("plain"));
    CHECK(f.p.options.sets.empty());
}

TEST_CASE("a scroll closes the list") {
    Fixture f;
    f.open_list();
    f.scroll(f.value_x(), f.row_y(1));
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.tree.popup_owner() == 0);
    CHECK_FALSE(f.list_shows("plain"));
}

TEST_CASE("a list near the window's bottom opens above its cell") {
    Fixture f{tall_options(), false, 400, 280};
    f.open_list(7);
    REQUIRE(f.tree.popup_owner() != 0);
    Rect area = f.popup_in_window();
    float cell_top = f.row_y(7) - f.ts().row_height.raw() / 2.f;
    CHECK(area.origin.y.raw() + area.extent.h.raw() == doctest::Approx(cell_top));
}

TEST_CASE("a list below its cell when there is room") {
    Fixture f;
    f.open_list();
    Rect area = f.popup_in_window();
    CHECK(area.origin.y.raw() == doctest::Approx(f.row_y(0) + f.ts().row_height.raw() / 2.f));
}

TEST_CASE("a list wider than the room right of its cell slides left to stay in the window") {
    Fixture f{{}, false, 150, 300};
    set_column_width(f.ts(), 1, 30.f);   // a narrow column at the window's right edge: the list is wider
    f.frame();
    f.open_list();
    REQUIRE(f.tree.popup_owner() != 0);
    Rect area = f.popup_in_window();
    CHECK(area.origin.x.raw() + area.extent.w.raw() <= doctest::Approx(150.f));
    CHECK(area.origin.x.raw() >= 0.f);
}

TEST_CASE("rows changing while the list is open close it") {
    Fixture f;
    f.open_list();
    REQUIRE(f.ts().choosing);
    f.p.rev.set(1);
    f.frame();
    CHECK_FALSE(f.ts().choosing);
    CHECK(f.tree.popup_owner() == 0);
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
    std::size_t n = 0;
    for (auto& dl : f.snap->draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == "\xe2\x96\xbe") ++n;
    CHECK(n == 1);   // row 0's value; row 1 and the names have none
}
