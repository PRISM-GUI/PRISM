// A table's filter: the rows on screen are the rows matching its text, in sort order; selection,
// ranges and keys work on those rows only.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/table_ops.hpp>
#include <prism/app/table_input.hpp>
#include <prism/app/widget_tree.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::ui;
using namespace prism::input;
using prism::app::handle_table_input;
using prism::app::WidgetTree;

namespace {
struct Names {
    std::vector<std::string> name = {"alpha", "beta", "gamma", "delta", "bravo"};
    std::vector<std::string> size = {"1", "2", "3", "4", "5"};
    size_t column_count() const { return 2; }
    size_t row_count() const { return name.size(); }
    std::string_view header(size_t c) const { return c == 0 ? "Name" : "Size"; }
    std::string cell_text(size_t r, size_t c) const { return c == 0 ? name[r] : size[r]; }
};

TableState state_of(Names& data) {
    TableState ts;
    ts.source = wrap_column_storage(data);
    ts.column_count = data.column_count();
    return ts;
}

// A table with the filter box, 300 x 200, rows of 24 px: the box at y 0-24, the header at 24-48.
TableState boxed(Names& data) {
    auto ts = state_of(data);
    ts.filter_shown = true;
    ts.row_height = Height{24.f};
    ts.viewport_w = Width{300.f};
    ts.viewport_h = Height{152.f};
    refresh_order(ts);
    return ts;
}

void click(TableState& ts, float x, float y) {
    handle_table_input(ts, MouseButton{Point{X{x}, Y{y}}, buttons::left, true});
    handle_table_input(ts, MouseButton{Point{X{x}, Y{y}}, buttons::left, false});
}

void type(TableState& ts, std::string text) { handle_table_input(ts, TextInput{std::move(text)}); }
void press(TableState& ts, int32_t key, uint16_t m = 0) { handle_table_input(ts, KeyPress{key, m}); }

std::vector<size_t> shown(TableState& ts) {
    refresh_order(ts);
    std::vector<size_t> rows;
    for (size_t pos = 0; pos < view_count(ts); ++pos) rows.push_back(source_row(ts, pos));
    return rows;
}
} // namespace

TEST_CASE("without a filter every row is shown and no order is built") {
    Names data;
    auto ts = state_of(data);
    CHECK(shown(ts) == std::vector<size_t>{0, 1, 2, 3, 4});
    CHECK(ts.order.empty());
}

TEST_CASE("a filter shows the matching rows only") {
    Names data;
    auto ts = state_of(data);
    filter_field(ts).set("B");
    CHECK(shown(ts) == std::vector<size_t>{1, 4});
    CHECK(view_position(ts, 0) == hidden_row);
    CHECK(view_position(ts, 4) == 1);
}

TEST_CASE("the matching rows keep the sort order") {
    Names data;
    auto ts = state_of(data);
    ts.sort.set(SortSpec{0, true});
    filter_field(ts).set("b");
    CHECK(shown(ts) == std::vector<size_t>{4, 1});   // bravo, beta
}

TEST_CASE("clearing the filter shows every row again, still sorted") {
    Names data;
    auto ts = state_of(data);
    ts.sort.set(SortSpec{0, false});
    filter_field(ts).set("b");
    CHECK(shown(ts) == std::vector<size_t>{1, 4});
    filter_field(ts).set("");
    CHECK(shown(ts) == std::vector<size_t>{0, 1, 4, 3, 2});   // alpha beta bravo delta gamma
}

TEST_CASE("a hidden column does not make a row match") {
    Names data;
    auto ts = state_of(data);
    ts.own_columns.set({0});
    filter_field(ts).set("5");
    CHECK(shown(ts).empty());
}

TEST_CASE("a filter matching nothing shows no rows and no current row") {
    Names data;
    auto ts = state_of(data);
    select_single(ts, 2);
    filter_field(ts).set("zzz");
    CHECK(shown(ts).empty());
    CHECK(!ts.selected_row.get());
}

