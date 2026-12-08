// The find bar's state and logic (text/find_bar.hpp), with no widget.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/find_bar.hpp>

#include <string>

using namespace prism::text;

namespace {
FindBar bar_for(std::string query, std::string replacement = {}) {
    FindBar bar;
    bar.query.text = std::move(query);
    bar.replacement.text = std::move(replacement);
    return bar;
}
std::string repeat_lines(const std::string& line, std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) s += line + (i + 1 < n ? "\n" : "");
    return s;
}
} // namespace

TEST_CASE("refresh: current is the first match at or after from, wrapping") {
    Document doc{"a b a b a"};
    auto bar = bar_for("a");
    refresh(bar, doc, {0, 3});
    REQUIRE(bar.matches.size() == 3);
    CHECK(bar.current == 1);
    refresh(bar, doc, {0, 9});
    CHECK(bar.current == 0);
    bar.query.text = "zzz";
    refresh(bar, doc, {0, 0});
    CHECK(bar.matches.empty());
    CHECK_FALSE(bar.current.has_value());
}

TEST_CASE("refresh_keep keeps the index, clamps it, and empties with the document") {
    Document doc{"a a a"};
    auto bar = bar_for("a");
    refresh(bar, doc, {0, 0});
    bar.current = 2;
    refresh_keep(bar, doc);
    CHECK(bar.current == 2);
    doc.replace({{0, 3}, {0, 5}}, "");
    refresh_keep(bar, doc);
    CHECK(bar.current == 1);
    doc.replace({{0, 0}, {0, 3}}, "");
    refresh_keep(bar, doc);
    CHECK(bar.matches.empty());
    CHECK_FALSE(bar.current.has_value());
}

TEST_CASE("step wraps both ways, and does nothing without matches") {
    Document doc{"a a a"};
    auto bar = bar_for("a");
    step(bar, doc, +1);
    CHECK_FALSE(bar.current.has_value());
    refresh(bar, doc, {0, 0});
    step(bar, doc, -1);
    CHECK(bar.current == 2);
    step(bar, doc, +1);
    CHECK(bar.current == 0);
    step(bar, doc, +1);
    CHECK(bar.current == 1);
}

TEST_CASE("step past the end of a capped list continues instead of wrapping") {
    Document doc{repeat_lines("a", find_limit + 5)};
    auto bar = bar_for("a");
    refresh(bar, doc, {0, 0});
    REQUIRE(bar.matches.size() == find_limit);
    bar.current = find_limit - 1;
    step(bar, doc, +1);
    CHECK(bar.matches.size() == find_limit + 5);
    CHECK(bar.current == find_limit);
    CHECK(bar.matches[*bar.current].begin == Position{find_limit, 0});
}

TEST_CASE("count_label") {
    Document doc{"a a a"};
    auto bar = bar_for("a");
    CHECK(count_label(bar_for("")) == "");
    refresh(bar, doc, {0, 0});
    bar.current = 1;
    CHECK(count_label(bar) == "2 of 3");
    bar.query.text = "zzz";
    refresh(bar, doc, {0, 0});
    CHECK(count_label(bar) == "No results");
    Document big{repeat_lines("a", find_limit + 5)};
    bar.query.text = "a";
    refresh(bar, big, {0, 0});
    CHECK(count_label(bar) == "10000+");
}

TEST_CASE("replace_current replaces one match and moves to the next") {
    Document doc{"a a a"};
    auto bar = bar_for("a", "b");
    refresh(bar, doc, {0, 0});
    CHECK(replace_current(bar, doc));
    CHECK(doc.text({{0, 0}, {0, 5}}) == "b a a");
    CHECK(bar.matches.size() == 2);
    CHECK(bar.current == 0);
    CHECK(bar.matches[0].begin == Position{0, 2});
}

TEST_CASE("replace_every is one undo step and counts every match") {
    Document doc{"a a a"};
    auto bar = bar_for("a", "b");
    refresh(bar, doc, {0, 0});
    CHECK(replace_every(bar, doc) == 3);
    CHECK(doc.text({{0, 0}, {0, 5}}) == "b b b");
    CHECK(bar.matches.empty());
    doc.undo();
    CHECK(doc.text({{0, 0}, {0, 5}}) == "a a a");
}

