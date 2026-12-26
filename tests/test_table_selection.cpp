// vb.table(...).selection(rows): the app reads the rows the user selected, and selects rows itself.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/core/list.hpp>

#include <optional>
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
struct Cols {
    std::vector<std::string> name = {"a", "b", "c", "d"};
    size_t column_count() const { return 1; }
    size_t row_count() const { return name.size(); }
    std::string_view header(size_t) const { return "Name"; }
    std::string cell_text(size_t r, size_t) const { return name[r]; }
};
struct Doc {
    Cols data;
    Field<std::vector<size_t>> picked;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).selection(picked); }
};

WidgetNode* find_table(WidgetNode& node) {
    if (node.layout_kind == LayoutKind::Table) return &node;
    for (auto& c : node.children)
        if (auto* t = find_table(c)) return t;
    return nullptr;
}
TableState& table_state(WidgetTree& tree) {
    auto* n = find_table(tree.root());
    REQUIRE(n);
    return **std::any_cast<std::shared_ptr<TableState>>(&n->edit_state);
}
void click(WidgetTree& tree, const SceneSnapshot* snap, float y) {
    route_event(tree, snap, MouseButton{Point{X{20}, Y{y}}, buttons::left, true});
    route_event(tree, snap, MouseButton{Point{X{20}, Y{y}}, buttons::left, false});
}
} // namespace

TEST_CASE("the app's field holds the rows the user selects") {
    Doc doc;
    WidgetTree tree{doc};
    auto snap = tree.build_snapshot(400, 300, 1);
    float h = table_state(tree).row_height.raw();
    click(tree, snap.get(), h * 2.5f);   // header, then rows 0, 1: this is row 1
    CHECK(doc.picked.get() == std::vector<size_t>{1});
}

TEST_CASE("the app selects rows by setting its field") {
    Doc doc;
    WidgetTree tree{doc};
    auto snap = tree.build_snapshot(400, 300, 1);
    doc.picked = std::vector<size_t>{0, 3};
    auto& ts = table_state(tree);
    CHECK(is_selected(ts, 0));
    CHECK(is_selected(ts, 3));
    CHECK_FALSE(is_selected(ts, 1));
    doc.picked = std::vector<size_t>{};
    CHECK_FALSE(is_selected(ts, 0));
    CHECK_FALSE(is_selected(ts, 3));
}

#if __cpp_impl_reflection
namespace {
struct Row {
    std::string name;
};

// A table over a List: its rows move when the list inserts or removes, and the app's selected
// rows are source indices, so they must move with them (as a list's selection does).
struct RowsModel {
    List<Row> items;
    Field<std::vector<size_t>> picked;
    RowsModel() {
        for (auto name : {"a", "b", "c", "d", "e", "f"}) items.push_back(Row{name});
    }
    void view(WidgetTree::ViewBuilder& vb) { vb.table(items).selection(picked); }
};

void first_frame(WidgetTree& tree) { (void)tree.build_snapshot(400, 300, 1); }
} // namespace

TEST_CASE("an erase before the selected rows shifts them up") {
    RowsModel model;
    WidgetTree tree{model};
    first_frame(tree);
    model.picked = std::vector<size_t>{2, 5};
    model.items.erase(0);
    CHECK(model.picked.get() == std::vector<size_t>{1, 4});
}

TEST_CASE("erasing a selected row takes it out of the selection") {
    RowsModel model;
    WidgetTree tree{model};
    first_frame(tree);
    model.picked = std::vector<size_t>{2, 5};
    model.items.erase(2);
    CHECK(model.picked.get() == std::vector<size_t>{4});
}

TEST_CASE("an insert before the selected rows shifts them up") {
    RowsModel model;
    WidgetTree tree{model};
    first_frame(tree);
    model.picked = std::vector<size_t>{2, 5};
    model.items.insert(0, Row{"z"});
    CHECK(model.picked.get() == std::vector<size_t>{3, 6});
}

TEST_CASE("an append leaves the selected rows alone") {
    RowsModel model;
    WidgetTree tree{model};
    first_frame(tree);
    model.picked = std::vector<size_t>{2, 5};
    model.items.push_back(Row{"z"});
    CHECK(model.picked.get() == std::vector<size_t>{2, 5});
}

TEST_CASE("clearing the list empties the selection") {
    RowsModel model;
    WidgetTree tree{model};
    first_frame(tree);
    model.picked = std::vector<size_t>{2, 5};
    model.items.clear();
    CHECK(model.picked.get().empty());
}

TEST_CASE("a row moved past the others keeps the selection ascending") {
    RowsModel model;
    WidgetTree tree{model};
    first_frame(tree);
    model.picked = std::vector<size_t>{2, 5};
    model.items.move(5, 0);
    CHECK(model.picked.get() == std::vector<size_t>{0, 3});
}

#endif // __cpp_impl_reflection

// ---- Opening a row, the app's sort, a stretched column ----

