// text::Editor: a caret and a selection on a Document, moved and edited by keys, text, pastes and
// the mouse. The fake measurer makes positions exact: 10 px a byte, lines 21 px tall, no padding.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/editor.hpp>

#include <algorithm>
#include <chrono>
#include <string>

namespace doctest {
template <>
struct StringMaker<prism::text::Position> {
    static String convert(const prism::text::Position& p) {
        return ("{" + std::to_string(p.block) + ", " + std::to_string(p.byte) + "}").c_str();
    }
};
} // namespace doctest

using namespace prism;
using namespace prism::text;
using input::KeyPress;
namespace keys = input::keys;
namespace mods = input::mods;

namespace {
struct Fixed : ui::TextMeasurer {
    float width(std::string_view s, float, render::FontStyle) const override { return 10.f * static_cast<float>(s.size()); }
    float line_height(float, render::FontStyle) const override { return 21.f; }
};
const Fixed fixed;
ui::Theme make_theme() {
    ui::Theme t;
    t.measurer = &fixed;
    return t;
}
const ui::Theme theme = make_theme();

struct Copied : ui::Clipboard {
    mutable std::string text;
    void set_text(std::string utf8) const override { text = std::move(utf8); }
};

// An editor drawn once in a 400 x 105 view (width is a member, for a test that needs the whole bar) (five lines), so its geometry is known.
struct Rig {
    Document doc;
    Editor ed;
    Copied clip;
    float width = 400.f;
    explicit Rig(std::string_view text, EditorOptions o = {.view = {.family = render::FontRole::Mono, .padding = 0}})
        : doc{text}, ed{doc, o} { draw(); }
    void draw() {
        render::DrawList dl;
        ed.view.draw(dl, core::Size{core::Width{width}, core::Height{105}}, theme);
        ed.draw_find_bar(dl, core::Size{core::Width{width}, core::Height{105}}, theme);
    }
    void click_at(core::Rect r) { click(r.origin.x.raw() + r.extent.w.raw() / 2.f, r.origin.y.raw() + r.extent.h.raw() / 2.f); }
    void key(int32_t k, uint16_t m = 0) { ed.handle(KeyPress{k, m}, &clip); draw(); }
    void type(std::string_view s) { ed.handle(input::TextInput{std::string(s)}, &clip); draw(); }
    void click(float x, float y, uint8_t clicks = 1, uint16_t m = 0) {
        const core::Point p{core::X{x}, core::Y{y}};
        ed.handle(input::MouseButton{p, input::buttons::left, true, m, clicks}, &clip);
        ed.handle(input::MouseButton{p, input::buttons::left, false, m, clicks}, &clip);
        draw();
    }
};
} // namespace

TEST_CASE("typing inserts at the caret, which follows") {
    Rig r{"hello"};
    r.ed.set_caret({0, 5});
    r.type(" world");
    CHECK(r.doc.text() == "hello world");
    CHECK(r.ed.caret() == Position{0, 11});
}

TEST_CASE("Enter splits the line; Backspace at a line's start joins it back") {
    Rig r{"abcd"};
    r.ed.set_caret({0, 2});
    r.key(keys::enter);
    CHECK(r.doc.text() == "ab\ncd");
    CHECK(r.ed.caret() == Position{1, 0});
    r.key(keys::backspace);
    CHECK(r.doc.text() == "abcd");
    CHECK(r.ed.caret() == Position{0, 2});
}

TEST_CASE("left and right cross line ends, and step over a whole character") {
    Rig r{"ab\ne\xCC\x81x"};   // é as e + combining accent: one character, three bytes
    r.ed.set_caret({0, 2});
    r.key(keys::right);
    CHECK(r.ed.caret() == Position{1, 0});
    r.key(keys::right);
    CHECK(r.ed.caret() == Position{1, 3});
    r.key(keys::left);
    r.key(keys::left);
    CHECK(r.ed.caret() == Position{0, 2});
}

TEST_CASE("Shift selects; typing replaces the selection; Delete erases it") {
    Rig r{"one two"};
    r.ed.set_caret({0, 0});
    for (int i = 0; i < 3; ++i) r.key(keys::right, mods::shift);
    CHECK(r.ed.selected_text() == "one");
    r.type("1");
    CHECK(r.doc.text() == "1 two");
    r.key(keys::end, mods::shift);
    r.key(keys::home);
    r.key(keys::end, mods::shift);
    r.key(keys::delete_);
    CHECK(r.doc.text().empty());
}

TEST_CASE("Ctrl+Left and Ctrl+Backspace work by words") {
    Rig r{"alpha beta gamma"};
    r.ed.set_caret({0, 16});
    r.key(keys::left, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 11});
    r.key(keys::backspace, mods::ctrl);
    CHECK(r.doc.text() == "alpha gamma");
}

TEST_CASE("word moves stop at curly quotes, and an accented letter stays in its word") {
    Rig r{"say \xE2\x80\x9Chello\xE2\x80\x9D caf\xC3\xA9 au"};   // say “hello” café au
    r.ed.set_caret({0, 0});
    r.key(keys::right, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 3});    // after say
    r.key(keys::right, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 12});   // after hello, before the closing quote
    r.key(keys::right, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 21});   // after café
    r.key(keys::left, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 16});   // before café
    r.ed.set_caret({0, 15});
    r.key(keys::left, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 7});    // before hello, after the opening quote
}

TEST_CASE("Ctrl+Backspace and Ctrl+Delete take a word, not its quotes; a double click selects it") {
    Rig r{"say \xE2\x80\x9Chello\xE2\x80\x9D"};
    r.ed.set_caret({0, 12});
    r.key(keys::backspace, mods::ctrl);
    CHECK(r.doc.text() == "say \xE2\x80\x9C\xE2\x80\x9D");
    Rig d{"say \xE2\x80\x9Chello\xE2\x80\x9D"};
    d.click(95, 5, 2);
    CHECK(d.ed.selected_text() == "hello");
}

#if !defined(PRISM_SIMPLE_SEGMENTATION)
TEST_CASE("a run of Chinese or kana is one word; CJK punctuation ends it") {
    Rig r{"\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x80\x82\xE3\x81\x82\xE3\x81\x84"};   // 日本語。あい
    r.ed.set_caret({0, 0});
    r.key(keys::right, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 9});    // after 日本語, before 。
    r.ed.set_caret({0, 18});
    r.key(keys::backspace, mods::ctrl);
    CHECK(r.doc.text() == "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x80\x82");
}
#endif

TEST_CASE("up and down keep the column, even through a shorter line") {
    Rig r{"abcdef\nab\nabcdef"};
    r.ed.set_caret({0, 5});
    r.key(keys::down);
    CHECK(r.ed.caret() == Position{1, 2});
    r.key(keys::down);
    CHECK(r.ed.caret() == Position{2, 5});
    r.key(keys::up);
    r.key(keys::up);
    CHECK(r.ed.caret() == Position{0, 5});
}

TEST_CASE("Home and End go to the visual line's ends; Ctrl goes to the document's") {
    Rig r{"0123456789 0123456789 0123456789 0123456789 0123456789\nlast"};   // wraps at 40 chars
    r.ed.set_caret({0, 3});
    r.key(keys::end);
    CHECK(r.ed.caret().block == 0);
    CHECK(r.ed.caret().byte < 40);
    r.key(keys::end, mods::ctrl);
    CHECK(r.ed.caret() == Position{1, 4});
    r.key(keys::home, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 0});
}

TEST_CASE("copy, cut and paste go through the clipboard and the Paste event") {
    Rig r{"line one\nline two"};
    r.key(keys::a, mods::ctrl);
    r.key(keys::c, mods::ctrl);
    CHECK(r.clip.text == "line one\nline two");
    r.key(keys::x, mods::ctrl);
    CHECK(r.doc.text().empty());
    r.ed.handle(input::Paste{"a\nb"}, &r.clip);
    CHECK(r.doc.text() == "a\nb");
    CHECK(r.ed.caret() == Position{1, 1});
}

TEST_CASE("undo and redo: a word typed is one step") {
    Rig r{""};
    r.type("a");
    r.type("b");
    r.type(" ");
    r.type("c");
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "ab ");
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text().empty());
    r.key(keys::y, mods::ctrl);
    CHECK(r.doc.text() == "ab ");
}

TEST_CASE("undo and redo put the caret at the change, wherever it was") {
    Rig r{"hello world"};
    r.ed.set_caret({0, 5});
    r.type(" big");                 // "hello big world"
    r.key(keys::home);              // the caret goes away from the change
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "hello world");
    CHECK(r.ed.caret() == Position{0, 5});
    r.key(keys::home);
    r.key(keys::y, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 9});   // after what came back
    r.ed.set_caret({0, 15});
    r.key(keys::backspace, mods::ctrl);      // "hello big " (world gone)
    r.key(keys::home);
    r.key(keys::z, mods::ctrl);
    CHECK(r.ed.caret() == Position{0, 15});  // after the word put back
}

TEST_CASE("a click puts the caret where it lands; a drag selects; a double click takes a word") {
    Rig r{"first line\nsecond line"};
    r.click(32, 25);                              // line 2 (y 21..42), between "sec" and "ond"
    CHECK(r.ed.caret() == Position{1, 3});
    const core::Point to{core::X{60}, core::Y{25}};
    r.ed.handle(input::MouseButton{core::Point{core::X{0}, core::Y{5}}, input::buttons::left, true}, &r.clip);
    r.ed.handle(input::MouseMove{to, input::buttons::left_mask}, &r.clip);
    r.ed.handle(input::MouseButton{to, input::buttons::left, false}, &r.clip);
    CHECK(r.ed.selected_text() == "first line\nsecond");
    r.click(72, 25, 2);
    CHECK(r.ed.selected_text() == "line");
}

TEST_CASE("moving the caret below the view scrolls it into sight") {
    Rig r{"1\n2\n3\n4\n5\n6\n7\n8\n9\n10"};
    r.ed.set_caret({0, 0});
    for (int i = 0; i < 8; ++i) r.key(keys::down);
    CHECK(r.ed.view.scroll.raw() > 0.f);
    CHECK(r.ed.view.scroll.raw() + 105.f >= 9 * 21.f);
}

TEST_CASE("a new editor on a long document starts at the top, its first line in sight") {
    Rig r{"1\n2\n3\n4\n5\n6\n7\n8\n9\n10"};
    CHECK(r.ed.view.scroll.raw() == 0.f);
    CHECK(r.ed.view.first_drawn() == 0);
}

TEST_CASE("an input method's composition is shown at the caret, underlined, until it is committed") {
    Rig r{"ab"};
    r.ed.set_caret({0, 1});
    r.ed.handle(input::Composition{"\xE4\xBD\xA0\xE5\xA5\xBD", 3, 0}, &r.clip);   // 你好, caret after 你
    render::DrawList dl;
    r.ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
    bool shown = false;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "\xE4\xBD\xA0\xE5\xA5\xBD") shown = true;
    CHECK(shown);
    CHECK(r.doc.text() == "ab");                     // not text yet
    r.ed.handle(input::Composition{"", -1, -1}, &r.clip);
    r.type("\xE4\xBD\xA0\xE5\xA5\xBD");
    CHECK(r.doc.text() == "a\xE4\xBD\xA0\xE5\xA5\xBD" "b");
    REQUIRE(r.ed.view.marks);
    CHECK(r.ed.view.marks->preedit.empty());
}

