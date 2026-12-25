// Inlay hints (Document::set_inlay_hints): texts shown within the lines that nothing but the layout knows of.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/editor.hpp>

#include <algorithm>
#include <string>
#include <variant>
#include <vector>

using namespace prism;
using namespace prism::text;
namespace keys = input::keys;
namespace mods = input::mods;

namespace {
// 14 px text: 10 px a character; a hint, drawn at 0.85 of it: 8.5.
struct Fixed : ui::TextMeasurer {
    float width(std::string_view s, float size, render::FontStyle) const override {
        return static_cast<float>(s.size()) * 10.f * size / 14.f;
    }
    float line_height(float size, render::FontStyle) const override { return 1.5f * size; }
};
const Fixed fixed;
ui::Theme make_theme() {
    ui::Theme t;
    t.measurer = &fixed;
    return t;
}
const ui::Theme theme = make_theme();
constexpr float hint_char = 8.5f, line_h = 21.f;
using Hints = std::vector<InlayHint>;

struct Rig {
    Document doc;
    Editor ed;
    core::Size size{core::Width{400}, core::Height{210}};
    explicit Rig(std::string_view text, Hints hints, bool wrap = false)
        : doc(text), ed(doc, {.view = {.family = render::FontRole::Mono, .wrap = wrap, .padding = 0}, .tab_inserts = true}) {
        doc.set_inlay_hints(std::move(hints));
        draw();
    }
    render::DrawList draw() {
        render::DrawList dl;
        ed.view.draw(dl, size, theme);
        return dl;
    }
    float x(Position p) { return ed.view.caret_rect(p).origin.x.raw(); }
    float y(Position p) { return ed.view.caret_rect(p).origin.y.raw(); }
    void key(int k, std::uint16_t m = 0) { ed.handle(input::KeyPress{k, m}, nullptr); }
    void click(float at_x, float at_y = 5.f, std::uint16_t m = 0) {
        ed.handle(input::MouseButton{core::Point{core::X{at_x}, core::Y{at_y}}, input::buttons::left, true, m}, nullptr);
        ed.handle(input::MouseButton{core::Point{core::X{at_x}, core::Y{at_y}}, input::buttons::left, false, m}, nullptr);
    }
};

const render::TextCmd* text_cmd(const render::DrawList& dl, std::string_view text) {
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text) return t;
    return nullptr;
}
std::vector<core::Rect> rects(const render::DrawList& dl, render::Color color) {
    std::vector<core::Rect> out;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == color) out.push_back(r->rect);
    return out;
}
} // namespace

TEST_CASE("a hint is drawn between the letters, small and muted, and is no text") {
    Rig r{"x = f(1)", {{{0, 1}, ": int"}, {{0, 6}, "n: "}}};
    const auto dl = r.draw();
    REQUIRE(text_cmd(dl, ": int"));
    CHECK(text_cmd(dl, ": int")->origin.x.raw() == doctest::Approx(10.f));
    CHECK(text_cmd(dl, ": int")->size == doctest::Approx(0.85f * 14.f));
    CHECK(text_cmd(dl, ": int")->color == theme.text_muted);
    CHECK(text_cmd(dl, " = f(")->origin.x.raw() == doctest::Approx(10.f + 5 * hint_char));
    CHECK(text_cmd(dl, "1)")->origin.x.raw() == doctest::Approx(60.f + 8 * hint_char));
    CHECK(r.doc.text() == "x = f(1)");
    r.doc.set_inlay_hints({});
    CHECK(text_cmd(r.draw(), "x = f(1)"));
}

TEST_CASE("the caret passes a hint in one step and stands before it; Home, End and a selection go by the text") {
    Rig r{"x = 1", {{{0, 1}, ": int"}, {{0, 5}, " (one)"}}};
    CHECK(r.x({0, 1}) == doctest::Approx(10.f));
    CHECK(r.x({0, 2}) == doctest::Approx(20.f + 5 * hint_char));
    r.key(keys::right);
    CHECK(r.ed.caret() == Position{0, 1});
    r.key(keys::right);
    CHECK(r.ed.caret() == Position{0, 2});
    r.key(keys::end);
    CHECK(r.ed.caret() == Position{0, 5});
    r.key(keys::home);
    CHECK(r.ed.caret() == Position{0, 0});
    r.key(keys::a, mods::ctrl);
    CHECK(r.ed.selected_text() == "x = 1");
}