TEST_CASE("a hidden current row moves to the first row shown; the selection keeps it") {
    Names data;
    auto ts = state_of(data);
    select_single(ts, 0);   // alpha
    filter_field(ts).set("b");
    refresh_order(ts);
    CHECK(ts.selected_row.get() == std::optional<size_t>{1});
    CHECK(std::ranges::binary_search(selected_rows(ts), size_t{0}));
}

TEST_CASE("changed data is filtered again") {
    Names data;
    auto ts = state_of(data);
    filter_field(ts).set("b");
    CHECK(shown(ts) == std::vector<size_t>{1, 4});
    data.name[0] = "bob";
    ts.order_stale = true;
    CHECK(shown(ts) == std::vector<size_t>{0, 1, 4});
}

TEST_CASE("rows removed while filtered leave no row past the end") {
    Names data;
    auto ts = state_of(data);
    filter_field(ts).set("a");
    CHECK(shown(ts) == std::vector<size_t>{0, 1, 2, 3, 4});
    data.name.resize(2);
    data.size.resize(2);
    ts.order_stale = true;
    CHECK(shown(ts) == std::vector<size_t>{0, 1});
}

TEST_CASE("a range takes the rows shown only") {
    Names data;
    auto ts = state_of(data);
    filter_field(ts).set("b");
    refresh_order(ts);
    select_single(ts, source_row(ts, 0));
    select_range_to(ts, 1);
    CHECK(selected_rows(ts) == std::vector<size_t>{1, 4});
}

TEST_CASE("a hidden anchor moves with the current row to the first row shown") {
    Names data;
    auto ts = state_of(data);
    select_single(ts, 0);   // anchor on alpha
    filter_field(ts).set("b");
    refresh_order(ts);
    select_range_to(ts, 1);
    CHECK(selected_rows(ts) == std::vector<size_t>{1, 4});   // beta (the current row) to bravo
}

TEST_CASE("a range from an anchor still hidden starts at the row clicked") {
    Names data;
    auto ts = state_of(data);
    filter_field(ts).set("b");
    refresh_order(ts);
    ts.anchor_row = 0;   // alpha, filtered out
    select_range_to(ts, 1);
    CHECK(selected_rows(ts) == std::vector<size_t>{4});
}

TEST_CASE("select all takes the rows shown") {
    Names data;
    auto ts = state_of(data);
    filter_field(ts).set("b");
    refresh_order(ts);
    select_all(ts);
    CHECK(selected_rows(ts) == std::vector<size_t>{1, 4});
}

TEST_CASE("a click on the box lets the user type the filter") {
    Names data;
    auto ts = boxed(data);
    click(ts, 50, 10);
    REQUIRE(ts.filter_edit);
    type(ts, "b");
    CHECK(filter_text(ts) == "b");
    CHECK(shown(ts) == std::vector<size_t>{1, 4});
}

TEST_CASE("Escape clears the filter, a second Escape leaves the box") {
    Names data;
    auto ts = boxed(data);
    click(ts, 50, 10);
    type(ts, "b");
    press(ts, keys::escape);
    CHECK(filter_text(ts).empty());
    CHECK(ts.filter_edit);
    press(ts, keys::escape);
    CHECK(!ts.filter_edit);
}

TEST_CASE("Down leaves the box for the first row shown") {
    Names data;
    auto ts = boxed(data);
    click(ts, 50, 10);
    type(ts, "b");
    refresh_order(ts);
    press(ts, keys::down);
    CHECK(!ts.filter_edit);
    CHECK(ts.selected_row.get() == std::optional<size_t>{1});
}

TEST_CASE("Enter in a box matching nothing only leaves the box") {
    Names data;
    auto ts = boxed(data);
    click(ts, 50, 10);
    type(ts, "zzz");
    refresh_order(ts);
    press(ts, keys::enter);
    CHECK(!ts.filter_edit);
    CHECK(!ts.selected_row.get());
}

