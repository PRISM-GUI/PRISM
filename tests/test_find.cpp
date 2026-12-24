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

TEST_CASE("fuzzy_errors by query length in characters") {
    CHECK(fuzzy_errors(1) == 0);
    CHECK(fuzzy_errors(3) == 0);
    CHECK(fuzzy_errors(4) == 1);
    CHECK(fuzzy_errors(7) == 1);
    CHECK(fuzzy_errors(8) == 2);
    CHECK(fuzzy_errors(30) == 2);
}

TEST_CASE("fuzzy find tolerates typos: one error from 4 letters, two from 8") {
    Document doc{"int width = 0; function f();"};
    CHECK(words_found(doc, "widh") == std::vector<std::string>{"width"});     // a letter missing
    CHECK(words_found(doc, "wzdth") == std::vector<std::string>{"width"});    // a letter wrong
    CHECK(words_found(doc, "funcion") == std::vector<std::string>{"function"});
    CHECK(words_found(doc, "fucntion") == std::vector<std::string>{"function"});   // swapped letters: two errors
    CHECK(words_found(doc, "funcxtiom") == std::vector<std::string>{"function"});   // one extra, one wrong
    CHECK(words_found(doc, "fucntio").empty());   // seven letters allow one error, a swap is two
}

TEST_CASE("fuzzy find: a match is found whichever part of the query holds the errors") {
    Document doc{"int function = 0;\nFUNCTION again\nno such word here\nonly on and fun"};
    const std::vector<std::string> both{"function", "FUNCTION"};
    CHECK(words_found(doc, "xunction") == both);      // first third wrong
    CHECK(words_found(doc, "funxtion") == both);      // middle wrong
    CHECK(words_found(doc, "functixn") == both);      // last wrong
    CHECK(words_found(doc, "xunctiox") == both);      // two errors, only the middle third intact
    CHECK(words_found(doc, "fxnctxon") == both);      // two errors, only the last third intact
    CHECK(words_found(doc, "fucntion") == both);      // a swap spans two thirds
}

TEST_CASE("fuzzy find: a line holding no part of the query has no match, one holding a part may not") {
    Document doc{"nothing alike\nonly on and fun\nfunction"};
    CHECK(words_found(doc, "xyzabcdq").empty());
    CHECK(words_found(doc, "funxtion") == std::vector<std::string>{"function"});
    CHECK(words_found(doc, "ftnxtiqn") .empty());
}

TEST_CASE("fuzzy find: short queries are exact") {
    Document doc{"find abc"};
    CHECK(words_found(doc, "fnd").empty());
    CHECK(words_found(doc, "abc") == std::vector<std::string>{"abc"});
}

TEST_CASE("fuzzy find ignores case_sensitive and whole_word") {
    Document doc{"getWidget"};
    CHECK(find_all(doc, "GETWIDGET", {.case_sensitive = true, .whole_word = true, .fuzzy = true}).size() == 1);
}

TEST_CASE("fuzzy find: matches stay inside a line, in document order, without overlap") {
    Document doc{"wid\nth width\nwidth width"};
    const auto hits = find_all(doc, "width", {.fuzzy = true});
    REQUIRE(hits.size() == 3);
    CHECK(hits[0] == Range{{1, 3}, {1, 8}});
    CHECK(hits[1] == Range{{2, 0}, {2, 5}});
    CHECK(hits[2] == Range{{2, 6}, {2, 11}});
}

TEST_CASE("fuzzy find: among overlapping matches the fewest errors wins") {
    Document doc{"xwidthx"};
    const auto hits = find_all(doc, "width", {.fuzzy = true});
    REQUIRE(hits.size() == 1);
    CHECK(hits[0] == Range{{0, 1}, {0, 6}});
}

TEST_CASE("fuzzy find: on equal errors the longest match wins") {
    Document doc{"a widh b"};   // "widh" is one error from "width"; no longer cut is
    const auto hits = find_all(doc, "width", {.fuzzy = true});
    REQUIRE(hits.size() == 1);
    CHECK(hits[0] == Range{{0, 2}, {0, 6}});
    Document longer{"int width;"};
    CHECK(find_all(longer, "widh", {.fuzzy = true}).front() == Range{{0, 4}, {0, 9}});
}

TEST_CASE("fuzzy find: cafe finds caf\xC3\xA9 whole, on character boundaries") {
    Document doc{"un caf\xC3\xA9 ici"};
    const auto hits = find_all(doc, "cafe", {.fuzzy = true});
    REQUIRE(hits.size() == 1);
    CHECK(hits[0] == Range{{0, 3}, {0, 8}});   // the e-acute is two bytes
}