TEST_CASE("a selection that starts or ends at a hint leaves it out; one over it takes it in") {
    Rig r{"abcd", {{{0, 2}, "##"}}};
    r.doc.set_selections({{{0, 2}, {0, 4}}});
    auto dl = r.draw();
    auto lit = rects(dl, theme.text_selection);
    REQUIRE(lit.size() == 1);
    CHECK(lit[0].origin.x.raw() == doctest::Approx(20.f + 2 * hint_char));
    CHECK(lit[0].extent.w.raw() == doctest::Approx(20.f));
    r.doc.set_selections({{{0, 0}, {0, 2}}});
    dl = r.draw();
    CHECK(rects(dl, theme.text_selection).at(0).extent.w.raw() == doctest::Approx(20.f));
    r.doc.set_selections({{{0, 1}, {0, 3}}});
    dl = r.draw();
    CHECK(rects(dl, theme.text_selection).at(0).extent.w.raw() == doctest::Approx(20.f + 2 * hint_char));
}

TEST_CASE("a click on a hint puts the caret at its place; past it, on the letters where they are drawn") {
    Rig r{"ab cd", {{{0, 2}, "########"}}};
    r.click(20.f + 3 * hint_char);
    CHECK(r.ed.caret() == Position{0, 2});
    r.click(20.f + 7.9f * hint_char);
    CHECK(r.ed.caret() == Position{0, 2});
    r.click(20.f + 8 * hint_char + 21.f);
    CHECK(r.ed.caret() == Position{0, 4});
    CHECK(r.ed.view.hit({core::X{390}, core::Y{5}}) == Position{0, 5});
}

TEST_CASE("up and down keep the place on screen among hints") {
    Rig r{"abcdefghijklmnop\nabcdefghijklmnop", {{{0, 0}, "########"}}};
    r.ed.set_caret({0, 1});   // drawn at 68 + 10
    r.key(keys::down);
    CHECK(r.ed.caret() == Position{1, 8});
    r.key(keys::up);
    CHECK(r.ed.caret() == Position{0, 1});
}

TEST_CASE("a line wraps with its hints; no line starts or ends within one, and each caret place is on its line") {
    Rig r{"aaaa bbbb cccc", {{{0, 5}, "long name: "}}, true};
    r.size.w = core::Width{150};
    const auto dl = r.draw();
    REQUIRE(text_cmd(dl, "long name: "));
    CHECK(text_cmd(dl, "long name: ")->origin.y.raw() > text_cmd(dl, "aaaa ")->origin.y.raw());
    CHECK(text_cmd(dl, "bbbb ")->origin.y.raw() < line_h + 5.f);   // beside its hint
    CHECK(r.doc.text() == "aaaa bbbb cccc");
    for (std::size_t byte = 0; byte <= 14; ++byte) {
        r.ed.set_caret({0, byte});
        const float at = r.y({0, byte});
        r.key(keys::home);
        CHECK(r.y(r.ed.caret()) == at);
    }
    r.ed.set_caret({0, 0});
    r.key(keys::down);
    CHECK(r.y(r.ed.caret()) == line_h);
    r.key(keys::down);
    CHECK(r.y(r.ed.caret()) == 2 * line_h);
}

TEST_CASE("a hint longer than the line does not hold the caret back") {
    Rig r{"ab cd ef", {{{0, 3}, "a_very_long_hint_without_a_space"}}, true};
    r.size.w = core::Width{80};
    r.draw();
    for (int k = 0; k < 10 && r.ed.caret() != Position{0, 8}; ++k) r.key(keys::down);
    CHECK(r.ed.caret().byte >= 6);
}

TEST_CASE("an empty line with a hint is as high as the others") {
    Rig r{"\nab", {{{0, 0}, "hint"}}};
    CHECK(r.y({1, 0}) == line_h);
}

TEST_CASE("typing moves the hints after it to the byte, those at the caret too; erasing over one takes it") {
    Rig r{"x = f(1)\nz", {{{0, 1}, ": int"}, {{0, 6}, "n: "}, {{1, 1}, ": str"}}};
    r.doc.insert({0, 1}, "yé");
    CHECK(r.doc.inlay_hints() == Hints{{{0, 4}, ": int"}, {{0, 9}, "n: "}, {{1, 1}, ": str"}});
    r.doc.insert({0, 5}, "\n");
    CHECK(r.doc.inlay_hints() == Hints{{{0, 4}, ": int"}, {{1, 4}, "n: "}, {{2, 1}, ": str"}});
    r.doc.erase({{0, 5}, {1, 0}});
    CHECK(r.doc.inlay_hints() == Hints{{{0, 4}, ": int"}, {{0, 9}, "n: "}, {{1, 1}, ": str"}});
    r.doc.erase({{0, 5}, {0, 10}});
    CHECK(r.doc.inlay_hints() == Hints{{{0, 4}, ": int"}, {{1, 1}, ": str"}});
}