namespace {
struct SortedDoc {
    Cols data;
    Field<std::optional<SortSpec>> by{SortSpec{0, true}};
    std::vector<size_t> opened;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.table(data).sort(by).on_activate([this](size_t row) { opened.push_back(row); });
    }
};
void press_twice(WidgetTree& tree, const SceneSnapshot* snap, float y) {
    click(tree, snap, y);
    MouseButton second{Point{X{20}, Y{y}}, buttons::left, true};
    second.clicks = 2;
    route_event(tree, snap, second);
}
} // namespace

TEST_CASE("a double-click or Enter opens the row, by its place in the source") {
    SortedDoc doc;
    WidgetTree tree(doc);
    auto snap = tree.build_snapshot(300, 200, 1);
    press_twice(tree, snap.get(), 24.f + 5.f);   // the first row shown: "d"
    CHECK(doc.opened == std::vector<size_t>{3});
    prism::app::handle_table_input(table_state(tree), KeyPress{keys::down, 0});
    const auto entered = prism::app::handle_table_input(table_state(tree), KeyPress{keys::enter, 0});
    CHECK(entered.activated == std::optional<size_t>{2});
}

TEST_CASE("a plain click tells its cell, by its place in the source") {
    struct Doc {
        Cols data;
        Field<std::optional<SortSpec>> by{SortSpec{0, true}};
        std::vector<CellPlace> clicked;
        void view(WidgetTree::ViewBuilder& vb) {
            vb.table(data).sort(by).on_cell_click([this](CellPlace cell) { clicked.push_back(cell); });
        }
    } doc;
    WidgetTree tree(doc);
    auto snap = tree.build_snapshot(300, 200, 1);
    press_twice(tree, snap.get(), 24.f + 5.f);
    CHECK(doc.clicked == std::vector<CellPlace>{{3, 0}});
    const auto far_right = prism::app::handle_table_input(table_state(tree), MouseButton{Point{X{290}, Y{24.f + 30.f}}, buttons::left, true});
    CHECK(far_right.clicked == CellPlace{2, table_state(tree).column_count - 1});
    const MouseButton with_shift{Point{X{20}, Y{24.f + 5.f}}, buttons::left, true, mods::shift};
    CHECK_FALSE(prism::app::handle_table_input(table_state(tree), with_shift).clicked);
}

TEST_CASE("the app's sort and the headers follow each other") {
    SortedDoc doc;
    WidgetTree tree(doc);
    auto snap = tree.build_snapshot(300, 200, 1);
    CHECK(table_state(tree).order == std::vector<size_t>{3, 2, 1, 0});
    click(tree, snap.get(), 5.f);   // the header
    CHECK(doc.by.get() == SortSpec{0, false});
    doc.by.set(std::nullopt);
    CHECK_FALSE(table_state(tree).sort.get().has_value());
}

TEST_CASE("a stretched column takes what the others leave, and never less than its own width") {
    TableState ts;
    ts.column_count = 3;
    ts.stretch_column = 0;
    ts.viewport_w = Width{500.f};
    CHECK(column_edges(ts) == std::vector<float>{0.f, 260.f, 380.f, 500.f});
    ts.viewport_w = Width{200.f};
    CHECK(column_edges(ts) == std::vector<float>{0.f, 120.f, 240.f, 360.f});
}

namespace {
struct Many {
    size_t column_count() const { return 1; }
    size_t row_count() const { return 500; }
    std::string_view header(size_t) const { return "Name"; }
    std::string cell_text(size_t r, size_t) const { return "row " + std::to_string(r); }
};
struct Long {
    Many data;
    Field<std::vector<size_t>> picked;
    Field<std::string> filter;
    Field<std::optional<size_t>> wanted;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).selection(picked).filter(filter).reveal(wanted); }
};
bool on_screen(const TableState& ts, size_t row) {
    const float top = static_cast<float>(view_position(ts, row)) * ts.row_height.raw() - ts.scroll_y.raw();
    return top >= 0.f && top + ts.row_height.raw() <= ts.viewport_h.raw() + 0.5f;
}
} // namespace

TEST_CASE("the app shows a row by setting a field, even before the table is drawn") {
    Long doc;
    doc.wanted = 400;
    WidgetTree tree{doc};
    std::uint64_t version = 0;
    const auto draw = [&] { for (int i = 0; i < 3; ++i) { (void)tree.build_snapshot(400, 300, ++version); tree.clear_dirty(); } };
    draw();
    auto& ts = table_state(tree);
    CHECK(on_screen(ts, 400));
    CHECK(doc.picked.get() == std::vector<size_t>{400});
    CHECK_FALSE(doc.wanted.get());
    doc.filter = "row 7";
    draw();
    doc.wanted = 3;   // the filter hides it
    CHECK(tree.any_dirty());
    draw();
    CHECK(doc.filter.get().empty());
    CHECK(on_screen(ts, 3));
    doc.wanted = 9000;
    draw();
    CHECK(doc.picked.get() == std::vector<size_t>{3});
    CHECK_FALSE(doc.wanted.get());
}