TEST_CASE("Ctrl+F goes to the box; without a box it does nothing") {
    Names data;
    auto ts = boxed(data);
    press(ts, keys::f, mods::ctrl);
    CHECK(ts.filter_edit);

    auto plain = state_of(data);
    plain.row_height = Height{24.f};
    press(plain, keys::f, mods::ctrl);
    CHECK(!plain.filter_edit);
}

TEST_CASE("the clear button empties the filter") {
    Names data;
    auto ts = boxed(data);
    filter_field(ts).set("b");
    click(ts, 300 - 10, 10);
    CHECK(filter_text(ts).empty());
}

TEST_CASE("with the box, the header and the rows sit one row lower") {
    Names data;
    auto ts = boxed(data);
    click(ts, 20, 24 + 10);   // the header: sorts
    CHECK(ts.sort.get());
    refresh_order(ts);
    click(ts, 20, 48 + 10);   // the first row
    CHECK(ts.selected_row.get() == std::optional<size_t>{source_row(ts, 0)});
}

TEST_CASE("editing a cell ends typing in the box") {
    Names data;
    auto ts = boxed(data);
    ts.source.set_cell = [](size_t, size_t, std::string_view) { return true; };
    click(ts, 50, 10);
    handle_table_input(ts, MouseButton{Point{X{20}, Y{58}}, buttons::left, true, 0, 2});
    CHECK(ts.editing);
    CHECK(!ts.filter_edit);
}

namespace {
struct Boxed {
    Names data;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).filter(); }
};
struct Owned {
    Names data;
    Field<std::string> text;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).filter(text); }
};
struct Plain {
    Names data;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data); }
};

WidgetNode* find_table(WidgetNode& node) {
    if (node.layout_kind == LayoutKind::Table) return &node;
    for (auto& c : node.children)
        if (auto* t = find_table(c)) return t;
    return nullptr;
}
TableState& table_of(WidgetTree& tree) {
    auto* n = find_table(tree.root());
    REQUIRE(n);
    return **std::any_cast<std::shared_ptr<TableState>>(&n->edit_state);
}
size_t rows_drawn(WidgetTree& tree) { return find_table(tree.root())->children.size(); }
} // namespace

TEST_CASE("filter() shows the box; a table without it has none") {
    Boxed boxed;
    WidgetTree tree{boxed};
    (void)tree.build_snapshot(400, 300, 1);
    CHECK(table_of(tree).filter_shown);

    Plain plain;
    WidgetTree other{plain};
    (void)other.build_snapshot(400, 300, 1);
    CHECK(!table_of(other).filter_shown);
}

TEST_CASE("filter(text): the app's field holds the text, and setting it narrows the rows") {
    Owned doc;
    WidgetTree tree{doc};
    (void)tree.build_snapshot(400, 300, 1);
    CHECK(rows_drawn(tree) == 5);
    doc.text.set("b");
    (void)tree.build_snapshot(400, 300, 1);
    CHECK(rows_drawn(tree) == 2);
    CHECK(filter_text(table_of(tree)) == "b");
}

TEST_CASE("narrowing a scrolled table brings the scroll back into range") {
    Owned doc;
    for (int i = 0; i < 200; ++i) {
        doc.data.name.push_back("row" + std::to_string(i));
        doc.data.size.push_back("0");
    }
    WidgetTree tree{doc};
    (void)tree.build_snapshot(400, 300, 1);
    auto& ts = table_of(tree);
    ts.scroll_y = DY{3000.f};
    doc.text.set("b");
    (void)tree.build_snapshot(400, 300, 1);
    CHECK(ts.scroll_y.raw() == 0.f);   // two rows fit: nothing to scroll
}

namespace {
struct Idents {
    std::vector<std::string> name = {"get_widget", "glow", "button"};
    size_t column_count() const { return 1; }
    size_t row_count() const { return name.size(); }
    std::string_view header(size_t) const { return "Name"; }
    std::string cell_text(size_t r, size_t) const { return name[r]; }
};
TableState idents_state(Idents& data) {
    TableState ts;
    ts.source = wrap_column_storage(data);
    ts.column_count = data.column_count();
    ts.filter_shown = true;
    ts.row_height = Height{24.f};
    ts.viewport_w = Width{300.f};
    ts.viewport_h = Height{152.f};
    refresh_order(ts);
    return ts;
}
} // namespace

