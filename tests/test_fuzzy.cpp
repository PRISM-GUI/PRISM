// The fuzzy matcher: the best alignment of the typed letters in a label, with where they landed.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/fuzzy.hpp>

#include <string>

using namespace prism::text;

TEST_CASE("fuzzy_score: every typed character in order, ignoring case") {
    CHECK(fuzzy_score("gw", "get_widget"));
    CHECK(fuzzy_score("GW", "get_widget"));
    CHECK_FALSE(fuzzy_score("dw", "get_widget"));
    CHECK_FALSE(fuzzy_score("x", "get_widget"));
    CHECK(fuzzy_score("", "anything") == 0);
}

TEST_CASE("fuzzy_score: a prefix beats a word start, which beats the middle of a word") {
    CHECK(*fuzzy_score("wid", "widget") > *fuzzy_score("wid", "get_widget"));
    CHECK(*fuzzy_score("wid", "get_widget") > *fuzzy_score("wid", "rewide"));
    CHECK(*fuzzy_score("gw", "getWidget") > *fuzzy_score("gw", "glow"));
    CHECK(*fuzzy_score("Get", "Get") > *fuzzy_score("Get", "get"));
}

TEST_CASE("fuzzy_score: a run at the start beats the same letters spread over words") {
    CHECK(*fuzzy_score("st", "std") > *fuzzy_score("st", "size_t"));
}

TEST_CASE("fuzzy_match finds the best alignment, not the first") {
    CHECK(fuzzy_match("ab", "xa_ab")->positions == std::vector<std::size_t>{3, 4});
}

TEST_CASE("fuzzy_match positions are byte offsets") {
    CHECK(fuzzy_match("gw", "get_widget")->positions == std::vector<std::size_t>{0, 4});
    CHECK(fuzzy_match("w", "\xC3\xA9_w")->positions == std::vector<std::size_t>{3});
}

TEST_CASE("fuzzy_match: a run at a word start beats scattered letters") {
    CHECK(*fuzzy_score("wid", "my_widget") > *fuzzy_score("wid", "w_i_d"));
}

TEST_CASE("fuzzy_match: a path's file name beats its folders") {
    CHECK(*fuzzy_score("view", "src/text/view.cpp") > *fuzzy_score("view", "src/vi/e/w.cpp"));
}

TEST_CASE("fuzzy_match: no match and empty") {
    CHECK_FALSE(fuzzy_match("dw", "get_widget"));
    CHECK(fuzzy_match("", "x")->score == 0);
    CHECK(fuzzy_match("", "x")->positions.empty());
}

TEST_CASE("fuzzy_match: separators start words") {
    CHECK(is_word_start("a/b", 2));
    CHECK(is_word_start("a-b", 2));
    CHECK(is_word_start("a.b", 2));
    CHECK(is_word_start("a b", 2));
    CHECK_FALSE(is_word_start("ab", 1));
}

TEST_CASE("fuzzy_match: a label past the DP limit still matches, greedily") {
    const std::string long_label = std::string(2000, 'x') + "ab";
    CHECK(fuzzy_match("ab", long_label)->positions == std::vector<std::size_t>{2000, 2001});
}