TEST_CASE("read-only: no typing, but selecting and copying still work") {
    Rig r{"fixed text", {.view = {.family = render::FontRole::Mono, .padding = 0}, .read_only = true}};
    r.type("x");
    r.key(keys::backspace);
    CHECK(r.doc.text() == "fixed text");
    r.key(keys::a, mods::ctrl);
    r.key(keys::c, mods::ctrl);
    CHECK(r.clip.text == "fixed text");
}

TEST_CASE("with tab_inserts, Tab types the indent and Shift+Tab removes it; auto_indent keeps it on Enter") {
    Rig r{"x", {.view = {.family = render::FontRole::Mono, .padding = 0}, .tab_inserts = true, .auto_indent = true}};
    r.ed.set_caret({0, 0});
    r.key(keys::tab);
    CHECK(r.doc.text() == "    x");
    r.key(keys::end);
    r.key(keys::enter);
    CHECK(r.doc.text() == "    x\n    ");
    r.key(keys::tab, mods::shift);
    CHECK(r.doc.text() == "    x\n");
}

namespace {
struct Code : Rig {
    explicit Code(std::string text, std::string language = "python")
        : Rig{std::move(text), {.view = {.family = render::FontRole::Mono, .padding = 0}, .tab_inserts = true, .auto_indent = true}} {
        doc.set_language(std::move(language));
    }
};
}

TEST_CASE("Tab with several lines selected indents them, Shift+Tab takes it off, one undo step each") {
    Code r{"a\n\n  b\nc"};
    r.ed.set_caret({0, 0});
    r.ed.set_caret({3, 0}, true);
    r.key(keys::tab);
    CHECK(r.doc.text() == "    a\n\n      b\nc");
    CHECK(r.ed.selection() == Range{{0, 0}, {3, 0}});   // the same lines: Tab again goes on
    r.key(keys::tab, mods::shift);
    CHECK(r.doc.text() == "a\n\n  b\nc");
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "    a\n\n      b\nc");
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "a\n\n  b\nc");
}

TEST_CASE("Tab goes to the next stop, with the document's own indentation") {
    Code r{"ab"};
    r.doc.set_indent({.width = 2});
    r.ed.set_caret({0, 1});
    r.key(keys::tab);
    CHECK(r.doc.text() == "a b");
    r.doc.set_indent({.width = 4, .tabs = true});
    r.key(keys::home);
    r.key(keys::tab);
    CHECK(r.doc.text() == "\ta b");
    r.key(keys::enter);
    CHECK(r.doc.text() == "\t\n\ta b");
}

TEST_CASE("Backspace in a margin goes back to the stop before; past a word it takes one character") {
    Code r{"          x"};
    r.ed.set_caret({0, 10});
    r.key(keys::backspace);
    CHECK(r.doc.text() == "        x");
    r.key(keys::backspace);
    CHECK(r.doc.text() == "    x");
    r.key(keys::end);
    r.key(keys::backspace);
    CHECK(r.doc.text() == "    ");
}

TEST_CASE("Enter goes deeper after a bracket or a colon, not in a comment, not after a sentence") {
    Code r{"def f():"};
    r.key(keys::end, mods::ctrl);
    r.key(keys::enter);
    CHECK(r.doc.text() == "def f():\n    ");
    r.key(keys::enter);
    CHECK(r.doc.text() == "def f():\n\n    ");   // the empty line keeps no spaces
    Code comment{"# see:"};
    comment.key(keys::end);
    comment.key(keys::enter);
    CHECK(comment.doc.text() == "# see:\n");
    Code prose{"Note:", ""};
    prose.key(keys::end);
    prose.key(keys::enter);
    CHECK(prose.doc.text() == "Note:\n");
}

TEST_CASE("Enter between two brackets gives the closing one its own line") {
    Code r{"  f {}", "cpp"};
    r.ed.set_caret({0, 5});
    r.key(keys::enter);
    CHECK(r.doc.text() == "  f {\n      \n  }");
    CHECK(r.ed.caret() == Position{1, 6});
}

TEST_CASE("a closing bracket typed first on its line goes under the line that opened it") {
    Code r{"  if (x) {\n      y();\n      ", "cpp"};
    r.key(keys::end, mods::ctrl);
    r.type("}");
    CHECK(r.doc.text() == "  if (x) {\n      y();\n  }");
    CHECK(r.ed.caret() == Position{2, 3});
}

namespace {
struct Pairs : Rig {
    explicit Pairs(std::string text, std::string language = "cpp")
        : Rig{std::move(text), {.view = {.family = render::FontRole::Mono, .padding = 0}, .tab_inserts = true, .auto_indent = true, .close_pairs = true}} {
        doc.set_language(std::move(language));
        key(keys::end, mods::ctrl);
    }
    void write(std::string_view s) { for (const char c : s) type(std::string_view(&c, 1)); }
};
}

TEST_CASE("a bracket typed is closed, and typing the closing one steps over it") {
    Pairs r{""};
    r.write("f(a[1");
    CHECK(r.doc.text() == "f(a[1])");
    r.write("])");
    CHECK(r.doc.text() == "f(a[1])");
    CHECK(r.ed.caret() == Position{0, 7});
    r.write(")");   // the user's own
    CHECK(r.doc.text() == "f(a[1]))");
}

TEST_CASE("Rust: a lifetime is one quote, a character two") {
    const auto written = [](std::string_view s, std::string language = "rust") {
        Pairs r{"", std::move(language)};
        r.write(s);
        return r.doc.text();
    };
    CHECK(written("fn f<'a, 'b") == "fn f<'a, 'b");
    CHECK(written("x: &'a") == "x: &'a");
    CHECK(written("impl X + 'a") == "impl X + 'a");
    CHECK(written("let c = 'x") == "let c = 'x'");
    CHECK(written("f('x") == "f('x')");
    CHECK(written("f(a, 'x") == "f(a, 'x')");
    CHECK(written("x: &'a", "cpp") == "x: &'a'");
}

TEST_CASE("a pair is not made before a word, nor where the line already closes it") {
    Pairs r{"a b)"};
    r.ed.set_caret({0, 0});
    r.type("(");
    CHECK(r.doc.text() == "(a b)");
    r.ed.set_caret({0, 0});
    r.type("[");
    CHECK(r.doc.text() == "[(a b)");
    Pairs missing{"f)"};
    missing.ed.set_caret({0, 1});
    missing.type("(");
    CHECK(missing.doc.text() == "f()");
}

TEST_CASE("only the closing character the editor added is stepped over") {
    Pairs r{"f(a)"};
    r.ed.set_caret({0, 3});
    r.type(")");
    CHECK(r.doc.text() == "f(a))");
    Pairs left{""};
    left.write("(");
    left.key(keys::right);
    left.key(keys::left);
    left.write("x");
    left.key(keys::right);
    left.write(")");
    CHECK(left.doc.text() == "(x))");   // the caret had left the pair: this one is typed
}

TEST_CASE("Backspace in a pair just opened takes both; with something inside, or after a move, one") {
    Pairs r{"x"};
    r.write("([");
    r.key(keys::backspace);
    CHECK(r.doc.text() == "x()");
    r.key(keys::backspace);
    CHECK(r.doc.text() == "x");
    r.write("(a");
    r.key(keys::backspace);
    r.key(keys::backspace);
    CHECK(r.doc.text() == "x");
    Pairs there{"x()"};
    there.ed.set_caret({0, 2});
    there.key(keys::backspace);
    CHECK(there.doc.text() == "x)");
}

TEST_CASE("quotes are closed where one opens: not in a word, after a backslash, in a comment, or to end a string") {
    const auto after = [](std::string line, std::string_view typed, std::string language = "python") {
        Pairs r{std::move(line), std::move(language)};
        r.write(typed);
        return r.doc.text();
    };
    CHECK(after("x = ", "'a'") == "x = 'a'");
    CHECK(after("", "\"a.\"") == "\"a.\"");
    CHECK(after("", "f\"") == "f\"\"");
    CHECK(after("", "rb'") == "rb''");
    CHECK(after("", "xf'") == "xf'");
    CHECK(after("don", "'t") == "don't");
    CHECK(after("s = \"a.", "\"") == "s = \"a.\"");   // the first one was there before
    CHECK(after("s = \"\\", "\"") == "s = \"\\\"");
    CHECK(after("# say ", "\"") == "# say \"");
    CHECK(after("", "\"\"\"") == "\"\"\"");          // Python's three quotes
    CHECK(after("n = 1", "'000", "cpp") == "n = 1'000");
}

TEST_CASE("a bracket or a quote typed over a selection goes around it, which stays selected") {
    Pairs r{"a word\nmore"};
    r.ed.set_caret({0, 6});
    r.ed.set_caret({0, 2}, true);
    r.type("(");
    r.type("\"");
    CHECK(r.doc.text() == "a (\"word\")\nmore");
    CHECK(r.ed.selected_text() == "word");
    CHECK(r.ed.caret() < r.ed.anchor());
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "a (word)\nmore");
    r.key(keys::a, mods::ctrl);
    r.type("{");
    CHECK(r.doc.text() == "{a (word)\nmore}");
    CHECK(r.ed.selected_text() == "a (word)\nmore");
    r.type("x");
    CHECK(r.doc.text() == "{x}");
}

TEST_CASE("Enter in a pair just opened, one undo for the pair, and a document that wants none") {
    Pairs r{"f() "};
    r.write("{");
    r.key(keys::enter);
    r.write("x}");
    CHECK(r.doc.text() == "f() {\n    x}\n}");   // on another line: the user's own
    Pairs undone{"f "};
    undone.write("(");
    undone.key(keys::z, mods::ctrl);
    CHECK(undone.doc.text() == "f ");
    Pairs off{""};
    off.doc.set_close_pairs(false);
    off.write("(\"");
    CHECK(off.doc.text() == "(\"");
}

TEST_CASE("a paste of one bracket stays one, and a read-only editor takes none") {
    Pairs r{""};
    r.ed.handle(input::Paste{"("}, &r.clip);
    CHECK(r.doc.text() == "(");
    Rig shown{"a", {.read_only = true, .close_pairs = true}};
    shown.type("(");
    CHECK(shown.doc.text() == "a");
}

namespace {
// What Enter makes of a page, the caret at its end.
std::string after_enter(std::string text, std::string language = "markdown") {
    Pairs r{std::move(text), std::move(language)};
    r.key(keys::enter);
    return r.doc.text();
}
}