TEST_CASE("replace_every replaces matches beyond the capped list") {
    Document doc{repeat_lines("a", find_limit + 5)};
    auto bar = bar_for("a", "b");
    refresh(bar, doc, {0, 0});
    CHECK(replace_every(bar, doc) == find_limit + 5);
}

TEST_CASE("both replaces refuse when fuzzy") {
    Document doc{"a a a"};
    auto bar = bar_for("a", "b");
    bar.options.fuzzy = true;
    refresh(bar, doc, {0, 0});
    CHECK_FALSE(replace_current(bar, doc));
    CHECK(replace_every(bar, doc) == 0);
    CHECK(doc.text({{0, 0}, {0, 5}}) == "a a a");
}

TEST_CASE("non-ASCII matches are byte ranges on character boundaries") {
    Document doc{"caf\xc3\xa9 \xc3\xa9"};
    auto bar = bar_for("\xc3\xa9");
    refresh(bar, doc, {0, 0});
    REQUIRE(bar.matches.size() == 2);
    CHECK(bar.matches[0] == Range{{0, 3}, {0, 5}});
    CHECK(bar.matches[1] == Range{{0, 6}, {0, 8}});
}

TEST_CASE("step past a capped list whose document changed does not divide by zero") {
    Document doc{repeat_lines("a", find_limit + 5)};
    auto bar = bar_for("a");
    refresh(bar, doc, {0, 0});
    bar.current = find_limit - 1;
    doc.replace({{0, 0}, doc.end()}, "zzz");
    step(bar, doc, 1);
    CHECK(bar.matches.empty());
    CHECK_FALSE(bar.current.has_value());
}

TEST_CASE("step keeps current inside a list that got shorter") {
    Document doc{repeat_lines("a", find_limit + 5)};
    auto bar = bar_for("a");
    refresh(bar, doc, {0, 0});
    bar.current = find_limit - 1;
    doc.replace({{0, 0}, doc.end()}, "a\na");
    step(bar, doc, 1);
    REQUIRE(bar.matches.size() == 2);
    CHECK(bar.current.value() < 2);
}

TEST_CASE("step_from steps from the selection when the current match is not it") {
    Document doc{"ab\nab\nab\nab"};
    auto bar = bar_for("ab");
    refresh(bar, doc, {0, 0});
    REQUIRE(bar.current == 0);
    step_from(bar, doc, Range{{2, 1}, {2, 1}}, +1);
    CHECK(bar.current == 3);
    step_from(bar, doc, Range{{2, 1}, {2, 1}}, -1);
    CHECK(bar.current == 2);
    step_from(bar, doc, Range{{3, 2}, {3, 2}}, +1);   // after the last: wraps
    CHECK(bar.current == 0);
    step_from(bar, doc, bar.matches[1], +1);   // on the current match, or any: the next one
    CHECK(bar.current == 2);
}

TEST_CASE("step_from on a capped list, with the selection past its end, finds the rest") {
    Document doc{repeat_lines("a", find_limit + 5)};
    auto bar = bar_for("a");
    refresh(bar, doc, {0, 0});
    step_from(bar, doc, Range{{find_limit + 1, 0}, {find_limit + 1, 0}}, +1);
    REQUIRE(bar.matches.size() == find_limit + 5);
    CHECK(bar.current == find_limit + 1);
}

TEST_CASE("exactly find_limit matches are all there is: no plus") {
    FindBar bar = bar_for("a");
    Document exact{repeat_lines("a", find_limit)};
    refresh(bar, exact, {0, 0});
    CHECK(bar.matches.size() == find_limit);
    CHECK(count_label(bar) == "1 of 10000");
    Document more{repeat_lines("a", find_limit + 1)};
    refresh(bar, more, {0, 0});
    CHECK(bar.matches.size() == find_limit);
    CHECK(count_label(bar) == "10000+");
}