TEST_CASE("a fuzzy filter keeps the rows holding the letters in order") {
    Idents data;
    auto ts = idents_state(data);
    filter_field(ts).set("gw");
    CHECK(shown(ts).empty());
    ts.filter_fuzzy.set(true);
    CHECK(shown(ts) == std::vector<size_t>{0, 1});
}

TEST_CASE("every word of a fuzzy filter must match") {
    Idents data;
    auto ts = idents_state(data);
    ts.filter_fuzzy.set(true);
    filter_field(ts).set("gw btn");
    CHECK(shown(ts).empty());
    filter_field(ts).set("gw wdgt");
    CHECK(shown(ts) == std::vector<size_t>{0});
}

TEST_CASE("Alt+Z in the box flips the fuzzy filter") {
    Idents data;
    auto ts = idents_state(data);
    click(ts, 50, 10);
    type(ts, "gw");
    CHECK(shown(ts).empty());
    press(ts, keys::z, mods::alt);
    CHECK(ts.filter_fuzzy.get());
    CHECK(shown(ts) == std::vector<size_t>{0, 1});
    press(ts, keys::z, mods::alt);
    CHECK_FALSE(ts.filter_fuzzy.get());
    CHECK(shown(ts).empty());
}

TEST_CASE("a click on the Fuzzy button flips the fuzzy filter and keeps the box's text") {
    Idents data;
    auto ts = idents_state(data);
    filter_field(ts).set("gw");
    click(ts, 300 - 24 - 12, 10);
    CHECK(ts.filter_fuzzy.get());
    CHECK(filter_text(ts) == "gw");
    CHECK(shown(ts) == std::vector<size_t>{0, 1});
}

TEST_CASE("the Fuzzy button is drawn, filled with the accent while fuzzy is on") {
    Idents data;
    auto ts = idents_state(data);
    const auto painted = [&] {
        DrawList dl;
        app::paint_filter_box(dl, ts, Theme{});
        return dl;
    };
    const auto has_accent = [](const DrawList& dl) {
        return std::ranges::any_of(dl.commands, [](const auto& c) {
            auto* f = std::get_if<render::FilledRect>(&c);
            auto* r = std::get_if<render::RoundedRect>(&c);
            return (f && f->color == Theme{}.accent) || (r && r->color == Theme{}.accent);
        });
    };
    const auto has_label = [](const DrawList& dl) {
        return std::ranges::any_of(dl.commands, [](const auto& c) {
            auto* t = std::get_if<TextCmd>(&c);
            return t && t->text == "Fuzzy";
        });
    };
    CHECK_FALSE(has_label(painted()));   // nothing to match yet
    filter_field(ts).set("gw");
    CHECK(has_label(painted()));
    CHECK_FALSE(has_accent(painted()));
    ts.filter_fuzzy.set(true);
    CHECK(has_accent(painted()));
}

TEST_CASE("a table too narrow for the Fuzzy button draws none, and a click there lands in the box") {
    Idents data;
    auto ts = idents_state(data);
    ts.viewport_w = Width{60.f};
    filter_field(ts).set("g");
    DrawList dl;
    app::paint_filter_box(dl, ts, Theme{});
    CHECK(std::ranges::none_of(dl.commands, [](const auto& c) {
        auto* t = std::get_if<TextCmd>(&c);
        return t && t->text == "Fuzzy";
    }));
    click(ts, 20, 10);
    CHECK_FALSE(ts.filter_fuzzy.get());
    CHECK(ts.filter_edit.has_value());
}