TEST_CASE("Enter in a Markdown list or quote goes on with it, and leaves it when nothing is written") {
    CHECK(after_enter("- a") == "- a\n- ");
    CHECK(after_enter("  * a", "Markdown") == "  * a\n  * ");
    CHECK(after_enter("9. a") == "9. a\n10. ");
    CHECK(after_enter("1)  a") == "1)  a\n2)  ");
    CHECK(after_enter("- [x] a") == "- [x] a\n- [ ] ");
    CHECK(after_enter("> a") == "> a\n> ");
    CHECK(after_enter("> - a") == "> - a\n> - ");
    CHECK(after_enter("- a\n- ") == "- a\n");
    CHECK(after_enter("- [ ] ") == "");
    CHECK(after_enter("> ") == "");
    for (const char* none : {"a", "-a", "- - -", "***", "1.5", "```\n- a", "2025"}) CHECK(after_enter(none) == std::string(none) + "\n");
    CHECK(after_enter("```\n- a\n```\n- b") == "```\n- a\n```\n- b\n- ");
    CHECK(after_enter("- a", "cpp") == "- a\n");
}

TEST_CASE("Enter in the middle of an item parts it, before its mark it is a line's end") {
    Pairs r{"- one two", "markdown"};
    r.ed.set_caret({0, 6});
    r.key(keys::enter);
    CHECK(r.doc.text() == "- one \n- two");
    r.ed.set_caret({0, 0});
    r.key(keys::enter);
    CHECK(r.doc.text() == "\n- one \n- two");
}

TEST_CASE("Tab at an item with nothing written in it puts it under the one above") {
    Pairs r{"- a\n- ", "markdown"};
    r.key(keys::tab);
    CHECK(r.doc.text() == "- a\n    - ");
    r.write("b");
    r.key(keys::tab);
    CHECK(r.doc.text().starts_with("- a\n    - b "));
    r.key(keys::tab, mods::shift);
    CHECK(r.doc.text().starts_with("- a\n- b"));
}

TEST_CASE("an address pasted on words makes them a link, and a star or a backquote goes around them") {
    const auto pasted = [](std::string text, std::string address, std::string language = "markdown") {
        Pairs r{std::move(text), std::move(language)};
        r.key(keys::a, mods::ctrl);
        r.ed.handle(input::Paste{std::move(address)}, &r.clip);
        return r.doc.text();
    };
    CHECK(pasted("the page", "https://a.org/b") == "[the page](https://a.org/b)");
    CHECK(pasted("it", "https://a.org/b_(c)") == "[it](<https://a.org/b_(c)>)");
    CHECK(pasted("https://b.org", "https://a.org") == "https://a.org");
    CHECK(pasted("a\nb", "https://a.org") == "https://a.org");
    CHECK(pasted("it", "see https://a.org") == "see https://a.org");
    CHECK(pasted("it", "https://a.org", "python") == "https://a.org");
    Pairs r{"bold", "markdown"};
    r.key(keys::a, mods::ctrl);
    r.write("**`");
    CHECK(r.doc.text() == "**`bold`**");
    Pairs code{"bold", "cpp"};
    code.key(keys::a, mods::ctrl);
    code.write("*");
    CHECK(code.doc.text() == "*");
}

TEST_CASE("a picture pasted goes to the document's handler, which a read-only editor does not ask") {
    Pairs r{"a", "markdown"};
    const input::PasteImage png{"image/png", {1, 2, 3}};
    CHECK_FALSE(r.ed.handle(png, &r.clip));
    std::string told;
    r.doc.set_paste_image([&](const input::PasteImage& image) { told = image.mime + std::to_string(image.data.size()); });
    CHECK(r.ed.handle(png, &r.clip));
    CHECK(told == "image/png3");
    CHECK(r.doc.text() == "a");
    Rig shown{"a", {.read_only = true}};
    shown.doc.set_paste_image([](const input::PasteImage&) { FAIL("asked"); });
    CHECK_FALSE(shown.ed.handle(png, &shown.clip));
}

TEST_CASE("Home goes to the first word, then to the line's start") {
    Code r{"    x"};
    r.key(keys::end);
    r.key(keys::home);
    CHECK(r.ed.caret() == Position{0, 4});
    r.key(keys::home);
    CHECK(r.ed.caret() == Position{0, 0});
    r.key(keys::home);
    CHECK(r.ed.caret() == Position{0, 4});
}

TEST_CASE("the document edits the lines selected in its editor; not in a read-only one") {
    Code r{"a = 1\nb = 2"};
    r.ed.set_caret({1, 3});
    r.doc.edit_lines(LineEdit::comment);
    CHECK(r.doc.text() == "a = 1\n# b = 2");
    CHECK(r.ed.caret() == Position{1, 5});
    r.doc.edit_lines(LineEdit::move_up);
    CHECK(r.doc.text() == "# b = 2\na = 1");
    Rig shown{"a", {.read_only = true}};
    shown.doc.edit_lines(LineEdit::remove);
    CHECK(shown.doc.text() == "a");
}

TEST_CASE("an edit made elsewhere leaves the caret inside the document") {
    Rig r{"a long line"};
    r.ed.set_caret({0, 11});
    r.doc.assign(Document{"ab"});
    r.type("c");
    CHECK(r.doc.text() == "abc");
}

// A peer's edit moves a caret below it with its line; one inside the changed blocks keeps its
// byte, clamped to the block now there.

TEST_CASE("a peer's edit above the caret moves it down with its line") {
    Rig r{"l0\nl1\nl2\nl3"};
    r.ed.set_caret({3, 1});
    r.doc.replace_from_peer({{0, 0}, {0, 0}}, "x\ny\n");
    CHECK(r.doc.text() == "x\ny\nl0\nl1\nl2\nl3");
    CHECK(r.ed.caret() == Position{5, 1});
}

TEST_CASE("a peer's edit that removes lines moves the caret up") {
    Rig r{"l0\nl1\nl2\nl3"};
    r.ed.set_caret({3, 1});
    r.doc.replace_from_peer({{0, 0}, {2, 0}}, "");   // the first two lines go
    CHECK(r.doc.text() == "l2\nl3");
    CHECK(r.ed.caret() == Position{1, 1});
}

TEST_CASE("a caret inside the block a peer changed keeps its byte, clamped") {
    Rig r{"aaa\nbbbb\nccc"};
    r.ed.set_caret({1, 4});
    r.doc.replace_from_peer({{1, 1}, {1, 4}}, "");   // the line shrinks to "b" under the caret
    CHECK(r.ed.caret() == Position{1, 1});
}

TEST_CASE("text put before the caret in its own line pushes it along, whole lines with it") {
    Rig r{"abc def"};
    r.ed.set_caret({0, 4});
    r.doc.replace({{0, 0}, {0, 0}}, "12");
    CHECK(r.ed.caret() == Position{0, 6});
    r.doc.replace({{0, 1}, {0, 3}}, "");
    CHECK(r.ed.caret() == Position{0, 4});
    r.doc.replace({{0, 0}, {0, 0}}, "new\nlines\n");
    CHECK(r.ed.caret() == Position{2, 4});
    r.doc.replace({{2, 5}, {2, 5}}, "after");
    CHECK(r.ed.caret() == Position{2, 4});
    r.doc.replace({{2, 4}, {2, 4}}, "here");   // before what another writes at the same place
    CHECK(r.ed.caret() == Position{2, 4});
    r.ed.set_caret({2, 0});
    r.doc.replace({{2, 0}, {2, 0}}, "above\n");
    CHECK(r.ed.caret() == Position{3, 0});
}

// What a peer's presence reads: {anchor, caret}, in the order they stand, so a selection made
// backwards keeps its direction.
TEST_CASE("moving the caret and selecting publish {anchor, caret}") {
    Rig r{"hello world"};
    core::Field<Range> published;
    r.ed.publish_caret(published);
    CHECK(published.get() == Range{{0, 0}, {0, 0}});

    r.ed.set_caret({0, 5});
    CHECK(published.get() == Range{{0, 5}, {0, 5}});

    r.ed.set_caret({0, 8}, true);
    CHECK(published.get() == Range{{0, 5}, {0, 8}});

    r.ed.set_caret({0, 1}, true);
    CHECK(published.get() == Range{{0, 5}, {0, 1}});   // anchor after caret: still news of both

    r.key(keys::end);   // a move by key publishes too, and drops the selection
    CHECK(published.get() == Range{{0, 11}, {0, 11}});

    r.type("!");
    CHECK(r.doc.text() == "hello world!");
    CHECK(published.get() == Range{{0, 12}, {0, 12}});
}

// --- In a window: vb.text_editor(doc) -------------------------------------------------------

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

namespace {
struct Notes {
    Document doc{"first line\nsecond line"};
    void view(app::ViewBuilder& vb) { vb.text_editor(doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}); }
};

int carets(const render::SceneSnapshot& snap, const ui::Theme& t) {
    int n = 0;
    for (const auto& dl : snap.draw_lists)
        for (const auto& c : dl->commands)
            if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == t.cursor && r->rect.extent.w.raw() == 2.f) ++n;
    return n;
}
} // namespace

TEST_CASE("vb.text_editor: a click focuses it, keys and text edit the document, the caret shows when focused") {
    Notes notes;
    app::WidgetTree tree{notes};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    CHECK(carets(*snap, tree.theme()) == 0);

    app::widget_detail::route_event(tree, snap.get(), input::MouseButton{core::Point{core::X{60}, core::Y{25}}, input::buttons::left, true});
    app::widget_detail::route_event(tree, snap.get(), input::MouseButton{core::Point{core::X{60}, core::Y{25}}, input::buttons::left, false});
    app::widget_detail::route_event(tree, snap.get(), input::TextInput{"X"});
    app::widget_detail::route_event(tree, snap.get(), KeyPress{keys::enter, 0});
    CHECK(notes.doc.text() == "first line\nsecondX\n line");
    snap = tree.build_snapshot(400, 300, ++version);
    CHECK(carets(*snap, tree.theme()) == 1);

    app::widget_detail::route_event(tree, snap.get(), KeyPress{keys::z, mods::ctrl});
    CHECK(notes.doc.text() == "first line\nsecondX line");
}

// --- Bound to a crdt::Doc: Ctrl+Z is the shared history's ------------------------------------

#ifdef PRISM_HAS_CRDT
#include <prism/crdt/doc.hpp>

#include <cstddef>
#include <span>

namespace {

// Two replicas of one shared text, both ways; the editor shows the first.
struct Bound {
    Document text_a;
    Document text_b;
    crdt::Doc a;
    crdt::Doc b;
    core::Connection to_b;
    core::Connection to_a;
    Editor ed;
    Copied clip;

    Bound() : ed{text_a, EditorOptions{.view = {.family = render::FontRole::Mono, .padding = 0}}} {
        a.bind_text("text", text_a);
        b.bind_text("text", text_b);
        to_b = a.on_update().connect([this](std::span<const std::byte> update) { b.apply_update(update); });
        to_a = b.on_update().connect([this](std::span<const std::byte> update) { a.apply_update(update); });
        draw();
    }

    void draw() {
        render::DrawList dl;
        ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
    }
    void key(int32_t k, uint16_t m = 0) { ed.handle(KeyPress{k, m}, &clip); draw(); }
    void type(std::string_view s) { ed.handle(input::TextInput{std::string(s)}, &clip); draw(); }
};

} // namespace