TEST_CASE("fuzzy find counts characters: an accent is one edit") {
    Document doc{"\xC3\xA9l\xC3\xA8ve, eleve, r\xC3\xA9sum\xC3\xA9"};   // "élève, eleve, résumé"
    const auto in_doc = [&](std::string_view q) {
        std::vector<std::string> out;
        for (const auto& r : find_all(doc, q, {.fuzzy = true})) out.push_back(doc[0].text.substr(r.begin.byte, r.end.byte - r.begin.byte));
        return out;
    };
    CHECK(in_doc("el\xC3\xA8ve") == std::vector<std::string>{"\xC3\xA9l\xC3\xA8ve", "eleve"});   // "elève": one edit from "élève", from "eleve"
    CHECK(in_doc("eleve") == std::vector<std::string>{"eleve"});   // "élève" is two edits away, five letters allow one
    CHECK(in_doc("resume").empty());   // "résumé" is two edits from it, six letters allow one
    CHECK(in_doc("resum") == std::vector<std::string>{"r\xC3\xA9sum"});
}

TEST_CASE("fuzzy find works on CJK, ranges on character boundaries") {
    Document doc{"\xE3\x81\x93\xE3\x82\x8C\xE3\x81\xAF\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE3\x83\x86"};   // これは日本語のテ
    const auto exact = find_all(doc, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE", {.fuzzy = true});   // 日本語の
    REQUIRE(exact.size() == 1);
    CHECK(exact[0] == Range{{0, 9}, {0, 21}});
    const auto typo = find_all(doc, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\xA4\xE3\x81\xAE", {.fuzzy = true});   // 日本誤の
    REQUIRE(typo.size() == 1);
    CHECK(typo[0] == Range{{0, 9}, {0, 21}});
}

TEST_CASE("fuzzy find: a query over 63 bytes is searched exactly") {
    const std::string needle(70, 'a');
    Document doc{needle + "\n" + std::string(69, 'a') + "b\n" + needle};
    const auto hits = find_all(doc, needle, {.fuzzy = true});
    REQUIRE(hits.size() == 2);
    CHECK(hits[0].begin.block == 0);
    CHECK(hits[1].begin.block == 2);
}

TEST_CASE("fuzzy find stops at the limit it is given") {
    Document doc{"width\nwidth\nwidth\nwidth"};
    CHECK(find_all(doc, "width", {.fuzzy = true}, 2).size() == 2);
}

TEST_CASE("replace_all refuses fuzzy") {
    Document doc{"get_widget gridWidth"};
    CHECK(replace_all(doc, "widht", "x", {.fuzzy = true}) == 0);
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

TEST_CASE("whole word: a non-ASCII letter belongs to the word, as in word searches") {
    Document doc{"caf\xC3\xA9 caf d\xC3\xA9j\xC3\xA0"};
    const auto hits = find_all(doc, "caf", {.whole_word = true});
    REQUIRE(hits.size() == 1);
    CHECK(hits[0] == Range{{0, 6}, {0, 9}});
    CHECK(find_all(doc, "d", {.whole_word = true}).empty());
}

#if !defined(PRISM_SIMPLE_SEGMENTATION)
TEST_CASE("whole word: non-ASCII punctuation and symbols end a word") {
    Document doc{"say \xE2\x80\x9Chello\xE2\x80\x9D foo\xE2\x86\x92" "bar a\xC2\xA0x"};   // “hello” foo→bar a<nbsp>x
    CHECK(find_all(doc, "hello", {.whole_word = true}).size() == 1);
    CHECK(find_all(doc, "foo", {.whole_word = true}).size() == 1);
    CHECK(find_all(doc, "bar", {.whole_word = true}).size() == 1);
    CHECK(find_all(doc, "x", {.whole_word = true}).size() == 1);
}
#endif

TEST_CASE("ignoring case, accented letters too, and with a typo") {
    Document doc{"Éléphant élÉphant ELEPHANT"};
    const FindOptions any_case{.case_sensitive = false};
    const std::vector<Range> both{{{0, 0}, {0, 10}}, {{0, 11}, {0, 21}}};
    CHECK(find_all(doc, "éléphant", any_case) == both);
    CHECK(find_all(doc, "ÉLÉPHANT", {.case_sensitive = false, .whole_word = true}) == both);
    CHECK(find_all(doc, "éléphant").empty());
    const auto close = find_all(Document{"xx ÉTÉ PASSÉ"}, "été pasé", {.case_sensitive = false, .fuzzy = true});
    REQUIRE(close.size() == 1);
    CHECK(close[0] == Range{{0, 3}, {0, 15}});
}
