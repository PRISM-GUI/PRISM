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
    CHECK(is_word_start("\xE2\x80\x9Chello", 3));   // after a curly quote
    CHECK_FALSE(is_word_start("caf\xC3\xA9x", 4));   // not inside a character
    CHECK_FALSE(is_word_start("caf\xC3\xA9x", 5));   // after an accented letter
    CHECK(is_word_start("a-b", 2));
    CHECK(is_word_start("a.b", 2));
    CHECK(is_word_start("a b", 2));
    CHECK_FALSE(is_word_start("ab", 1));
}

TEST_CASE("fuzzy_match: a label past the DP limit still matches, greedily") {
    const std::string long_label = std::string(2000, 'x') + "ab";
    CHECK(fuzzy_match("ab", long_label)->positions == std::vector<std::size_t>{2000, 2001});
}

TEST_CASE("fuzzy_match: past the DP limit the greedy alignment is the one taken") {
    const std::string pad(1100, 'x');
    const std::string short_label = "axb ab";
    CHECK(fuzzy_match("ab", short_label)->positions == std::vector<std::size_t>{4, 5});   // the DP prefers the run at a word start
    const std::string long_label = "axb" + pad + " ab";
    CHECK(fuzzy_match("ab", long_label)->positions == std::vector<std::size_t>{0, 2});    // greedy: the first a, the first b after it
}

TEST_CASE("fuzzy_match: greedy matches whole letters, whatever lead byte another letter shares") {
    const std::string label = "\xC3\xA0" + std::string(1100, 'x') + "\xC3\xA9";   // à, then é, past the DP limit
    const auto m = fuzzy_match("\xC3\xA9", label);
    REQUIRE(m);
    CHECK(m->positions == std::vector<std::size_t>{1102, 1103});
    CHECK(fuzzy_score("\xC3\xA9", label));
}

TEST_CASE("fuzzy_match: a multi-byte letter matches as a whole, in a run") {
    CHECK(fuzzy_match("é", "é_w")->positions == std::vector<std::size_t>{0, 1});
    CHECK(fuzzy_match("éw", "é_w")->positions == std::vector<std::size_t>{0, 1, 3});
}

TEST_CASE("fuzzy_match: the two bytes of a letter never come from two different letters") {
    CHECK_FALSE(fuzzy_match("é", "à_"));   // C3 from à, A9 from nowhere: no é
    CHECK_FALSE(fuzzy_match("é", "à_\xC3"));
    CHECK_FALSE(fuzzy_match("é", "\xA9_\xC3\xA0"));
    CHECK(fuzzy_match("é", "à é")->positions == std::vector<std::size_t>{3, 4});
    CHECK_FALSE(fuzzy_score("é", "à_"));
}

TEST_CASE("fuzzy_score is fuzzy_match's score") {
    const std::string past_limit = std::string(2000, 'x') + "ab";
    const std::vector<std::pair<std::string, std::string>> cases = {
        {"gw", "get_widget"}, {"", "x"}, {"ab", past_limit}, {"é", "é_w"}, {"dw", "get_widget"},
        {"Sz", "std::size_t"}, {"mfc", "src/module_3/sub_4/file_5.cpp"}};
    for (const auto& [typed, label] : cases) {
        INFO(typed << " in " << label.substr(0, 20));
        const auto m = fuzzy_match(typed, label);
        const auto s = fuzzy_score(typed, label);
        CHECK(m.has_value() == s.has_value());
        if (m && s) CHECK(m->score == *s);
    }
}

TEST_CASE("an accented letter matches whatever its case") {
    REQUIRE(fuzzy_match("éc", "ÉCLAIR"));
    CHECK(fuzzy_match("éc", "ÉCLAIR")->positions == std::vector<std::size_t>{0, 1, 2});
    CHECK(fuzzy_score("ЖУК", "большой жук"));
    CHECK_FALSE(fuzzy_score("é", "ECLAIR"));
}