TEST_CASE("Ctrl+Z in an editor bound to a Doc undoes this peer's edit, and leaves the peer's") {
    Bound r;
    r.type("a");                            // this peer types "a"
    r.text_b.insert(r.text_b.end(), "b");   // the peer types "b" after it
    REQUIRE(r.text_a.text() == "ab");
    REQUIRE(r.text_b.text() == "ab");

    r.key(keys::z, mods::ctrl);
    CHECK(r.text_a.text() == "b");
    CHECK(r.text_b.text() == "b");
    CHECK(r.ed.caret() == Position{0, 0});   // where the undone "a" was

    r.key(keys::z, mods::ctrl | mods::shift);
    CHECK(r.text_a.text() == "ab");
    CHECK(r.text_b.text() == "ab");
}
#endif

TEST_CASE("a caret in dropped lines moves to the first line; one below shifts up") {
    Rig r{"0000\n1111\n2222\n3333\n4444\n5555\n6666\n7777\n8888\n9999\n1010\n1111"};
    r.ed.set_caret({10, 3});
    r.ed.set_caret({3, 2}, true);   // anchor on block 10, caret on block 3
    r.doc.append({{"new", {}}}, 8);   // 13 blocks: five drop from the top
    REQUIRE(r.doc.size() == 8);
    CHECK(r.ed.caret() == Position{0, 0});
    CHECK(r.ed.anchor() == Position{5, 3});
}

namespace {
// "see a.c:1 now": a link over "a.c:1" (bytes 4 to 9, so x 40 to 90 on the first row).
struct LinkRig : Rig {
    std::vector<std::string> clicked;
    LinkRig(bool with_slot = true) : Rig{"see a.c:1 now", {.view = {.family = render::FontRole::Mono, .padding = 0}, .read_only = true}} {
        doc.style({{0, 4}, {0, 9}}, Style::link, "a.c:1");
        if (with_slot) doc.set_link_click([this](const Document&, const std::string& t) { clicked.push_back(t); });
        draw();
    }
    void mouse(float x, float y, bool pressed) {
        ed.handle(input::MouseButton{{core::X{x}, core::Y{y}}, input::buttons::left, pressed}, &clip);
    }
    void move(float x, float y) {
        ed.handle(input::MouseMove{{core::X{x}, core::Y{y}}, input::buttons::left_mask}, &clip);
    }
};
} // namespace

TEST_CASE("a click on a link calls link_click with its target") {
    LinkRig r;
    r.click(60, 10);
    REQUIRE(r.clicked.size() == 1);
    CHECK(r.clicked[0] == "a.c:1");
    CHECK(r.ed.caret() == Position{0, 0});
    r.click(10, 10);   // plain text is not a link
    CHECK(r.clicked.size() == 1);
}

TEST_CASE("a drag starting on a link selects and calls nothing") {
    LinkRig r;
    r.mouse(50, 10, true);
    r.move(120, 10);
    r.mouse(120, 10, false);
    CHECK(r.clicked.empty());
    CHECK(r.ed.selection() == Range{{0, 5}, {0, 12}});
}

TEST_CASE("a press on a link whose release was lost does not steer the next drag") {
    LinkRig r;
    r.mouse(60, 10, true);
    r.mouse(10, 10, true);
    r.move(25, 10);
    r.mouse(25, 10, false);
    CHECK(r.clicked.empty());
    CHECK(r.ed.selection() == Range{{0, 1}, {0, 2}});
}

TEST_CASE("a shift click on a link extends the selection and calls nothing") {
    LinkRig r;
    r.click(10, 10);
    r.click(60, 10, 1, mods::shift);
    CHECK(r.clicked.empty());
    CHECK(r.ed.selection() == Range{{0, 1}, {0, 6}});
}

TEST_CASE("a ctrl click on a link follows it too, once, and leaves the caret") {
    LinkRig r;
    r.click(60, 10, 1, mods::ctrl);
    CHECK(r.clicked == std::vector<std::string>{"a.c:1"});
    CHECK(r.ed.caret() == Position{0, 0});
}

TEST_CASE("a press on a link released far away selects and calls nothing") {
    LinkRig r;
    r.mouse(50, 10, true);
    r.mouse(120, 10, false);
    CHECK(r.clicked.empty());
    CHECK(r.ed.selection() == Range{{0, 5}, {0, 12}});
}

TEST_CASE("a double click on a link selects the word and calls nothing") {
    LinkRig r;
    r.click(60, 10, 2);
    CHECK(r.clicked.empty());
    CHECK(r.ed.selected_text() == "c");
}

TEST_CASE("a link callback may clear the document") {
    LinkRig r{false};
    r.doc.set_link_click([&r](const Document&, const std::string& t) {
        r.clicked.push_back(t);
        r.doc.clear();
    });
    r.click(60, 10);
    CHECK(r.clicked.size() == 1);
    CHECK(r.doc.text().empty());
    r.click(10, 10);
    CHECK(r.clicked.size() == 1);
}

TEST_CASE("without link_click a link click places the caret") {
    LinkRig r{false};
    r.click(60, 10);
    CHECK(r.ed.caret() == Position{0, 6});
}

TEST_CASE("the pointer is a hand over a link, and only with link_click set") {
    LinkRig r;
    r.ed.handle(input::MouseMove{{core::X{60}, core::Y{10}}}, &r.clip);
    CHECK(r.ed.cursor() == ui::CursorShape::Pointer);
    r.ed.handle(input::MouseMove{{core::X{10}, core::Y{10}}}, &r.clip);
    CHECK(r.ed.cursor() == ui::CursorShape::Text);
    LinkRig plain{false};
    plain.ed.handle(input::MouseMove{{core::X{60}, core::Y{10}}}, &plain.clip);
    CHECK(plain.ed.cursor() == ui::CursorShape::Text);
}

// ---- The find bar ----

namespace {
constexpr uint16_t alt = mods::alt;
EditorOptions log_options() {
    return {.view = {.family = render::FontRole::Mono, .padding = 0, .follow_tail = true}, .read_only = true};
}
} // namespace

TEST_CASE("Ctrl+F then typing finds the matches and selects the first one after the caret") {
    Rig r{"ab x\nab ab\nzz"};
    r.ed.set_caret({0, 1});
    r.key(keys::f, mods::ctrl);
    REQUIRE(r.ed.find_bar().has_value());
    r.type("ab");
    CHECK(r.ed.find_bar()->matches.size() == 3);
    CHECK(r.ed.selection() == Range{{1, 0}, {1, 2}});
    CHECK(r.doc.text() == "ab x\nab ab\nzz");
    CHECK(r.ed.view.marks->highlights.size() == 3);
}