TEST_CASE("the Fuzzy button is as wide as its label") {
    struct Wide final : TextMeasurer {
        float width(std::string_view utf8, float size, FontStyle) const override { return size * static_cast<float>(utf8.size()); }
    } wide;
    CHECK(fuzzy_button_width(nullptr) == filter_fuzzy_button_w);
    CHECK(fuzzy_button_width(&wide) > fuzzy_button_width(nullptr));
    Idents data;
    auto ts = idents_state(data);
    ts.fuzzy_button_w = Width{fuzzy_button_width(&wide)};
    filter_field(ts).set("gw");
    click(ts, 300 - 24 - 70, 10);
    CHECK(ts.filter_fuzzy.get());
}

namespace {
struct FuzzyBoxed {
    Idents data;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).filter(true); }
};
struct FuzzyOwned {
    Idents data;
    Field<std::string> text;
    Field<bool> fuzzy;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).filter(text).fuzzy(fuzzy); }
};
} // namespace

TEST_CASE("filter(true) starts with the fuzzy filter on") {
    FuzzyBoxed m;
    WidgetTree tree{m};
    (void)tree.build_snapshot(400, 300, 1);
    CHECK(table_of(tree).filter_fuzzy.get());
}

TEST_CASE("the app's fuzzy field drives the filter") {
    FuzzyOwned m;
    WidgetTree tree{m};
    (void)tree.build_snapshot(400, 300, 1);
    auto& ts = table_of(tree);
    m.text.set("gw");
    CHECK(shown(ts).empty());
    m.fuzzy.set(true);
    CHECK(shown(ts) == std::vector<size_t>{0, 1});
}

TEST_CASE("a table narrowed after its first frame stops drawing the Fuzzy button") {
    FuzzyBoxed m;
    WidgetTree tree{m};
    const auto draws_fuzzy = [](const render::SceneSnapshot& s) {
        for (auto& dl : s.draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == "Fuzzy") return true;
        return false;
    };
    CHECK_FALSE(draws_fuzzy(*tree.build_snapshot(400, 300, 1)));   // no text yet
    filter_field(table_of(tree)).set("gw");
    CHECK(draws_fuzzy(*tree.build_snapshot(400, 300, 2)));
    CHECK_FALSE(draws_fuzzy(*tree.build_snapshot(60, 300, 3)));
}

namespace {
// A source whose calls are slow: it hands a slice of a column over, and counts what is asked of it.
struct SlowNames : Names {
    mutable int cells = 0, columns = 0;
    std::string cell_text(size_t r, size_t c) const { ++cells; return Names::cell_text(r, c); }
    std::vector<std::string> column_texts(size_t c, size_t first, size_t count) const {
        ++columns;
        const auto from = (c == 0 ? name : size).begin() + static_cast<std::ptrdiff_t>(first);
        return {from, from + static_cast<std::ptrdiff_t>(count)};
    }
    bool set_cell(size_t r, size_t c, std::string_view t) { (c == 0 ? name : size)[r] = t; return true; }
};
}

TEST_CASE("typing in the filter reads a slow source once, column by column") {
    SlowNames data;
    TableState ts;
    ts.source = wrap_column_storage(data);
    for (const char* typed : {"a", "al", "alp"}) {
        ts.filter.set(typed);
        refresh_order(ts);
    }
    CHECK(shown(ts) == std::vector<size_t>{0});
    CHECK(data.cells == 0);
    CHECK(data.columns == 2);
    ts.sort.set(SortSpec{.column = 1, .descending = true});
    ts.filter.set("a");
    CHECK(shown(ts) == std::vector<size_t>{4, 3, 2, 1, 0});   // sorted from the same texts
    CHECK(data.columns == 2);
}

TEST_CASE("what the filter kept of a slow source goes when the data does") {
    SlowNames data;
    TableState ts;
    ts.source = wrap_column_storage(data);
    ts.filter.set("alpha");
    CHECK(shown(ts) == std::vector<size_t>{0});
    data.name = {"x", "alpha two", "alphabet"};
    data.size = {"1", "2", "3"};
    CHECK(shown(ts) == std::vector<size_t>{1, 2});   // fewer rows: seen without being told
    data.name[0] = "alpha again";
    ts.order_stale = true;                            // told
    CHECK(shown(ts) == std::vector<size_t>{0, 1, 2});
    REQUIRE(write_cell(ts, 2, 0, "omega"));           // edited in the table
    ts.filter.set("omega");
    CHECK(shown(ts) == std::vector<size_t>{2});
    ts.filter.set("");
    CHECK(shown(ts).size() == 3);
    CHECK(ts.kept_texts.empty());
}

