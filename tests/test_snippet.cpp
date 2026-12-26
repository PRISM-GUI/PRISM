// Snippets (text/snippet.hpp): their syntax, their stops as the text around them changes, and Tab in an editor.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/editor.hpp>
#include <prism/text/snippet.hpp>

#include <string>
#include <vector>

using namespace prism;
using namespace prism::text;
namespace keys = input::keys;
namespace mods = input::mods;

namespace {
// Each stop as "number:text", in the order written.
std::vector<std::string> stops_of(const ParsedSnippet& s) {
    std::vector<std::string> out;
    for (const auto& p : s.places) out.push_back(std::to_string(p.number) + ":" + s.text.substr(p.begin, p.end - p.begin));
    return out;
}
using Texts = std::vector<std::string>;

struct Rig {
    Document doc;
    Editor ed;
    explicit Rig(std::string_view text = "", Position caret = {})
        : doc(text), ed(doc, {.view = {.family = render::FontRole::Mono, .wrap = false, .padding = 0}, .tab_inserts = true}) {
        ed.set_caret(caret);
    }
    void key(int k, std::uint16_t m = 0) { ed.handle(input::KeyPress{k, m}, nullptr); }
    void type(std::string_view s) {
        for (char c : s) ed.handle(input::TextInput{std::string(1, c)}, nullptr);
    }
    std::string text() const { return doc.text(); }
};
} // namespace

TEST_CASE("the syntax: stops, defaults, the same number again, the first choice, the end") {
    const ParsedSnippet loop = parse_snippet("for ${1:x} in ${2|xs,ys|}: $1$0;");
    CHECK(loop.text == "for x in xs: x;");
    CHECK(stops_of(loop) == Texts{"1:x", "2:xs", "1:x", "0:"});
    CHECK(stops_of(parse_snippet("$1 = ${1:name}")) == Texts{"1:name", "1:name", "0:"});
    const ParsedSnippet nested = parse_snippet("${1:f(${2:a}, $3)}");
    CHECK(nested.text == "f(a, )");
    CHECK(stops_of(nested) == Texts{"1:f(a, )", "2:a", "3:", "0:"});
}

TEST_CASE("the syntax: escapes, variables, transforms, and what is only text") {
    CHECK(parse_snippet(R"(\$1 \\ ${1:a\}b})").text == R"($1 \ a}b)");
    CHECK(parse_snippet(R"(${1|a\,b,c|})").text == "a,b");
    CHECK(parse_snippet("${TM_FILENAME}${NAME:me}$HOME.").text == "me.");
    CHECK(parse_snippet("${1/(.*){2}/${1:/upcase}/}!").text == "!");
    CHECK(parse_snippet("cost: 5$ or $ 5, ${}, ${1!}").text == "cost: 5$ or $ 5, ${}, ${1!}");
    CHECK(parse_snippet("$99999999999999").text == "$99999999999999");
    CHECK(parse_snippet("{ a }").text == "{ a }");
}

TEST_CASE("the syntax: a broken or hostile snippet ends, and stays short") {
    CHECK(parse_snippet("${1:abc").text == "abc");
    CHECK(parse_snippet("${1|a,b").text == "a");
    CHECK(parse_snippet("a\\").text == "a\\");
    CHECK(parse_snippet("${1:$1}").places.size() == 3);
    std::string deep, wide;
    for (int i = 0; i < 20000; ++i) deep += "${1:";
    CHECK(parse_snippet(deep).text.size() <= deep.size());
    for (int i = 1; i < 60; ++i) wide += "${" + std::to_string(i) + ":$" + std::to_string(i + 1) + "$" + std::to_string(i + 1) + "}";
    CHECK(parse_snippet(wide + "x").text.size() < 1000);
}