TEST_CASE("Enter and Shift+Enter step through the matches and wrap") {
    Rig r{"ab\nab\nab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    CHECK(r.ed.selection() == Range{{0, 0}, {0, 2}});
    r.key(keys::enter);
    CHECK(r.ed.selection() == Range{{1, 0}, {1, 2}});
    r.key(keys::enter);
    r.key(keys::enter);
    CHECK(r.ed.selection() == Range{{0, 0}, {0, 2}});
    r.key(keys::enter, mods::shift);
    CHECK(r.ed.selection() == Range{{2, 0}, {2, 2}});
}

TEST_CASE("Escape closes the bar, keeps the match selected, and typing goes to the document") {
    Rig r{"xx ab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    r.key(keys::escape);
    CHECK_FALSE(r.ed.find_bar().has_value());
    CHECK(r.ed.selection() == Range{{0, 3}, {0, 5}});
    r.type("Q");
    CHECK(r.doc.text() == "xx Q");
}

TEST_CASE("Ctrl+H shows the replace row, except in a read-only editor") {
    Rig r{"ab"};
    r.key(keys::h, mods::ctrl);
    CHECK(r.ed.find_bar()->replacing);
    Rig ro{"ab", {.view = {.family = render::FontRole::Mono, .padding = 0}, .read_only = true}};
    ro.key(keys::h, mods::ctrl);
    REQUIRE(ro.ed.find_bar().has_value());
    CHECK_FALSE(ro.ed.find_bar()->replacing);
}

TEST_CASE("a one-line selection becomes the query; else the last query comes back") {
    Rig r{"foo bar foo"};
    r.ed.set_caret({0, 0});
    r.ed.set_caret({0, 3}, true);
    r.key(keys::f, mods::ctrl);
    CHECK(r.ed.find_bar()->query.text == "foo");
    CHECK(r.ed.find_bar()->matches.size() == 2);
    r.key(keys::escape);
    r.ed.set_caret({0, 5});
    r.key(keys::f, mods::ctrl);
    CHECK(r.ed.find_bar()->query.text == "foo");
}

TEST_CASE("Ctrl+Z from the text undoes while the bar is open") {
    Rig r{"ab"};
    r.ed.set_caret({0, 2});
    r.type("c");
    r.key(keys::f, mods::ctrl);
    r.ed.focus_find(FindBar::Focus::text);
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "ab");
    CHECK(r.ed.find_bar().has_value());
}

TEST_CASE("a log with the bar open: appended lines add matches, the current one stays") {
    Rig r{"ab\nzz", log_options()};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    REQUIRE(r.ed.find_bar()->current == 0);
    r.doc.append({AnsiLine{"ab", {}}, AnsiLine{"ab", {}}});
    CHECK(r.ed.find_bar()->matches.size() == 3);
    CHECK(r.ed.find_bar()->current == 0);
    CHECK(r.ed.selection() == Range{{0, 0}, {0, 2}});
    r.doc.clear();
    CHECK(r.ed.find_bar()->matches.empty());
    CHECK_FALSE(r.ed.find_bar()->current.has_value());
}

TEST_CASE("an empty query: Enter does nothing") {
    Rig r{"ab"};
    r.ed.set_caret({0, 1});
    r.key(keys::f, mods::ctrl);
    r.key(keys::enter);
    CHECK(r.ed.caret() == Position{0, 1});
    CHECK(r.ed.find_bar()->matches.empty());
}

TEST_CASE("Alt+Z turns fuzzy on, and Ctrl+Alt+Enter then replaces nothing") {
    Rig r{"abc abc"};
    r.key(keys::h, mods::ctrl);
    r.type("ac");
    r.key(keys::tab);
    r.type("X");
    r.key(keys::z, alt);
    CHECK(r.ed.find_bar()->options.fuzzy);
    r.key(keys::enter, mods::ctrl | alt);
    CHECK(r.doc.text() == "abc abc");
}

TEST_CASE("Ctrl+F, Alt+Z and a typo: the bar counts the matches of the word meant") {
    Rig r{"function a() {}\nint x = function_b();\nreturn 0;"};
    r.key(keys::f, mods::ctrl);
    r.key(keys::z, alt);
    r.type("funcion");
    CHECK(r.ed.find_bar()->matches.size() == 2);
}

TEST_CASE("replace one and replace all, from the keyboard") {
    Rig r{"ab ab ab"};
    r.key(keys::h, mods::ctrl);
    r.type("ab");
    r.key(keys::tab);
    r.type("Z");
    r.key('1', mods::ctrl | mods::shift);
    CHECK(r.doc.text() == "Z ab ab");
    r.key(keys::enter, mods::ctrl | alt);
    CHECK(r.doc.text() == "Z Z Z");
}

TEST_CASE("Alt+C and Alt+W toggle case and whole word; F3 steps from the text") {
    Rig r{"Ab ab abc"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    CHECK(r.ed.find_bar()->matches.size() == 3);
    r.key(keys::w, alt);
    CHECK(r.ed.find_bar()->matches.size() == 2);
    r.key(keys::c, alt);
    CHECK(r.ed.find_bar()->matches.size() == 1);
    r.key(keys::c, alt);
    r.ed.focus_find(FindBar::Focus::text);
    r.key(keys::f3);
    CHECK(r.ed.selection() == Range{{0, 0}, {0, 2}});
    r.key(keys::f3, mods::shift);
    CHECK(r.ed.selection() == Range{{0, 3}, {0, 5}});
}

TEST_CASE("the query box edits like a line: Backspace and arrows") {
    Rig r{"abc"};
    r.key(keys::f, mods::ctrl);
    r.type("abx");
    r.key(keys::backspace);
    CHECK(r.ed.find_bar()->query.text == "ab");
    CHECK(r.ed.find_bar()->matches.size() == 1);
}

TEST_CASE("the toggles, the replacement and the replace row persist when the bar is reopened") {
    Rig r{"Ab ab"};
    r.key(keys::h, mods::ctrl);
    r.type("ab");
    r.key(keys::tab);
    r.type("Z");
    r.key(keys::w, alt);
    r.key(keys::c, alt);
    r.key(keys::escape);
    r.key(keys::f, mods::ctrl);
    const auto& bar = *r.ed.find_bar();
    CHECK(bar.options.whole_word);
    CHECK(bar.options.case_sensitive);
    CHECK(bar.replacement.text == "Z");
    CHECK(bar.query.text == "ab");
    CHECK_FALSE(bar.replacing);
    r.key(keys::escape);
    r.key(keys::h, mods::ctrl);
    CHECK(r.ed.find_bar()->replacing);
}

TEST_CASE("a composition with a box focused stays out of the document") {
    Rig r{"caf\xC3\xA9 x"};
    r.key(keys::f, mods::ctrl);
    r.ed.handle(input::Composition{"e", 1, 0}, &r.clip);
    CHECK(r.ed.view.marks->preedit.empty());
    render::DrawList bar;
    r.ed.draw_find_bar(bar, core::Size{core::Width{400}, core::Height{105}}, theme);
    CHECK(std::ranges::any_of(bar.commands, [](const auto& c) {   // but shows in the box
        const auto* t = std::get_if<render::TextCmd>(&c);
        return t && t->text == "e";
    }));
    r.type("\xC3\xA9");
    CHECK(r.ed.find_bar()->query.text == "\xC3\xA9");
    CHECK(r.doc.text() == "caf\xC3\xA9 x");
    CHECK(r.ed.view.marks->preedit.empty());
    CHECK(r.ed.find_bar()->matches.size() == 1);
    CHECK(r.ed.selection() == Range{{0, 3}, {0, 5}});
}

// ---- Drawing the bar and its clicks ----

TEST_CASE("the bar sits 8 px from the top right corner, one row tall; two with the replace row") {
    Rig r{"ab"};
    r.key(keys::f, mods::ctrl);
    const core::Rect one = r.ed.find_bar_rect();
    CHECK(one.origin.y.raw() == 8.f);
    CHECK(one.origin.x.raw() + one.extent.w.raw() == 400.f - 8.f);
    CHECK(one.extent.h.raw() > r.ed.completion_row_height());
    r.key(keys::h, mods::ctrl);
    CHECK(r.ed.find_bar_rect().extent.h.raw() > one.extent.h.raw() + r.ed.completion_row_height());
    r.key(keys::escape);
    CHECK(r.ed.find_bar_rect().extent.w.raw() == 0.f);
}

TEST_CASE("with a minimap the bar stays left of it") {
    Rig r{"ab", {.view = {.family = render::FontRole::Mono, .padding = 0, .minimap = true}}};
    r.key(keys::f, mods::ctrl);
    const core::Rect bar = r.ed.find_bar_rect();
    CHECK(bar.origin.x.raw() + bar.extent.w.raw() <= r.ed.view.minimap_left() - 8.f + 0.01f);
}

TEST_CASE("clicking a toggle flips it and finds the matches again") {
    Rig r{"Ab ab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    CHECK(r.ed.find_bar()->matches.size() == 2);
    r.click_at(r.ed.find_part_rect(Editor::FindPart::case_sensitive));
    CHECK(r.ed.find_bar()->options.case_sensitive);
    CHECK(r.ed.find_bar()->matches.size() == 1);
    r.click_at(r.ed.find_part_rect(Editor::FindPart::whole_word));
    CHECK(r.ed.find_bar()->options.whole_word);
    r.click_at(r.ed.find_part_rect(Editor::FindPart::fuzzy));
    CHECK(r.ed.find_bar()->options.fuzzy);
    r.click_at(r.ed.find_part_rect(Editor::FindPart::fuzzy));
    CHECK_FALSE(r.ed.find_bar()->options.fuzzy);
}

TEST_CASE("clicking the arrows steps; the cross closes") {
    Rig r{"ab\nab\nab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    r.click_at(r.ed.find_part_rect(Editor::FindPart::next));
    CHECK(r.ed.selection() == Range{{1, 0}, {1, 2}});
    r.click_at(r.ed.find_part_rect(Editor::FindPart::previous));
    CHECK(r.ed.selection() == Range{{0, 0}, {0, 2}});
    r.click_at(r.ed.find_part_rect(Editor::FindPart::close));
    CHECK_FALSE(r.ed.find_bar().has_value());
}

TEST_CASE("a click in a box focuses it with the caret at the click; a click in the text keeps the bar open") {
    Rig r{"ab\nab"};
    r.key(keys::h, mods::ctrl);
    r.type("abc");
    const core::Rect box = r.ed.find_part_rect(Editor::FindPart::replacement);
    r.click(box.origin.x.raw() + 4.f + 10.f, box.origin.y.raw() + 5.f);
    CHECK(r.ed.find_bar()->focus == FindBar::Focus::replacement);
    r.type("Z");
    CHECK(r.ed.find_bar()->replacement.text == "Z");
    const core::Rect q = r.ed.find_part_rect(Editor::FindPart::query);
    r.click(q.origin.x.raw() + 4.f + 20.f, q.origin.y.raw() + 5.f);
    CHECK(r.ed.find_bar()->focus == FindBar::Focus::query);
    CHECK(r.ed.find_bar()->query.cursor == 2);
    r.click(30.f, 80.f);
    CHECK(r.ed.find_bar().has_value());
    CHECK(r.ed.find_bar()->focus == FindBar::Focus::text);
}

TEST_CASE("a press in the bar never reaches the text") {
    Rig r{"ab\nab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    const auto before = r.ed.selection();
    const core::Rect bar = r.ed.find_bar_rect();
    r.click(bar.origin.x.raw() + 1.f, bar.origin.y.raw() + 1.f);
    CHECK(r.ed.selection() == before);
    CHECK(r.ed.find_bar().has_value());
}

TEST_CASE("the replace buttons replace one and all; they do nothing while fuzzy") {
    Rig r{"ab ab"};
    r.key(keys::h, mods::ctrl);
    r.type("ab");
    r.key(keys::tab);
    r.type("X");
    r.click_at(r.ed.find_part_rect(Editor::FindPart::replace_one));
    CHECK(r.doc.text() == "X ab");
    r.click_at(r.ed.find_part_rect(Editor::FindPart::replace_all));
    CHECK(r.doc.text() == "X X");
    r.click_at(r.ed.find_part_rect(Editor::FindPart::fuzzy));
    r.click_at(r.ed.find_part_rect(Editor::FindPart::replace_all));
    CHECK(r.doc.text() == "X X");
}

TEST_CASE("the bar's boxes show the query and the replacement; the count says where the match is") {
    Rig r{"ab ab"};
    r.key(keys::h, mods::ctrl);
    r.type("ab");
    render::DrawList dl;
    r.ed.draw_find_bar(dl, core::Size{core::Width{480}, core::Height{105}}, theme);
    bool query = false, count = false;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c)) {
            query = query || t->text == "ab";
            count = count || t->text == "1 of 2";
        }
    CHECK(query);
    CHECK(count);
}

// ---- The bar in a narrow view ----

namespace {
struct Narrow {
    Document doc{"ab"};
    Editor ed;
    explicit Narrow(float width, bool replacing, bool minimap = false)
        : ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .minimap = minimap}}} {
        ed.open_find("ab", replacing);
        render::DrawList dl;
        const core::Size size{core::Width{width}, core::Height{105}};
        ed.view.draw(dl, size, theme);
        ed.draw_find_bar(dl, size, theme);
    }
    bool shown(Editor::FindPart p) const { return ed.find_part_rect(p).extent.w.raw() > 0.f; }
    float right_of(Editor::FindPart p) const { const auto r = ed.find_part_rect(p); return r.origin.x.raw() + r.extent.w.raw(); }
    float left_of(Editor::FindPart p) const { return ed.find_part_rect(p).origin.x.raw(); }
};
using Part = Editor::FindPart;
} // namespace

TEST_CASE("a wide view shows every part of the first row") {
    Narrow n{600.f, false};
    for (auto p : {Part::query, Part::case_sensitive, Part::whole_word, Part::fuzzy, Part::count, Part::previous, Part::next, Part::close})
        CHECK(n.shown(p));
}

TEST_CASE("as the view narrows, the count goes first, then the toggles; the arrows and the cross stay inside") {
    Narrow mid{300.f, false};
    CHECK_FALSE(mid.shown(Part::count));
    CHECK(mid.shown(Part::case_sensitive));
    CHECK(mid.right_of(Part::close) <= 300.f - 8.f);
    CHECK(mid.left_of(Part::query) >= 0.f);
    Narrow small{180.f, false};
    CHECK_FALSE(small.shown(Part::case_sensitive));
    CHECK(small.shown(Part::query));
    CHECK(small.right_of(Part::close) <= 180.f - 8.f);
    Narrow tiny{120.f, false};
    for (auto p : {Part::previous, Part::next, Part::close}) {
        CHECK(tiny.shown(p));
        CHECK(tiny.left_of(p) >= 0.f);
        CHECK(tiny.right_of(p) <= 120.f - 8.f);
    }
    CHECK(tiny.ed.find_bar_rect().origin.x.raw() >= 0.f);
}

TEST_CASE("the replace row keeps its buttons inside a narrow view; its box shrinks") {
    for (float w : {600.f, 300.f, 180.f}) {
        Narrow n{w, true};
        INFO("width " << w);
        CHECK(n.shown(Part::replace_one));
        CHECK(n.shown(Part::replace_all));
        CHECK(n.right_of(Part::replace_all) <= w - 8.f);
        CHECK(n.left_of(Part::replacement) >= 0.f);
        CHECK(n.ed.find_bar_rect().origin.x.raw() + n.ed.find_bar_rect().extent.w.raw() <= w - 8.f + 0.01f);
    }
}