namespace {
struct SlowPage {
    SlowNames data;
    Field<int> generation{0};
    Field<std::string> text{};
    Field<std::vector<size_t>> selection{};
    Field<std::optional<SortSpec>> sort{SortSpec{.column = 0}};
    void view(WidgetTree::ViewBuilder& vb) { vb.table(data).depends_on(generation).filter(text).selection(selection).sort(sort); }
};
}

TEST_CASE("typing in the filter, selecting a row and sorting again do not read a slow source again") {
    SlowPage page;
    WidgetTree tree(page);
    std::uint64_t frame = 1;
    const auto draw = [&] { for (int i = 0; i < 2; ++i) (void)tree.build_snapshot(400, 300, frame++); };
    draw();
    const int at_first = page.data.columns;
    page.selection.set({1});
    draw();
    CHECK(page.data.columns == at_first);   // a click on a row of a sorted table
    for (const char* typed : {"a", "al", "alp"}) { page.text.set(typed); draw(); }
    page.sort.set(SortSpec{.column = 1, .descending = true});
    draw();
    CHECK(page.data.columns == at_first + 2);   // each column once
    page.data.name[1] = "alpine";
    page.generation.set(1);
    draw();
    CHECK(page.data.columns == at_first + 4);   // the data changed: read again
}

TEST_CASE("hiding a column while filtering drops the rows that matched in it only") {
    Names data;
    auto ts = state_of(data);
    ts.filter.set("3");
    CHECK(shown(ts) == std::vector<size_t>{2});
    ts.own_columns.set({0});
    CHECK(shown(ts).empty());
    ts.own_columns.set({});
    CHECK(shown(ts) == std::vector<size_t>{2});
}

TEST_CASE("only what moves the rows makes a click on the frame before stale: the filter does, a selection does not") {
    SlowPage page;
    page.sort.set(std::nullopt);
    WidgetTree tree(page);
    for (std::uint64_t f = 1; f < 3; ++f) (void)tree.build_snapshot(400, 300, f);
    WidgetNode* table = nullptr;
    for (auto& c : tree.root().children)
        if (c.layout_kind == LayoutKind::Table) table = &c;
    if (!table) table = &tree.root();
    auto& ts = **std::any_cast<std::shared_ptr<TableState>>(&table->edit_state);
    page.sort.set(SortSpec{.column = 0});
    for (std::uint64_t f = 3; f < 5; ++f) (void)tree.build_snapshot(400, 300, f);
    const auto sorted_at = ts.shifted_at;
    page.selection.set({1});
    CHECK(ts.shifted_at == sorted_at);
    page.sort.set(std::nullopt);
    for (std::uint64_t f = 5; f < 9; ++f) (void)tree.build_snapshot(400, 300, f);
    const auto before = ts.shifted_at;
    page.text.set("a");
    CHECK(ts.shifted_at > before);
}

namespace {
// Rows another thread adds: each count says more than the one before.
struct GrowingNames : SlowNames {
    mutable size_t said = 3;
    size_t row_count() const { return said++; }
    std::string cell_text(size_t r, size_t) const { return "a" + std::to_string(r); }
    std::vector<std::string> column_texts(size_t c, size_t first, size_t count) const {
        std::vector<std::string> out;
        for (size_t r = first; r < first + count; ++r) out.push_back(cell_text(r, c));
        return out;
    }
};
}

