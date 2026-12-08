// text::find_all, find_next and replace_all over a Document.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/find.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace prism::text;

TEST_CASE("find_all: every match, block by block, in order") {
    Document doc{"one two one\nnone\ntwo"};
    auto hits = find_all(doc, "one");
    REQUIRE(hits.size() == 3);
    CHECK(hits[0] == Range{{0, 0}, {0, 3}});
    CHECK(hits[1] == Range{{0, 8}, {0, 11}});
    CHECK(hits[2] == Range{{1, 1}, {1, 4}});
    CHECK(find_all(doc, "").empty());
    CHECK(find_all(doc, "zzz").empty());
}

TEST_CASE("ignoring case, and whole words only") {
    Document doc{"Select select SELECTION"};
    CHECK(find_all(doc, "select").size() == 1);
    CHECK(find_all(doc, "select", {.case_sensitive = false}).size() == 3);
    CHECK(find_all(doc, "select", {.case_sensitive = false, .whole_word = true}).size() == 2);
}

TEST_CASE("find_next goes on from a position, and wraps around at the end") {
    Document doc{"a x b\nx c"};
    CHECK(find_next(doc, "x", {0, 0}) == Range{{0, 2}, {0, 3}});
    CHECK(find_next(doc, "x", {0, 3}) == Range{{1, 0}, {1, 1}});
    CHECK(find_next(doc, "x", {1, 1}) == Range{{0, 2}, {0, 3}});   // wrapped
    CHECK_FALSE(find_next(doc, "y", {0, 0}));
}

TEST_CASE("replace_all replaces every match as one undo step, keeping spans in place") {
    Document doc{"cat and cat\ndog and cat"};
    doc.style({{1, 0}, {1, 3}}, Style::strong);   // "dog" in bold
    CHECK(replace_all(doc, "cat", "lion") == 3);
    CHECK(doc.text() == "lion and lion\ndog and lion");
    REQUIRE(doc[1].spans.size() == 1);
    CHECK(doc[1].spans[0].end == 3);
    CHECK(doc.undo());
    CHECK(doc.text() == "cat and cat\ndog and cat");
    CHECK(replace_all(doc, "zzz", "y") == 0);
}

TEST_CASE("matches do not overlap: the next search starts after a match") {
    Document doc{"aaaa"};
    auto hits = find_all(doc, "aa");
    REQUIRE(hits.size() == 2);
    CHECK(hits[1] == Range{{0, 2}, {0, 4}});
}

namespace {
std::vector<std::string> words_found(const Document& doc, std::string_view needle) {
    std::vector<std::string> out;
    for (const auto& r : find_all(doc, needle, {.fuzzy = true}))
        out.push_back(doc[r.begin.block].text.substr(r.begin.byte, r.end.byte - r.begin.byte));
    return out;
}
} // namespace

TEST_CASE("fuzzy find matches whole words, in order") {
    Document doc{"int get_widget = gridWidth + glow;"};
    CHECK(words_found(doc, "gw") == std::vector<std::string>{"get_widget", "gridWidth"});   // not glow: w is mid-word
    CHECK(find_all(doc, "gw", {.fuzzy = true}).front() == Range{{0, 4}, {0, 14}});
}

TEST_CASE("fuzzy find ignores case_sensitive and whole_word") {
    Document doc{"getWidget"};
    CHECK(find_all(doc, "GW", {.case_sensitive = true, .whole_word = true, .fuzzy = true}).size() == 1);
}

TEST_CASE("fuzzy find on real code") {
    Document doc{
        "Editor::Editor(Document& doc, EditorOptions options) : view(doc, options.view), doc_(doc) {\n"
        "    follow_ = doc_.on_change().connect([this](const Change& c) {\n"
        "        caret_ = clamp_after(caret_, c);\n"
        "        anchor_ = clamp_after(anchor_, c);\n"
        "        completing_.reset();\n"
        "        view.marks = marks();\n"
        "    });\n"
        "    completion_refresh_ = doc_.on_completion_refresh().connect([this] {\n"
        "        if (completing_) complete(true);\n"
        "    });\n"
        "void Editor::set_caret(Position p, bool extend) {\n"
        "    const bool dropped = c.inserted == 0 && p.block >= c.first;\n"
        "}\n"};
    CHECK(words_found(doc, "setcar") == std::vector<std::string>{"set_caret"});
    CHECK(words_found(doc, "cmpl") == std::vector<std::string>{"completing_", "completion_refresh_", "on_completion_refresh",
                                                                  "completing_", "complete"});
    CHECK(words_found(doc, "clmp") == std::vector<std::string>{"clamp_after", "clamp_after"});
    CHECK(words_found(doc, "dd").empty());     // d ... d far apart in "dropped" is not a match
    CHECK(words_found(doc, "ow").empty());     // o in "options", w nowhere near
    CHECK(words_found(doc, "ce").empty());     // c ... e scattered across "const", "extend" words
}

TEST_CASE("replace_all refuses fuzzy") {
    Document doc{"get_widget gridWidth"};
    CHECK(replace_all(doc, "gw", "x", {.fuzzy = true}) == 0);
    CHECK(doc.text() == "get_widget gridWidth");
}

namespace {
Document many_lines() {
    std::string text;
    for (std::size_t i = 0; i < find_limit + 5; ++i) text += i ? "\na" : "a";
    return Document{text};
}
} // namespace

TEST_CASE("find_all stops at the limit it is given") {
    Document doc = many_lines();
    CHECK(find_all(doc, "a", {}, find_limit).size() == find_limit);
    CHECK(find_all(doc, "a", {.fuzzy = true}, find_limit).size() == find_limit);
    CHECK(find_all(doc, "a").size() == find_limit + 5);
}

TEST_CASE("replace_all and find_next see every match, past find_limit") {
    Document doc = many_lines();
    CHECK(find_next(doc, "a", {find_limit, 1}) == Range{{find_limit + 1, 0}, {find_limit + 1, 1}});
    CHECK(replace_all(doc, "a", "b") == find_limit + 5);
    CHECK(find_all(doc, "a").empty());
}

TEST_CASE("fuzzy find keeps non-ASCII words whole, on character boundaries") {
    Document doc{"un caf\xC3\xA9_noir ici"};
    const auto hits = find_all(doc, "cn", {.fuzzy = true});
    REQUIRE(hits.size() == 1);
    CHECK(hits[0] == Range{{0, 3}, {0, 13}});   // "café_noir" is 10 bytes, the é is two
}

TEST_CASE("whole word: a non-ASCII letter belongs to the word, as in fuzzy words") {
    Document doc{"caf\xC3\xA9 caf d\xC3\xA9j\xC3\xA0"};
    const auto hits = find_all(doc, "caf", {.whole_word = true});
    REQUIRE(hits.size() == 1);
    CHECK(hits[0] == Range{{0, 6}, {0, 9}});
    CHECK(find_all(doc, "d", {.whole_word = true}).empty());
}