TEST_CASE("beside a minimap the bar stays left of it; with no room there it takes the view's width") {
    Narrow wide{600.f, false, true};
    CHECK(wide.right_of(Part::close) <= wide.ed.view.minimap_left() - 8.f + 0.01f);
    Narrow squeezed{180.f, false, true};
    CHECK(squeezed.right_of(Part::close) <= 180.f - 8.f);
}

TEST_CASE("pressing in the bar closes the completion list") {
    Rig r{"abcdef ab", {.view = {.family = render::FontRole::Mono, .padding = 0}, .complete = from_list({"abcdef"})}};
    r.ed.set_caret({0, 9});
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    r.ed.focus_find(FindBar::Focus::text);
    r.ed.set_caret({0, 9});
    r.key(keys::space, mods::ctrl);
    REQUIRE(r.ed.completing().has_value());
    r.click_at(r.ed.find_part_rect(Editor::FindPart::next));
    CHECK_FALSE(r.ed.completing().has_value());
}

TEST_CASE("the document opens and steps the find bar of the editor last used, else the first") {
    Document doc{"a b\nb c b"};
    Editor first{doc}, second{doc};
    doc.open_find("b");
    CHECK(first.find_bar().has_value());
    CHECK_FALSE(second.find_bar().has_value());
    second.handle(KeyPress{keys::right, 0}, nullptr);
    doc.open_find("c");
    CHECK(second.find_bar().has_value());
    CHECK(second.find_bar()->query.text == "c");
}

TEST_CASE("step_find opens a closed bar with the last query and walks the matches") {
    Document doc{"a b\nb c b"};
    Editor ed{doc};
    ed.open_find("b");
    ed.close_find();
    doc.step_find(1);
    REQUIRE(ed.find_bar().has_value());
    CHECK(ed.find_bar()->query.text == "b");
    CHECK(ed.selection().begin == Position{1, 0});
    doc.step_find(-1);
    CHECK(ed.selection().begin == Position{0, 2});
}

TEST_CASE("set_find_options sets the toggles a closed bar opens with") {
    Document doc{"get_widget"};
    Editor ed{doc};
    ed.set_find_options({.case_sensitive = false, .fuzzy = true});
    ed.open_find("widgat");
    CHECK(ed.find_bar()->options.fuzzy);
    CHECK(ed.find_bar()->matches.size() == 1);
}

// ---- The final review's fixes ----

TEST_CASE("step_find on a closed bar lands on the first match at or after the caret, not the next") {
    Document doc{"foo x\nfoo y\nfoo z"};
    Editor ed{doc};
    ed.open_find("foo");
    ed.close_find();
    ed.set_caret({0, 0});
    ed.step_find(1);
    CHECK(ed.selection() == Range{{0, 0}, {0, 3}});
}

TEST_CASE("step_find on a closed bar with a match selected steps to the next one") {
    Document doc{"foo x\nfoo y\nfoo z"};
    Editor ed{doc};
    ed.open_find("foo");
    ed.close_find();
    ed.step_find(1);
    CHECK(ed.selection() == Range{{1, 0}, {1, 3}});
}

TEST_CASE("a capped log that drops lines from the top keeps the current match on its text") {
    using Lines = std::vector<AnsiLine>;
    Document doc;
    Editor ed{doc, log_options()};
    doc.append(Lines{{"a", {}}, {"foo 1", {}}, {"b", {}}, {"foo 2", {}}, {"foo 3", {}}}, 5);
    ed.open_find("foo");
    ed.step_find(1);
    REQUIRE(ed.selection().begin == Position{3, 0});
    doc.append(Lines{{"c", {}}, {"d", {}}}, 5);
    REQUIRE(ed.selection().begin == Position{1, 0});
    const auto& bar = *ed.find_bar();
    REQUIRE(bar.current.has_value());
    CHECK(bar.matches[*bar.current].begin == Position{1, 0});
    CHECK(count_label(bar) == "1 of 2");
}

TEST_CASE("the bar does not cover the match a step reveals") {
    std::string text;
    for (int i = 0; i < 30; ++i) text += (i == 10 ? std::string(30, '.') + "zz" : std::string(5, '.')) + "\n";
    Rig r{text};
    r.key(keys::f, mods::ctrl);
    r.ed.view.scroll = core::DY{210.f};   // line 10 is the first in sight
    r.type("zz");
    const core::Rect bar = r.ed.find_bar_rect();
    CHECK(r.ed.view.caret_rect(r.ed.caret()).origin.y.raw() >= bar.origin.y.raw() + bar.extent.h.raw() - 0.01f);
}

// ---- The find bar's deferred minors ----

namespace {
bool paints_box(const render::DrawList& dl, core::Rect r) {
    return std::ranges::any_of(dl.commands, [&](const render::DrawCmd& c) {
        const auto* f = std::get_if<render::FilledRect>(&c);
        const auto* o = std::get_if<render::RoundedRect>(&c);
        return (f && f->rect == r) || (o && o->rect == r && o->thickness == 0.f);
    });
}

const render::TextCmd* text_cmd(const render::DrawList& dl, std::string_view text) {
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text) return t;
    return nullptr;
}

const render::TextCmd* text_cmd_in(const render::DrawList& dl, std::string_view text, core::Rect r) {
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text && r.contains(t->origin)) return t;
    return nullptr;
}

render::DrawList bar_drawn(Editor& ed) {
    render::DrawList dl;
    ed.draw_find_bar(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
    return dl;
}
} // namespace

TEST_CASE("Escape with the bar and a completion list open closes the list first") {
    Rig r{"abcdef ab", {.view = {.family = render::FontRole::Mono, .padding = 0}, .complete = from_list({"abcdef"})}};
    r.ed.set_caret({0, 9});
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    r.ed.focus_find(FindBar::Focus::text);
    r.ed.set_caret({0, 9});
    r.key(keys::space, mods::ctrl);
    REQUIRE(r.ed.completing().has_value());
    r.key(keys::escape);
    CHECK_FALSE(r.ed.completing().has_value());
    CHECK(r.ed.find_bar().has_value());
    r.key(keys::escape);
    CHECK_FALSE(r.ed.find_bar().has_value());
}

TEST_CASE("a click in a query scrolled to keep its caret in sight lands where the text is drawn") {
    Rig r{"x"};
    r.key(keys::f, mods::ctrl);
    r.type(std::string(40, 'a'));
    const core::Rect q = r.ed.find_part_rect(Part::query);
    const float scrolled = 10.f * 40.f - (q.extent.w.raw() - 8.f);   // 10 px a byte; the box's room is its width less both pads
    const float aimed = 10.f * 36.f - scrolled;                      // where the drawn text has its 36th byte's edge
    r.click(q.origin.x.raw() + 4.f + aimed, q.origin.y.raw() + 5.f);
    CHECK(r.ed.find_bar()->query.cursor == 36);
}

TEST_CASE("Ctrl+C and Ctrl+X in a box of the bar copy and cut its selection") {
    Rig r{"x"};
    r.key(keys::f, mods::ctrl);
    r.type("abc");
    r.key(keys::a, mods::ctrl);
    r.key(keys::c, mods::ctrl);
    CHECK(r.clip.text == "abc");
    CHECK(r.ed.find_bar()->query.text == "abc");
    r.clip.text.clear();
    r.key(keys::x, mods::ctrl);
    CHECK(r.clip.text == "abc");
    CHECK(r.ed.find_bar()->query.text.empty());
}