TEST_CASE("a table whose rows grow while it is filtered and sorted keeps to one count at a time") {
    GrowingNames data;
    TableState ts;
    ts.source = wrap_column_storage(data);
    const auto agree = [&] {
        for (const size_t r : ts.order) REQUIRE(r < ts.rank.size());
        for (const auto& texts : ts.kept_texts)
            if (!texts.empty()) CHECK(texts.size() == ts.rank.size());
    };
    ts.filter.set("a");
    for (int i = 0; i < 5; ++i) { refresh_order(ts); agree(); CHECK(ts.order.size() == ts.rank.size()); }
    ts.sort.set(SortSpec{.column = 0});
    for (int i = 0; i < 5; ++i) { refresh_order(ts); agree(); }
    ts.filter.set("");
    for (int i = 0; i < 5; ++i) { refresh_order(ts); agree(); }
}

namespace {
// 2000 rows, "row 0" on, read a slice at a time: read_time is 0.
struct LongNames : SlowNames {
    LongNames() {
        name.clear();
        size.clear();
        for (int i = 0; i < 2000; ++i) {
            name.push_back("row " + std::to_string(i));
            size.push_back(std::to_string(i % 7));
        }
    }
};
TableState read_by_slices(LongNames& data) {
    TableState ts;
    ts.source = wrap_column_storage(data);
    ts.read_time = std::chrono::nanoseconds{0};
    return ts;
}
size_t refreshes_until_read(TableState& ts) {
    size_t n = 1;
    for (refresh_order(ts); ts.reading; refresh_order(ts)) ++n;
    return n;
}
}

TEST_CASE("a slow source is searched a slice at a time, the rows found so far shown") {
    LongNames data;
    auto ts = read_by_slices(data);
    ts.selected_row.set(1999);
    ts.filter.set("row");
    refresh_order(ts);
    CHECK(ts.reading);
    CHECK(ts.order.size() == table_detail::rows_a_slice);
    CHECK(ts.selected_row.get() == 1999u);   // not read yet: not said to be hidden
    CHECK(refreshes_until_read(ts) == 3);
    CHECK(ts.order.size() == 2000);
    CHECK(data.columns == 8);
    ts.filter.set("row 199");
    CHECK(refreshes_until_read(ts) == 1);    // from what is kept
    CHECK(shown(ts).size() == 12);   // 199, 1199, 1990 to 1999
}

TEST_CASE("typing on while a slow source is read goes on from what was read") {
    LongNames data;
    auto ts = read_by_slices(data);
    ts.filter.set("ro");
    refresh_order(ts);
    ts.filter.set("row");
    CHECK(refreshes_until_read(ts) == 3);
    CHECK(ts.order.size() == 2000);
    CHECK(data.columns == 8);
}

TEST_CASE("the rows of a slow source are in sort order at every slice") {
    LongNames data;
    auto ts = read_by_slices(data);
    ts.sort.set(SortSpec{.column = 1, .descending = true});
    ts.filter.set("9");
    TableState whole = read_by_slices(data);
    whole.sort.set(ts.sort.get());
    whole.filter.set("9");
    refresh_order(whole, true);
    CHECK_FALSE(whole.reading);
    do {
        refresh_order(ts);
        const auto less = table_detail::row_less(ts.keys, true);
        CHECK(std::ranges::is_sorted(ts.order, less));
    } while (ts.reading);
    CHECK(ts.order == whole.order);
}

TEST_CASE("a slow source told to have changed keeps the rows shown until it is read again") {
    LongNames data;
    auto ts = read_by_slices(data);
    ts.filter.set("row");
    refreshes_until_read(ts);
    data.name[0] = "gone";
    ts.order_stale = true;
    refresh_order(ts);
    CHECK(ts.reading);
    CHECK(ts.order.size() == 2000);
    CHECK(refreshes_until_read(ts) == 3);
    CHECK(ts.order.size() == 1999);
    ts.order_stale = true;
    refresh_order(ts);
    ts.order_stale = true;   // again, before it was read: to the end at once
    refresh_order(ts);
    CHECK_FALSE(ts.reading);
}

