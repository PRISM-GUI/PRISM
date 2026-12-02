// A table's filter: the rows on screen are the rows matching its text, in sort order; selection,
// ranges and keys work on those rows only.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/table_ops.hpp>

#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::ui;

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