TEST_CASE("undo, redo and a replacement of the whole text bring the hints along") {
    Rig r{"one\ntwo\nthree", {{{1, 3}, "<2"}, {{2, 5}, "<3"}}};
    r.doc.insert({0, 0}, "zero\nand ");
    CHECK(r.doc.inlay_hints() == Hints{{{2, 3}, "<2"}, {{3, 5}, "<3"}});
    CHECK(r.doc.undo());
    CHECK(r.doc.inlay_hints() == Hints{{{1, 3}, "<2"}, {{2, 5}, "<3"}});
    CHECK(r.doc.redo());
    CHECK(r.doc.inlay_hints() == Hints{{{2, 3}, "<2"}, {{3, 5}, "<3"}});
    r.doc.assign(Document{"zero\nand one\nnew\ntwo\nthree"});
    CHECK(r.doc.inlay_hints() == Hints{{{3, 3}, "<2"}, {{4, 5}, "<3"}});
}

TEST_CASE("several carets type at their places among hints") {
    Rig r{"ab\nab", {{{0, 1}, "##"}, {{1, 1}, "##"}}};
    r.doc.set_selections({{{0, 1}, {0, 1}}, {{1, 1}, {1, 1}}});
    r.ed.handle(input::TextInput{"X"}, nullptr);
    CHECK(r.doc.text() == "aXb\naXb");
    CHECK(r.doc.inlay_hints() == Hints{{{0, 2}, "##"}, {{1, 2}, "##"}});
    const auto carets = rects(r.draw(), theme.cursor);
    REQUIRE(carets.size() == 2);
    CHECK(carets[0].origin.x.raw() == doctest::Approx(20.f));
    CHECK(carets[1].origin.x.raw() == doctest::Approx(20.f));
}

TEST_CASE("an input method's composition stands before the hint at the caret") {
    Rig r{"ab", {{{0, 1}, "##"}}};
    r.ed.set_caret({0, 1});
    r.ed.handle(input::Composition{"ni", 2, 0}, nullptr);
    const auto dl = r.draw();
    REQUIRE(text_cmd(dl, "ni"));
    CHECK(text_cmd(dl, "ni")->origin.x.raw() == doctest::Approx(10.f));
    CHECK(text_cmd(dl, "##")->origin.x.raw() == doctest::Approx(30.f));
    CHECK(rects(dl, theme.cursor).at(0).origin.x.raw() == doctest::Approx(30.f));
}

TEST_CASE("a block caret lies over the character, not over the hint before it") {
    Rig r{"abc", {{{0, 1}, "##"}}};
    r.doc.set_caret_shape(CaretShape::block);
    r.ed.set_caret({0, 1});
    const auto carets = rects(r.draw(), theme.cursor);
    REQUIRE(carets.size() == 1);
    CHECK(carets[0].origin.x.raw() == doctest::Approx(10.f + 2 * hint_char));
    CHECK(carets[0].extent.w.raw() == doctest::Approx(10.f));
}

TEST_CASE("a hint that comes for another text: past the line, within a letter, over several lines") {
    Rig r{"é", {{{0, 1}, "a\nb"}, {{0, 9}, "far"}, {{7, 0}, "gone"}}};
    CHECK(text_cmd(r.draw(), "a b"));
    CHECK(text_cmd(r.draw(), "é"));
    CHECK_FALSE(text_cmd(r.draw(), "far"));
}

TEST_CASE("another set of hints lays out only the lines in sight again") {
    std::string text;
    Hints hints;
    for (std::size_t i = 0; i < 20000; ++i) {
        text += "x = 1\n";
        hints.push_back({{i, 1}, ": int"});
    }
    Rig r{text, hints};
    const auto before = r.ed.view.layouts_made();
    for (InlayHint& h : hints) h.text = ": str";
    r.doc.set_inlay_hints(hints);
    CHECK(text_cmd(r.draw(), ": str"));
    CHECK(r.ed.view.layouts_made() - before <= 11);
}