TEST_CASE("F3 steps from the caret when it left the current match") {
    Rig r{"ab\nab\nab\nab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    REQUIRE(r.ed.selection() == Range{{0, 0}, {0, 2}});
    r.click(11.f, 2.f * 21.f + 5.f);   // line 2, after its first letter
    REQUIRE(r.ed.caret() == Position{2, 1});
    r.key(keys::f3);
    CHECK(r.ed.selection() == Range{{3, 0}, {3, 2}});
    r.click(11.f, 2.f * 21.f + 5.f);
    r.key(keys::f3, mods::shift);
    CHECK(r.ed.selection() == Range{{2, 0}, {2, 2}});
}

TEST_CASE("the count's box is as wide as its label, and stays so while stepping") {
    std::string text;
    for (int i = 0; i < 12; ++i) text += "a\n";
    Rig r{text};
    r.width = 480.f;
    r.key(keys::f, mods::ctrl);
    r.type("a");
    const float first = r.ed.find_part_rect(Part::count).extent.w.raw();
    CHECK(first >= 10.f * static_cast<float>(count_label(*r.ed.find_bar()).size()) + 8.f);
    for (int i = 0; i < 11; ++i) r.key(keys::enter);
    REQUIRE(count_label(*r.ed.find_bar()) == "12 of 12");
    CHECK(r.ed.find_part_rect(Part::count).extent.w.raw() == first);
}

namespace {
struct HoverOverBar : Rig {
    core::Point over_box_and_link;   // the pointer on the query box, where a link also lies, on line 1
    explicit HoverOverBar() : Rig{"first\n" + std::string(50, 'x')} {
        doc.set_link_click([](const Document&, const std::string&) {});
        doc.set_hover([](const Document&, Position) { return std::string("tip"); });
        ed.open_find("zzz");
        draw();
        const core::Rect box = ed.find_part_rect(Part::query);
        over_box_and_link = {box.origin.x + core::DX{box.extent.w.raw() / 2.f}, core::Y{30}};
        const auto at = static_cast<std::size_t>(over_box_and_link.x.raw() / 10.f);
        doc.style({{1, at - 1}, {1, at + 2}}, Style::link, "a.c:1");
        draw();
    }
    void move_to(core::Point p) { ed.handle(input::MouseMove{p}, &clip); }
};
} // namespace

TEST_CASE("the pointer over the bar reaches no text: no link hand, no hover request") {
    HoverOverBar r;
    REQUIRE(r.ed.find_bar_rect().contains(r.over_box_and_link));
    r.move_to(r.over_box_and_link);
    CHECK(r.ed.cursor() == ui::CursorShape::Default);
    CHECK_FALSE(r.ed.hover_wake().has_value());
    r.move_to({core::X{5}, core::Y{30}});
    CHECK(r.ed.hover_wake().has_value());
    CHECK(r.ed.cursor() == ui::CursorShape::Text);
    r.ed.close_find();
    r.move_to(r.over_box_and_link);
    CHECK(r.ed.cursor() == ui::CursorShape::Pointer);   // the link was there all along
}

TEST_CASE("hovering a bar button shows its name and key") {
    struct Tip { Part part; std::string_view name, keys; };
    constexpr Tip tips[] = {
        {Part::case_sensitive, "Match case", "Alt+C"},       {Part::whole_word, "Whole word", "Alt+W"},
        {Part::fuzzy, "Fuzzy", "Alt+Z"},                     {Part::previous, "Previous match", "Shift+Enter"},
        {Part::next, "Next match", "Enter"},                 {Part::close, "Close", "Esc"},
        {Part::replace_one, "Replace", "Ctrl+Shift+1"},      {Part::replace_all, "Replace all", "Ctrl+Alt+Enter"}};
    Rig r{"ab ab"};
    r.ed.open_find("ab", true);
    r.draw();
    for (const auto& [part, name, keys] : tips) {
        const std::string tip = std::string{name} + " (" + ui::shortcut_text(*ui::parse_shortcut(keys)) + ")";
        const core::Rect rect = r.ed.find_part_rect(part);
        r.ed.handle(input::MouseMove{{rect.origin.x + core::DX{rect.extent.w.raw() / 2.f}, rect.origin.y + core::DY{5.f}}}, &r.clip);
        r.ed.hover_tick(std::chrono::steady_clock::now() + std::chrono::seconds(2));
        INFO(tip);
        CHECK(r.ed.hover_text() == tip);
        render::DrawList dl;
        r.ed.draw_hover(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
        CHECK(text_cmd(dl, tip));
    }
    r.ed.handle(input::MouseMove{{core::X{5}, core::Y{90}}}, &r.clip);
    CHECK(r.ed.hover_text().empty());
}

TEST_CASE("Replace and Replace all look disabled while fuzzy is on: muted text, no button fill") {
    Rig r{"ab ab"};
    r.ed.set_find_options({.case_sensitive = false, .fuzzy = true});
    r.ed.open_find("ab", true);
    r.draw();
    const auto dl = bar_drawn(r.ed);
    for (auto part : {Part::replace_one, Part::replace_all}) CHECK_FALSE(paints_box(dl, r.ed.find_part_rect(part)));
    CHECK(text_cmd_in(dl, "Replace", r.ed.find_part_rect(Part::replace_one))->color == theme.text_placeholder);
    CHECK(text_cmd_in(dl, "Replace all", r.ed.find_part_rect(Part::replace_all))->color == theme.text_placeholder);
    r.ed.set_find_options({.case_sensitive = false, .fuzzy = false});
    const auto live = bar_drawn(r.ed);
    CHECK(paints_box(live, r.ed.find_part_rect(Part::replace_one)));
    CHECK(text_cmd_in(live, "Replace", r.ed.find_part_rect(Part::replace_one))->color == theme.text);
}

TEST_CASE("the query's text sits at the same spot focused and idle") {
    Rig r{"ab"};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    const auto focused_dl = bar_drawn(r.ed);
    const auto focused = text_cmd(focused_dl, "ab");
    REQUIRE(focused);
    const core::Point where = focused->origin;
    r.ed.focus_find(FindBar::Focus::text);
    const auto idle_dl = bar_drawn(r.ed);
    const auto idle = text_cmd(idle_dl, "ab");
    REQUIRE(idle);
    CHECK(idle->origin.y.raw() == where.y.raw());
    CHECK(idle->origin.x.raw() == where.x.raw());
}

TEST_CASE("every match in sight is shaded, however many the document holds") {
    std::string text;
    for (int i = 0; i < 3000; ++i) text += "ab\n";
    Rig r{text};
    r.key(keys::f, mods::ctrl);
    r.type("ab");
    r.ed.view.scroll = core::DY{21.f * 2000.f};
    render::DrawList dl;
    r.ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
    std::size_t shaded = 0, lines = 0;
    for (const auto& c : dl.commands) {
        if (const auto* f = std::get_if<render::FilledRect>(&c); f && f->color == theme.text_match) ++shaded;
        if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "ab") ++lines;
    }
    CHECK(lines >= 5);
    CHECK(shaded == lines);
}

TEST_CASE("an editor made again on the same document finds its find bar as it was") {
    Document doc{"ab ab"};
    {
        Editor first{doc};
        first.open_find("ab", false);
        first.set_find_options({.case_sensitive = true, .whole_word = true});
    }
    Editor second{doc};
    REQUIRE(second.find_bar().has_value());
    CHECK(second.find_bar()->query.text == "ab");
    CHECK(second.find_bar()->options.case_sensitive);
    CHECK(second.find_bar()->matches.size() == 2);
}

TEST_CASE("a closed bar's query and toggles also survive the editor being made again") {
    Document doc{"get_widget"};
    {
        Editor first{doc};
        first.open_find("widgat");
        first.set_find_options({.case_sensitive = false, .fuzzy = true});
        first.close_find();
    }
    Editor second{doc};
    CHECK_FALSE(second.find_bar().has_value());
    second.open_find();
    CHECK(second.find_bar()->query.text == "widgat");
    CHECK(second.find_bar()->options.fuzzy);
}

TEST_CASE("Down from the line above a phantom goes to the next real line") {
    Rig r{"one\ntwo\nthree"};
    r.doc.set_phantom_lines({{1, PhantomKind::removed, {"gone", "too"}, 0}});
    r.draw();
    r.ed.set_caret({0, 1});
    r.key(keys::down);
    CHECK(r.ed.caret() == Position{1, 1});
    r.key(keys::up);
    CHECK(r.ed.caret() == Position{0, 1});
}

TEST_CASE("copy of a selection across phantoms holds only real text") {
    Rig r{"one\ntwo\nthree"};
    r.doc.set_phantom_lines({{1, PhantomKind::removed, {"gone"}, 0}, {2, PhantomKind::header, {"h"}, 1}});
    r.draw();
    r.key(keys::a, mods::ctrl);
    r.key(keys::c, mods::ctrl);
    CHECK(r.clip.text == "one\ntwo\nthree");
}

TEST_CASE("arrows go over a fold; Backspace and Delete against it open it and remove nothing") {
    Rig r{"a\nb\nc\nd\ne"};
    r.doc.set_folds({{1, 3}});
    r.draw();
    r.ed.set_caret({0, 1});
    r.key(keys::right);
    CHECK(r.ed.caret() == Position{4, 0});
    r.key(keys::up);
    CHECK(r.ed.caret().block == 0);
    CHECK(r.doc.folds().size() == 1);
    r.ed.set_caret({4, 0});
    r.key(keys::backspace);
    CHECK(r.doc.folds().empty());
    CHECK(r.doc.text() == "a\nb\nc\nd\ne");
    r.doc.set_folds({{1, 3}});
    r.ed.set_caret({0, 1});
    r.key(keys::delete_);
    CHECK(r.doc.folds().empty());
    CHECK(r.doc.text() == "a\nb\nc\nd\ne");
}

TEST_CASE("a press on a fold's row opens it and leaves the caret") {
    Rig r{"a\nb\nc\nd\ne"};
    r.doc.set_folds({{1, 3}});
    r.draw();
    r.click(5.f, 30.f);
    CHECK(r.doc.folds().empty());
    CHECK(r.ed.caret() == Position{0, 0});
}

TEST_CASE("an editor made on a document with its first lines folded leaves them so, and centres where it jumps") {
    Document doc{"a\nb\nc\nd\ne"};
    doc.set_folds({{0, 3}});
    doc.jump_to({{4, 0}, {4, 0}});
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    render::DrawList dl;
    ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
    CHECK(doc.folds().size() == 1);
    CHECK(ed.caret() == Position{4, 0});
}

TEST_CASE("a drop moves the caret to where it is, and does not click there") {
    Document doc{"one two"};
    int clicked = 0;
    doc.set_gutter_click([&](const Document&, std::size_t) { ++clicked; });
    const ui::Theme theme;   // outlives the editor, which keeps it
    Editor ed{doc, {.view = {.padding = 0, .line_numbers = true}}};
    render::DrawList dl;
    ed.view.draw(dl, core::Size{core::Width{400}, core::Height{100}}, theme);
    const auto at = ed.view.caret_rect({0, 4}).center();
    ed.handle(input::TextDrop{at, "x"}, nullptr);
    ed.handle(input::Paste{"x"}, nullptr);
    CHECK(doc.text() == "one xtwo");
    ed.handle(input::TextDrop{core::Point{core::X{2}, core::Y{5}}, "y"}, nullptr);   // on the gutter
    CHECK(clicked == 0);
}

namespace {
// Where `text` was drawn, in the frame the editor draws now.
std::optional<core::Point> drawn_at(Editor& ed, std::string_view text) {
    render::DrawList dl;
    ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text) return t->origin;
    return std::nullopt;
}
}

TEST_CASE("text being composed pushes what follows it along, and a click after it lands right") {
    Rig r{"one two"};
    r.ed.set_caret({0, 3});
    const auto whole = drawn_at(r.ed, "one two");
    REQUIRE(whole);
    r.ed.handle(input::Composition{"xyz", 3, 0}, &r.clip);
    const auto composed = drawn_at(r.ed, "xyz"), rest = drawn_at(r.ed, " two");
    REQUIRE(composed);
    REQUIRE(rest);
    CHECK(rest->x > composed->x);
    CHECK(r.ed.view.caret_rect({0, 7}).origin.x > rest->x);
    CHECK(r.ed.view.hit(r.ed.view.caret_rect({0, 7}).origin) == Position{0, 7});
    CHECK(r.ed.view.hit(core::Point{composed->x + core::DX{12.f}, composed->y}) == Position{0, 3});   // in it: the caret's place
    r.ed.handle(input::Composition{"", -1, -1}, &r.clip);
    CHECK(drawn_at(r.ed, "one two") == whole);
    CHECK(r.doc.text() == "one two");
}

TEST_CASE("a press opens and closes a section; a caret inside goes to the end of its first line") {
    Rig r{"head\n  a\n  b\nend"};
    r.doc.set_sections_by_indent(true);
    r.draw();
    r.ed.set_caret({2, 1});
    r.click(5.f, 5.f);
    CHECK(r.doc.sections()[0].closed);
    CHECK(r.ed.caret() == Position{0, 4});
    r.type("!");
    CHECK(r.doc.text() == "head!\n  a\n  b\nend");
    CHECK(r.doc.sections()[0].closed);
    r.key(keys::down);
    CHECK(r.ed.caret().block == 3);
    r.click(5.f, 5.f);
    CHECK_FALSE(r.doc.sections()[0].closed);
}

TEST_CASE("a press on a first line kept at the top goes to it") {
    std::string text = "def f():\n";
    for (int i = 0; i < 80; ++i) text += "    x\n";
    Rig r{text, {.view = {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}}};   // without, a press folds it
    r.doc.set_sections_by_indent(true);
    r.doc.set_kept_heads(3);
    r.draw();
    r.ed.view.scroll = core::DY{800.f};
    r.draw();
    REQUIRE(r.ed.view.kept_heads() == std::vector<std::size_t>{0});
    r.ed.handle(input::MouseButton{r.ed.view.caret_rect({40, 2}).origin, input::buttons::left, false}, &r.clip);   // a release alone moves nothing
    CHECK(r.ed.view.scroll.raw() == 800.f);
    const float pad = r.ed.view.caret_rect({0, 0}).origin.y.raw() + 800.f;
    r.ed.handle(input::MouseButton{{r.ed.view.caret_rect({0, 4}).origin.x, core::Y{pad + 3.f}}, input::buttons::left, true}, &r.clip);
    r.draw();
    CHECK(r.ed.caret() == Position{0, 4});
    CHECK(r.ed.view.scroll.raw() == 0.f);
}