TEST_CASE("Tab goes from stop to stop, typing replaces the default, and the last one ends it") {
    Rig r;
    r.doc.insert_snippet("for ${1:x} in ${2:xs}:$0");
    CHECK(r.text() == "for x in xs:");
    CHECK(r.ed.selected_text() == "x");
    r.type("key");
    r.key(keys::tab);
    CHECK(r.ed.selected_text() == "xs");
    r.key(keys::tab, mods::shift);
    CHECK(r.ed.selected_text() == "key");
    r.key(keys::tab);
    r.type("keys");
    CHECK(r.ed.in_snippet());
    r.key(keys::tab);
    CHECK(r.text() == "for key in keys:");
    CHECK(r.ed.caret() == Position{0, 16});
    CHECK_FALSE(r.ed.in_snippet());
    r.key(keys::tab);
    CHECK(r.text() == "for key in keys:    ");   // an indent again
}

TEST_CASE("the same stop at several places is typed at all of them") {
    Rig r;
    r.doc.insert_snippet("${1:i} = 0; $1 < ${2:n}; $1++");
    r.type("row");
    CHECK(r.text() == "row = 0; row < n; row++");
    r.key(keys::backspace);
    r.key(keys::tab);
    CHECK(r.ed.selections().size() == 1);
    CHECK(r.ed.selected_text() == "n");
    r.key(keys::tab, mods::shift);
    CHECK(r.ed.selections().size() == 3);
    r.type("k");
    CHECK(r.text() == "k = 0; k < n; k++");
}

TEST_CASE("stops that touch keep their own text") {
    Rig r;
    r.doc.insert_snippet("$1$2$3|");
    r.type("aa");
    r.key(keys::tab);
    r.type("bb");
    r.key(keys::tab);
    r.type("cc");
    CHECK(r.text() == "aabbcc|");
    r.key(keys::tab, mods::shift);
    CHECK(r.ed.selected_text() == "bb");
    r.type("B");
    r.key(keys::tab, mods::shift);
    CHECK(r.ed.selected_text() == "aa");
}

TEST_CASE("a stop in another's default goes with it when that is replaced, and is gone to when it is kept") {
    Rig kept;
    kept.doc.insert_snippet("${1:f(${2:a})}$0");
    kept.key(keys::tab);
    CHECK(kept.ed.selected_text() == "a");
    kept.type("bc");
    kept.key(keys::tab, mods::shift);
    CHECK(kept.ed.selected_text() == "f(bc)");
    Rig replaced;
    replaced.doc.insert_snippet("${1:f(${2:a})};$0");
    replaced.type("g");
    replaced.key(keys::tab);
    CHECK(replaced.text() == "g;");
    CHECK(replaced.ed.caret() == Position{0, 2});
}

TEST_CASE("an empty line of a snippet stays empty") {
    Rig r{"  x", {0, 2}};
    r.doc.insert_snippet("${1:a}\n\n\nb\n\n");
    CHECK(r.text() == "  a\n\n\n  b\n\n  x");
}

TEST_CASE("several lines take the line's margin and the document's indent, and stops on them are found") {
    Rig r{"    ", {0, 4}};
    r.doc.set_indent({.width = 2});
    r.doc.insert_snippet("if ${1:x}:\r\n\t${2:pass}\n$0");
    CHECK(r.text() == "    if x:\n      pass\n    ");
    r.type("a and b");
    r.key(keys::tab);
    CHECK(r.ed.selected_text() == "pass");
    r.key(keys::tab);
    CHECK(r.ed.caret() == Position{2, 4});
}

TEST_CASE("what is typed before a snippet, or on other lines, moves its stops") {
    Rig r{"\nx", {1, 0}};
    r.doc.insert_snippet("${1:a} ${2:b} ");
    r.doc.insert({0, 0}, "one\ntwo\n");
    r.doc.insert({3, 0}, "..");
    r.key(keys::tab);
    CHECK(r.ed.selected_text() == "b");
}