TEST_CASE("a cell edited while a slow source is read") {
    LongNames data;
    auto ts = read_by_slices(data);
    ts.filter.set("row");
    refresh_order(ts);
    REQUIRE(write_cell(ts, 0, 0, "edited"));
    refreshes_until_read(ts);
    CHECK(ts.order.size() == 1999);
    CHECK(ts.order.front() == 1);
}

TEST_CASE("Enter in the filter box waits for the whole of a slow source") {
    LongNames data;
    auto ts = read_by_slices(data);
    ts.filter_shown = true;
    ts.row_height = Height{24.f};
    ts.filter.set("row 1999");
    ts.filter_edit = TextEdit{"row 1999"};
    handle_table_input(ts, KeyPress{keys::enter, 0});
    CHECK(ts.selected_row.get() == 1999u);
}

TEST_CASE("a table asks for the next frame until its slow source is read") {
    struct Page {
        LongNames data;
        Field<std::string> text{};
        void view(WidgetTree::ViewBuilder& vb) { vb.table(data).filter(text); }
    } page;
    WidgetTree tree(page);
    (void)tree.build_snapshot(400, 300, 1);
    auto& ts = table_of(tree);
    ts.read_time = std::chrono::nanoseconds{0};
    tree.clear_dirty();
    CHECK_FALSE(tree.next_wake());
    page.text.set("row");
    std::uint64_t frame = 2;
    (void)tree.build_snapshot(400, 300, frame++);
    tree.clear_dirty();
    while (tree.next_wake() && frame < 20) {
        tree.tick(tree.now());
        CHECK(tree.any_dirty());
        (void)tree.build_snapshot(400, 300, frame++);
        tree.clear_dirty();
    }
    CHECK(view_count(ts) == 2000);
    CHECK(frame < 10);
}

TEST_CASE("a click in the filter's text puts the caret there; a double click selects the word") {
    Names data;
    auto ts = boxed(data);
    ts.filter.set("alpha one");
    const auto at = [&](std::string_view before) { return 4.f + line_editor_pad + text_width(nullptr, before, table_font); };
    click(ts, at("al"), 12.f);
    REQUIRE(ts.filter_edit);
    CHECK(*ts.filter_edit == TextEdit{"alpha one", 2, 2});
    handle_table_input(ts, MouseButton{Point{X{at("alp")}, Y{12.f}}, buttons::left, true, 0, 2});
    CHECK(*ts.filter_edit == TextEdit{"alpha one", 5, 0});
}

namespace {
// Sorts its second column by number, which its texts would not.
struct Ranked : Names {
    mutable int asked = 0;
    std::vector<size_t> answer{2, 0, 1, 4, 3};
    std::optional<std::vector<size_t>> sorted_rows(size_t c, bool descending) const {
        ++asked;
        if (c == 0) return std::nullopt;
        auto rows = answer;
        if (descending) std::ranges::reverse(rows);
        return rows;
    }
};
}

TEST_CASE("a source gives its own order of rows; the table sorts when it has none or gives a wrong one") {
    Ranked data;
    auto ts = state_of(data);
    ts.source = wrap_column_storage(data);
    ts.sort.set(SortSpec{1, false});
    refresh_order(ts);
    CHECK(ts.order == std::vector<size_t>{2, 0, 1, 4, 3});
    refresh_order(ts);
    CHECK(data.asked == 1);
    ts.sort.set(SortSpec{1, true});
    refresh_order(ts);
    CHECK(ts.order == std::vector<size_t>{3, 4, 1, 0, 2});
    ts.sort.set(SortSpec{0, false});
    refresh_order(ts);
    CHECK(ts.order == sort_order(ts.source, SortSpec{0, false}));
    for (const std::vector<size_t>& wrong : {std::vector<size_t>{0, 1}, {0, 0, 1, 2, 3}, {0, 1, 2, 3, 5}}) {
        data.answer = wrong;
        ts.order_stale = true;
        ts.sort.set(SortSpec{1, false});
        refresh_order(ts);
        CHECK(ts.order == sort_order(ts.source, SortSpec{1, false}));
    }
}