TEST_CASE("Enter at the end of a closed section's first line opens it, and Delete there removes nothing") {
    Rig r{"head\n  a\n  b\nend"};
    r.doc.set_sections_by_indent(true);
    r.doc.close_sections();
    r.draw();
    r.ed.set_caret({0, 4});
    r.key(keys::delete_);
    CHECK(r.doc.text() == "head\n  a\n  b\nend");
    CHECK(r.doc.folds().empty());
    r.doc.close_sections();
    r.key(keys::enter);
    CHECK(r.doc.folds().empty());
}

// ---- Several carets ----

namespace {
using Ranges = std::vector<Range>;
Range at(std::size_t block, std::size_t byte) { return {{block, byte}, {block, byte}}; }
Ranges in_order(const Editor& ed) {
    Ranges all = ed.selections();
    std::ranges::sort(all, {}, [](const Range& r) { return std::min(r.begin, r.end); });
    return all;
}
EditorOptions code() {
    return {.view = {.family = render::FontRole::Mono, .wrap = false, .padding = 0}, .tab_inserts = true, .auto_indent = true, .close_pairs = true};
}
struct Several : Rig {
    explicit Several(std::string_view text, Ranges carets) : Rig{text, code()} {
        ed.set_caret(carets.front().begin);
        ed.set_caret(carets.front().end, true);
        for (std::size_t i = 1; i < carets.size(); ++i) alt_click(carets[i].begin, carets[i].end);
    }
    core::Point point(Position p) {
        const core::Rect r = ed.view.caret_rect(p);
        return {core::X{r.origin.x.raw() + 1.f}, core::Y{r.origin.y.raw() + 5.f}};
    }
    void alt_click(Position from, Position to) {
        ed.handle(input::MouseButton{point(from), input::buttons::left, true, mods::alt, 1}, &clip);
        if (from != to) ed.handle(input::MouseMove{point(to), input::buttons::left_mask}, &clip);
        ed.handle(input::MouseButton{point(to), input::buttons::left, false, mods::alt, 1}, &clip);
        draw();
    }
};
}

TEST_CASE("Alt+click adds a caret, on one takes it away; typing and Backspace go to each, undone as one") {
    Several r{"one\ntwo\nthree", {at(0, 3), at(1, 3), at(2, 0)}};
    CHECK(in_order(r.ed) == Ranges{at(0, 3), at(1, 3), at(2, 0)});
    CHECK(r.ed.caret() == Position{2, 0});   // the newest
    r.type("a");
    r.type("b");
    CHECK(r.doc.text() == "oneab\ntwoab\nabthree");
    r.key(keys::backspace);
    CHECK(r.doc.text() == "onea\ntwoa\nathree");
    r.key(keys::z, mods::ctrl);
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "one\ntwo\nthree");
    CHECK(in_order(r.ed) == Ranges{at(0, 3), at(1, 3), at(2, 0)});
    r.alt_click({1, 3}, {1, 3});
    CHECK(in_order(r.ed) == Ranges{at(0, 3), at(2, 0)});
    r.key(keys::escape);
    CHECK(r.ed.selections() == Ranges{at(2, 0)});
}

TEST_CASE("carets on one line, and carets that meet") {
    Several r{"a b c", {at(0, 1), at(0, 3), at(0, 5)}};
    r.type("xy");
    CHECK(r.doc.text() == "axy bxy cxy");
    CHECK(in_order(r.ed) == Ranges{at(0, 3), at(0, 7), at(0, 11)});
    r.key(keys::home);
    CHECK(r.ed.selections() == Ranges{at(0, 0)});
    Several close{"foobar x", {at(0, 2), at(0, 6)}};
    close.key(keys::backspace, mods::ctrl);   // the second takes the word the first is in
    CHECK(close.doc.text() == " x");
    Several select{"abcdef", {at(0, 2), at(0, 3)}};
    select.key(keys::right, mods::shift);
    select.key(keys::right, mods::shift);
    CHECK(select.ed.selections() == Ranges{{{0, 2}, {0, 5}}});
}

TEST_CASE("each caret moves from where it is, and keeps its column") {
    Several r{"abcdef\nab\nabcdef\nx\nabcdef", {at(2, 5), at(0, 6)}};
    r.key(keys::down);
    CHECK(in_order(r.ed) == Ranges{at(1, 2), at(3, 1)});
    r.key(keys::down);
    CHECK(in_order(r.ed) == Ranges{at(2, 6), at(4, 5)});
    r.key(keys::up);
    r.key(keys::up);
    CHECK(in_order(r.ed) == Ranges{at(0, 6), at(2, 5)});
    r.key(keys::left, mods::ctrl | mods::shift);
    CHECK(in_order(r.ed) == Ranges{{{0, 6}, {0, 0}}, {{2, 5}, {2, 0}}});
}

TEST_CASE("Enter, Tab and brackets at several carets") {
    Several r{"f\ng", {at(0, 1), at(1, 1)}};
    r.type("(");
    CHECK(r.doc.text() == "f()\ng()");
    r.type("x");
    r.type(")");
    CHECK(r.doc.text() == "f(x)\ng(x)");
    r.type("{");
    r.key(keys::enter);
    r.type("y");
    CHECK(r.doc.text() == "f(x){\n    y\n}\ng(x){\n    y\n}");
    r.key(keys::tab);
    CHECK(r.doc.text() == "f(x){\n    y   \n}\ng(x){\n    y   \n}");
    r.key(keys::tab, mods::shift);
    CHECK(r.doc.text() == "f(x){\ny   \n}\ng(x){\ny   \n}");
    Several line{"a b", {at(0, 1), at(0, 3)}};   // both on one line: the closers of each are its own
    line.type("(");
    line.type("x");
    line.type(")");
    CHECK(line.doc.text() == "a(x) b(x)");
    line.key(keys::enter);
    CHECK(line.doc.text() == "a(x)\n b(x)\n");
}

TEST_CASE("copy joins what is selected; pasted at as many carets, each takes its own line") {
    Several r{"one two\nthree four", {{{1, 0}, {1, 5}}, {{0, 0}, {0, 3}}}};
    r.key(keys::x, mods::ctrl);
    CHECK(r.clip.text == "one\nthree");
    CHECK(r.doc.text() == " two\n four");
    r.key(keys::end);
    r.ed.handle(input::Paste{r.clip.text}, &r.clip);
    CHECK(r.doc.text() == " twoone\n fourthree");
    r.ed.handle(input::Paste{"-"}, &r.clip);
    CHECK(r.doc.text() == " twoone-\n fourthree-");
    r.key(keys::z, mods::ctrl);
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == " two\n four");
}

TEST_CASE("add_carets: above, below, the next match and all of them") {
    Rig r{"foo food\nfoo\nbar foo", code()};
    r.ed.set_caret({0, 1});
    r.doc.add_carets(AddCaret::next_match);
    CHECK(r.ed.selections() == Ranges{{{0, 0}, {0, 3}}});
    r.doc.add_carets(AddCaret::next_match);   // a whole word: not "food"
    CHECK(r.ed.selection() == Range{{1, 0}, {1, 3}});
    r.doc.add_carets(AddCaret::next_match);
    r.doc.add_carets(AddCaret::next_match);   // no other
    CHECK(in_order(r.ed) == Ranges{{{0, 0}, {0, 3}}, {{1, 0}, {1, 3}}, {{2, 4}, {2, 7}}});
    r.type("x");
    CHECK(r.doc.text() == "x food\nx\nbar x");
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.selections().size() == 3);
    r.ed.set_caret({0, 0});
    r.ed.set_caret({0, 3}, true);
    r.doc.add_carets(AddCaret::all_matches);  // selected by hand: anywhere
    CHECK(r.ed.selections().size() == 4);
    CHECK(r.ed.selection() == Range{{0, 0}, {0, 3}});
    r.ed.set_caret({1, 2});
    r.doc.add_carets(AddCaret::below);
    r.doc.add_carets(AddCaret::below);        // the last line
    r.doc.add_carets(AddCaret::above);
    CHECK(in_order(r.ed) == Ranges{at(0, 2), at(1, 2), at(2, 2)});
}

TEST_CASE("Alt+Shift+drag selects a box, lines too short left out") {
    Several r{"abcdef\nab\nabcdef\nabcdef", {at(0, 3)}};
    r.ed.handle(input::MouseButton{r.point({0, 4}), input::buttons::left, true, mods::alt | mods::shift, 1}, &r.clip);
    r.ed.handle(input::MouseMove{r.point({2, 5}), input::buttons::left_mask}, &r.clip);
    r.ed.handle(input::MouseButton{r.point({2, 5}), input::buttons::left, false, mods::alt | mods::shift, 1}, &r.clip);
    CHECK(in_order(r.ed) == Ranges{{{0, 3}, {0, 5}}, {{2, 3}, {2, 5}}});
    CHECK(r.ed.caret() == Position{2, 5});
    r.key(keys::delete_);
    CHECK(r.doc.text() == "abcf\nab\nabcf\nabcdef");
}

TEST_CASE("lines edited at several carets, an edit from elsewhere, and what is drawn") {
    Several r{"a\nb\nc\nd", {at(0, 1), at(2, 1)}};
    const auto carets_drawn = [&] {
        render::DrawList dl;
        r.ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
        return std::ranges::count_if(dl.commands, [](const auto& c) {
            const auto* f = std::get_if<render::FilledRect>(&c);
            return f && f->color == theme.cursor && f->rect.extent.w.raw() == 2.f;
        });
    };
    CHECK(carets_drawn() == 2);
    r.doc.edit_lines(LineEdit::duplicate);
    CHECK(r.doc.text() == "a\na\nb\nc\nc\nd");
    CHECK(in_order(r.ed) == Ranges{at(1, 1), at(4, 1)});
    r.doc.insert({0, 0}, "new\n");
    CHECK(in_order(r.ed) == Ranges{at(2, 1), at(5, 1)});
    r.doc.undo();
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "a\nb\nc\nd");
    CHECK(in_order(r.ed) == Ranges{at(0, 1), at(2, 1)});
    r.click(1.f, 5.f);
    CHECK(carets_drawn() == 1);
}

TEST_CASE("a right press moves the caret there, for the menu that opens; on the selection it leaves all as it was") {
    Rig r{"abcdef\nabcdef"};
    const auto right_press = [&](float x, float y) {
        const core::Point p{core::X{x}, core::Y{y}};
        r.ed.handle(input::MouseButton{p, input::buttons::right, true}, &r.clip);
        r.ed.handle(input::MouseButton{p, input::buttons::right, false}, &r.clip);
    };
    right_press(31.f, 25.f);
    CHECK(r.ed.caret() == Position{1, 3});
    CHECK(r.doc.caret() == Position{1, 3});
    r.ed.set_caret({0, 1});
    r.ed.set_caret({0, 5}, true);
    right_press(31.f, 5.f);
    CHECK(r.ed.selection() == Range{{0, 1}, {0, 5}});
    right_press(31.f, 25.f);
    CHECK(r.ed.selection() == Range{{1, 3}, {1, 3}});
}