TEST_CASE("Escape ends it, a caret elsewhere leaves Tab to the text, and undo takes the snippet back in one step") {
    Rig r{"\nend", {0, 0}};
    r.doc.insert_snippet("${1:a} $1 ${2:b}");
    r.key(keys::escape);
    CHECK_FALSE(r.ed.in_snippet());
    CHECK(r.ed.selections().size() == 1);
    CHECK(r.doc.undo());
    CHECK(r.text() == "\nend");

    r.ed.set_caret({0, 0});
    r.doc.insert_snippet("${1:a} ${2:b}");
    r.ed.set_caret({1, 0});
    CHECK_FALSE(r.ed.in_snippet());
    r.key(keys::tab);
    CHECK(r.text() == "a b\n    end");
}

TEST_CASE("an undo ends the going from stop to stop") {
    Rig r;
    r.doc.insert_snippet("${1:a} ${2:b}");
    r.type("long");
    CHECK(r.doc.undo());
    CHECK(r.text() == "a b");
    CHECK_FALSE(r.ed.in_snippet());
}

TEST_CASE("a snippet put in another's stop: its end leads back to the outer one") {
    Rig r;
    r.doc.insert_snippet("print(${1:x}, ${2:y})");
    r.doc.insert_snippet("f(${1:a})$0");
    CHECK(r.text() == "print(f(a), y)");
    CHECK(r.ed.selected_text() == "a");
    r.type("b");
    r.key(keys::tab);
    CHECK(r.ed.caret() == Position{0, 10});
    r.key(keys::tab);
    CHECK(r.ed.selected_text() == "y");
}

TEST_CASE("with several carets each gets the snippet, and a stop is typed in all") {
    Rig r{"a\nb"};
    r.doc.set_selections({{{0, 1}, {0, 1}}, {{1, 1}, {1, 1}}});
    r.doc.insert_snippet("(${1:x})\n${2:y}");
    CHECK(r.text() == "a(x)\ny\nb(x)\ny");
    r.type("12");
    r.key(keys::tab);
    r.type("z");
    CHECK(r.text() == "a(12)\nz\nb(12)\nz");
}

TEST_CASE("a completion that is a snippet replaces the word and selects its first stop") {
    Rig r{"de", {0, 2}};
    r.doc.set_completer([](const Document&, Position) {
        return std::vector<Completion>{{.label = "def", .insert = "def ${1:name}():\n\t$0", .detail = "", .snippet = true}};
    });
    r.key(keys::space, mods::ctrl);
    REQUIRE(r.ed.completing());
    r.key(keys::tab);
    CHECK(r.text() == "def name():\n    ");
    CHECK(r.ed.selected_text() == "name");
    r.type("f");
    r.key(keys::escape);   // the list open for the word typed, or the snippet
    r.key(keys::tab);
    CHECK(r.text().starts_with("def f"));
}

TEST_CASE("a line added above for a completion that is a snippet leaves its stops at their places") {
    Rig r{"so", {0, 2}};
    r.doc.set_completer([](const Document&, Position) {
        return std::vector<Completion>{{.label = "sort", .insert = "sort(${1:first}, ${2:last})", .detail = "", .snippet = true}};
    });
    auto heard = r.doc.on_completing().connect([&](const Completion&) { r.doc.replace({{0, 0}, {0, 0}}, "#include <algorithm>\n"); });
    r.key(keys::space, mods::ctrl);
    r.key(keys::enter);
    CHECK(r.text() == "#include <algorithm>\nsort(first, last)");
    CHECK(r.ed.selected_text() == "first");
    r.type("a");
    r.key(keys::tab);
    CHECK(r.ed.selected_text() == "last");
    CHECK(r.text() == "#include <algorithm>\nsort(a, last)");
}

TEST_CASE("a snippet without stops leaves the caret at its end; a text only to read takes none") {
    Rig r;
    r.doc.insert_snippet("plain");
    CHECK(r.ed.caret() == Position{0, 5});
    CHECK_FALSE(r.ed.in_snippet());
    Document doc{"x"};
    Editor reads{doc, {.read_only = true}};
    doc.insert_snippet("$1y");
    CHECK(doc.text() == "x");
}
