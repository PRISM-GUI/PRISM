// Completion: candidates ranked against the word being typed, a list under the caret in the
// editor, and the one taken put in place of the word, one undo step. The fake measurer makes
// positions exact: 10 px a byte, lines 21 px tall, no padding.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/text/complete.hpp>
#include <prism/text/editor.hpp>

#include <algorithm>
#include <string>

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

std::vector<std::string> labels(const std::vector<Completion>& items) {
    std::vector<std::string> out;
    for (const auto& c : items) out.push_back(c.label);
    return out;
}

std::vector<Completion> from(std::vector<std::string> words) {
    std::vector<Completion> out;
    for (auto& w : words) out.push_back({.label = std::move(w)});
    return out;
}

// An editor drawn once in a 400 x 105 view (five lines), completing from `words`.
struct Rig {
    Document doc;
    Editor ed;
    explicit Rig(std::string_view text, std::vector<std::string> words, bool read_only = false)
        : doc{text}, ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}, .read_only = read_only,
                              .complete = from_list(std::move(words))}} {
        ed.set_caret(doc.end());
        draw();
    }
    render::DrawList popup;
    void draw() {
        render::DrawList dl;
        ed.view.draw(dl, core::Size{core::Width{400}, core::Height{105}}, theme);
        popup.clear();
        ed.draw_completions(popup, room, theme);
    }
    core::Rect room{core::Point{core::X{0}, core::Y{0}}, core::Size{core::Width{400}, core::Height{105}}};   // the window
    std::vector<std::string> texts() const {
        std::vector<std::string> out;
        for (const auto& c : popup.commands)
            if (const auto* t = std::get_if<render::TextCmd>(&c)) out.push_back(t->text);
        return out;
    }
    void key(int32_t k, uint16_t m = 0) { ed.handle(KeyPress{k, m}, nullptr); draw(); }
    void type(std::string_view s) { ed.handle(input::TextInput{std::string(s)}, nullptr); draw(); }
    std::vector<std::string> shown() const { return ed.completing() ? labels(ed.completing()->items) : std::vector<std::string>{}; }
};
} // namespace

TEST_CASE("rank: the matches, best first, ties shorter first; the word typed whole left out") {
    auto ranked = rank(from({"rewide", "widget_tree", "get_widget", "widget", "button", "wid"}), "wid");
    CHECK(labels(ranked) == std::vector<std::string>{"widget", "widget_tree", "get_widget", "rewide"});
    CHECK(rank(from({"b", "a", "c"}), "").size() == 3);
    CHECK(labels(rank(from({"b", "a", "c"}), "")) == std::vector<std::string>{"b", "a", "c"});   // the source's order
    CHECK(labels(rank({{.label = "wid", .does_more = true}, {.label = "wide"}}, "wid")) == std::vector<std::string>{"wid", "wide"});
    CHECK(rank(from({"a", "b", "c"}), "", 2).size() == 2);
}

TEST_CASE("document_words: the document's words but not the one being typed, and the language's") {
    Document doc{"int counter = 0;\ncounter += cou"};
    const auto all = document_words(&language("cpp"))(doc, doc.end());
    auto has = [&](std::string_view w, std::string_view detail = {}) {
        return std::ranges::any_of(all, [&](const Completion& c) { return c.label == w && c.detail == detail; });
    };
    CHECK(has("counter"));
    CHECK_FALSE(has("cou"));
    CHECK(has("return", "keyword"));
    CHECK(has("int", "type"));
    CHECK_FALSE(has("int"));   // a type once, as a type, not again as one of the document's words
    CHECK(std::ranges::count_if(all, [](const Completion& c) { return c.label == "counter"; }) == 1);
}

TEST_CASE("the document says which completion was taken, and what is then added above undoes with it") {
    Rig r{"x = sq", {"sqrt"}};
    std::vector<std::string> taken;
    auto heard = r.doc.on_completing().connect([&](const Completion& c) {
        taken.push_back(c.label);
        CHECK(r.doc.text() == "x = sq");
        r.doc.replace({{0, 0}, {0, 0}}, "from math import sqrt\n");
    });
    r.key(keys::space, mods::ctrl);
    r.key(keys::escape);
    CHECK(taken.empty());
    r.key(keys::space, mods::ctrl);
    r.key(keys::enter);
    CHECK(taken == std::vector<std::string>{"sqrt"});
    CHECK(r.doc.text() == "from math import sqrt\nx = sqrt");
    CHECK(r.ed.caret() == Position{1, 8});
    r.type("(");
    CHECK(r.doc.text() == "from math import sqrt\nx = sqrt(");
    r.doc.undo();
    r.doc.undo();
    CHECK(r.doc.text() == "x = sq");
}

TEST_CASE("what is added far above for a completion undoes with it too, and alone when nothing was") {
    Rig r{"\"\"\"doc\"\"\"\n\ny = 1\nx = sq", {"sqrt"}};
    auto heard = r.doc.on_completing().connect([&](const Completion&) { r.doc.replace({{1, 0}, {1, 0}}, "import math\n"); });
    r.key(keys::space, mods::ctrl);
    r.key(keys::enter);
    CHECK(r.doc.text() == "\"\"\"doc\"\"\"\nimport math\n\ny = 1\nx = sqrt");
    CHECK(r.ed.caret() == Position{4, 8});
    r.type("(");
    r.doc.undo();
    CHECK(r.doc.text() == "\"\"\"doc\"\"\"\nimport math\n\ny = 1\nx = sqrt");
    r.doc.undo();
    CHECK(r.doc.text() == "\"\"\"doc\"\"\"\n\ny = 1\nx = sq");
}

TEST_CASE("a completion replaces the text around the caret that it names, not only the word") {
    Rig r{"d[\"a-k\"]", {}};
    r.doc.set_completer([](const Document&, Position) {
        return std::vector<Completion>{{.label = "\"a-key\"", .around = Completion::Around{4, 1}}};
    });
    r.ed.set_caret({0, 6});
    r.key(keys::space, mods::ctrl);
    r.key(keys::enter);
    CHECK(r.doc.text() == "d[\"a-key\"]");
    CHECK(r.ed.caret() == Position{0, 9});
    r.doc.undo();
    CHECK(r.doc.text() == "d[\"a-k\"]");
}

TEST_CASE("one that names more than the line has takes the line; one that is a snippet names its text too") {
    Rig r{"x\no.a", {}};
    r.doc.set_completer([](const Document&, Position) {
        return std::vector<Completion>{{.label = "a-b", .insert = "[\"${1:a-b}\"]", .snippet = true, .around = Completion::Around{2, 9}}};
    });
    r.key(keys::space, mods::ctrl);
    r.key(keys::enter);
    CHECK(r.doc.text() == "x\no[\"a-b\"]");
    CHECK(r.ed.selected_text() == "a-b");
}

TEST_CASE("typing a word opens the list; Enter puts the best one in its place, one undo step") {
    Rig r{"x = ", {"print", "private", "sprint", "pass"}};
    r.type("p");
    r.type("r");
    r.type("i");
    CHECK(r.shown() == std::vector<std::string>{"print", "private", "sprint"});
    r.key(keys::enter);
    CHECK(r.doc.text() == "x = print");
    CHECK_FALSE(r.ed.completing());
    CHECK(r.ed.caret() == Position{0, 9});
    r.key(keys::z, mods::ctrl);
    CHECK(r.doc.text() == "x = pri");
}

TEST_CASE("Down picks the next one and Tab takes it; Escape closes the list and keeps the text") {
    Rig r{"", {"print", "private"}};
    r.type("pr");
    r.key(keys::down);
    CHECK(r.ed.completing()->selected == 1);
    r.key(keys::tab);
    CHECK(r.doc.text() == "private");

    r.type(" pr");
    REQUIRE(r.ed.completing());
    r.key(keys::escape);
    CHECK_FALSE(r.ed.completing());
    CHECK(r.doc.text() == "private pr");
}

TEST_CASE("a space or a move closes the list; Backspace narrows it again, and closes it on an empty word") {
    Rig r{"", {"print", "private", "pass"}};
    r.type("pr");
    r.type(" ");
    CHECK_FALSE(r.ed.completing());

    r.type("pri");
    r.key(keys::left);
    CHECK_FALSE(r.ed.completing());

    r.key(keys::end);
    r.type("v");
    CHECK(r.shown() == std::vector<std::string>{"private"});
    r.key(keys::backspace);
    CHECK(r.shown() == std::vector<std::string>{"print", "private"});
    r.key(keys::backspace);
    r.key(keys::backspace);
    r.key(keys::backspace);
    CHECK_FALSE(r.ed.completing());
}

TEST_CASE("Ctrl+Space opens the list with nothing typed; nothing matching keeps it closed") {
    Rig r{"x ", {"b", "a"}};
    r.key(keys::space, mods::ctrl);
    CHECK(r.shown() == std::vector<std::string>{"b", "a"});
    r.key(keys::escape);
    r.type("zz");
    CHECK_FALSE(r.ed.completing());
}

TEST_CASE("after what the document names, the list opens by itself, with nothing typed yet") {
    Rig r{"x", {"size", "at"}};
    r.type(".");
    CHECK_FALSE(r.ed.completing());
    r.doc.set_completes_after({".", "->"});
    r.type(".");
    CHECK(r.shown() == std::vector<std::string>{"size", "at"});
    r.type("a");
    CHECK(r.shown() == std::vector<std::string>{"at"});
    r.key(keys::enter);
    CHECK(r.doc.text() == "x..at");
    r.type(" ");
    CHECK_FALSE(r.ed.completing());
    r.type(">");
    CHECK_FALSE(r.ed.completing());
    r.type("-");
    r.type(">");
    CHECK(r.ed.completing());
}

TEST_CASE("a full stop in a comment or in a text opens no list") {
    Rig r{"x", {"size", "at"}};
    r.doc.set_language("cpp");
    r.doc.set_completes_after({"."});
    r.type(" // One");
    r.key(keys::escape);
    r.type(".");
    CHECK_FALSE(r.ed.completing());
    r.doc.replace({{0, 0}, r.doc.end()}, "\"a\"");
    r.ed.set_caret(r.doc.end());
    r.draw();
    r.type(".");
    CHECK(r.ed.completing());
}

TEST_CASE("a long list shows eight rows, scrolls with the wheel, and brings the pick back in sight") {
    std::vector<std::string> many;
    for (int i = 100; i < 400; ++i) many.push_back("n" + std::to_string(i));
    Rig r{"", many};
    const auto first_shown = [&] {
        for (const auto& c : r.popup.commands)
            if (const auto* t = std::get_if<render::TextCmd>(&c)) return t->text;
        return std::string{};
    };
    r.key(keys::space, mods::ctrl);
    CHECK(r.shown().size() == 300);
    CHECK(first_shown() == "n100");
    r.ed.handle(input::MouseScroll{core::Point{core::X{5}, core::Y{30}}, core::DX{0}, core::DY{-2}}, nullptr);
    r.draw();
    CHECK(first_shown() == "n106");
    CHECK(r.ed.completing()->selected == 0);
    r.key(keys::down);
    CHECK(first_shown() == "n101");
    r.key(keys::up);
    r.key(keys::up);   // round to the last
    CHECK(first_shown() == "n392");
}

TEST_CASE("the list stays within the editor: the detail is cut first, then the label") {
    Rig r{"", {}};
    const std::string wide(200, 'w');
    r.doc.set_completer([&](const Document&, Position) {
        return std::vector<Completion>{{.label = "short", .detail = wide}, {.label = wide, .detail = "gone"}};
    });
    r.key(keys::space, mods::ctrl);
    const auto box = r.popup.bounding_box();
    CHECK(box.origin.x.raw() >= -1.f);
    CHECK(box.origin.x.raw() + box.extent.w.raw() <= 401.f);
    const auto texts = r.texts();
    REQUIRE(texts.size() == 3);
    CHECK(texts[0] == "short");
    CHECK(texts[1].ends_with("\u2026"));
    CHECK(texts[2].ends_with("\u2026"));
}

TEST_CASE("what was picked stays picked when the source has more") {
    Rig r{"", {}};
    std::vector<std::string> words{"a", "b"};
    r.doc.set_completer([&](const Document&, Position) { return from(words); });
    r.key(keys::space, mods::ctrl);
    r.key(keys::down);
    words = {"0", "a", "b"};
    r.doc.refresh_completion();
    CHECK(r.shown().size() == 3);
    CHECK(r.ed.completing()->selected == 2);
}

TEST_CASE("the list is within the window, which may end before the editor or after it") {
    Rig r{"", {"aa", "bb", "cc"}};
    const auto window = [](float x, float y, float w, float h) { return core::Rect{core::Point{core::X{x}, core::Y{y}}, core::Size{core::Width{w}, core::Height{h}}}; };
    r.key(keys::space, mods::ctrl);
    CHECK(r.ed.completion_rect().origin.y.raw() > 0.f);
    r.room = window(-50, -300, 400, 320);   // an editor of one line, at the bottom
    r.draw();
    const auto above = r.ed.completion_rect();
    CHECK(above.origin.y.raw() + above.extent.h.raw() <= 0.5f);
    r.room = window(0, 0, 400, 20);         // nor above, nor below: where it is looked for
    r.draw();
    CHECK(r.ed.completion_rect().origin.y.raw() > 0.f);
}

TEST_CASE("what the document says of the completion picked is beside the list") {
    Rig r{"", {"aa", "bb"}};
    r.room.extent.w = core::Width{800};
    std::vector<std::string> asked;
    std::string late;
    r.doc.set_completion_about([&](const Completion& c) {
        asked.push_back(c.label);
        return c.label == "aa" ? std::string("the first") : late;
    });
    r.key(keys::space, mods::ctrl);
    r.draw();
    CHECK(asked == std::vector<std::string>{"aa"});
    CHECK(r.texts() == std::vector<std::string>{"aa", "bb", "the first"});
    CHECK(r.ed.completion_about_rect().origin.x.raw() >= r.ed.completion_rect().origin.x.raw() + r.ed.completion_rect().extent.w.raw());

    r.key(keys::down);
    CHECK(r.texts() == std::vector<std::string>{"aa", "bb"});
    late = "known now";
    r.doc.refresh_completion_about();
    r.draw();
    CHECK(r.texts().back() == "known now");
    const auto at = r.ed.completion_about_rect().origin + core::Offset{core::DX{3}, core::DY{3}};
    r.ed.handle(input::MouseButton{at, input::buttons::left, true}, nullptr);
    CHECK(r.ed.completing());   // a press on it is for nothing below it

    r.room = core::Rect{core::Point{core::X{-500}, core::Y{0}}, core::Size{core::Width{640}, core::Height{105}}};
    r.draw();
    CHECK(r.ed.completion_about_rect().origin.x.raw() + r.ed.completion_about_rect().extent.w.raw() <= r.ed.completion_rect().origin.x.raw());
    r.room = core::Rect{core::Point{core::X{0}, core::Y{0}}, core::Size{core::Width{140}, core::Height{105}}};
    r.draw();
    CHECK(r.ed.completion_about_rect().extent.w.raw() == 0.f);   // no room for it
    r.key(keys::enter);
    CHECK(r.doc.text() == "bb");
}

TEST_CASE("a long documentation scrolls under the pointer, the list elsewhere") {
    std::vector<std::string> many;
    for (int i = 100; i < 130; ++i) many.push_back("n" + std::to_string(i));
    Rig r{"", many};
    r.room.extent.w = core::Width{800};
    std::string lines;
    for (int i = 0; i < 60; ++i) lines += "line " + std::to_string(i) + "\n";
    r.doc.set_completion_about([&](const Completion&) { return lines; });
    r.key(keys::space, mods::ctrl);
    const auto wheel = [&](core::Rect on) {
        r.ed.handle(input::MouseScroll{on.origin + core::Offset{core::DX{5}, core::DY{5}}, core::DX{0}, core::DY{-2}}, nullptr);
        r.draw();
    };
    CHECK(r.ed.completions_scroll());
    CHECK(r.texts()[8] == "line 0");
    wheel(r.ed.completion_about_rect());
    CHECK(r.texts()[0] == "n100");
    CHECK(r.texts()[8] != "line 0");
    wheel(r.ed.completion_rect());
    CHECK(r.texts()[0] == "n106");
}

TEST_CASE("a read-only editor never completes") {
    Rig r{"", {"print"}, true};
    r.key(keys::space, mods::ctrl);
    CHECK_FALSE(r.ed.completing());
}

TEST_CASE("the list is drawn under the caret's line, the picked row highlighted, and a click takes a row") {
    Rig r{"a\npr", {"print", "private"}};
    r.type("i");
    const auto bounds = r.popup.bounding_box();
    CHECK(bounds.origin.y.raw() >= 42.f);   // under the second line (21 px each)
    CHECK(bounds.origin.x.raw() <= 10.f);
    bool highlighted = false;
    for (const auto& c : r.popup.commands)
        if (auto* f = std::get_if<render::FilledRect>(&c); f && f->color == theme.popup_highlight) highlighted = true;
    CHECK(highlighted);

    // The second row, a few px into it.
    const float row = r.ed.completion_row_height();
    const core::Point second{core::X{bounds.origin.x.raw() + 20.f}, core::Y{bounds.origin.y.raw() + 1.5f * row + 4.f}};
    r.ed.handle(input::MouseButton{second, input::buttons::left, true}, nullptr);
    r.ed.handle(input::MouseButton{second, input::buttons::left, false}, nullptr);
    CHECK(r.doc.text() == "a\nprivate");
}

namespace {
struct Source {
    Document doc{"int counter = 0;\n"};
    void view(app::ViewBuilder& vb) { vb.code_editor(doc, "cpp"); }
};

bool overlay_has(const render::SceneSnapshot& snap, std::string_view text) {
    return std::ranges::any_of(snap.overlay.commands, [&](const render::DrawCmd& c) {
        auto* t = std::get_if<render::TextCmd>(&c);
        return t && t->text == text;
    });
}
} // namespace

TEST_CASE("vb.code_editor completes the file's words and the language's keywords, over the page") {
    Source src;
    app::WidgetTree tree{src};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    auto route = [&](const input::InputEvent& ev) { app::widget_detail::route_event(tree, snap.get(), ev); };
    route(input::MouseButton{core::Point{core::X{300}, core::Y{40}}, input::buttons::left, true});
    route(input::MouseButton{core::Point{core::X{300}, core::Y{40}}, input::buttons::left, false});
    route(KeyPress{keys::end, mods::ctrl});
    route(input::TextInput{"co"});
    snap = tree.build_snapshot(400, 300, ++version);
    CHECK(overlay_has(*snap, "counter"));
    CHECK(overlay_has(*snap, "const"));
    route(input::TextInput{"u"});
    route(KeyPress{keys::tab, 0});   // takes it, rather than indenting
    CHECK(src.doc.text() == "int counter = 0;\ncounter");
    snap = tree.build_snapshot(400, 300, ++version);
    CHECK_FALSE(overlay_has(*snap, "const"));
}

TEST_CASE("the list closes when the editor loses the focus") {
    Source src;
    app::WidgetTree tree{src};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    auto route = [&](const input::InputEvent& ev) { app::widget_detail::route_event(tree, snap.get(), ev); };
    route(input::MouseButton{core::Point{core::X{300}, core::Y{40}}, input::buttons::left, true});
    route(input::MouseButton{core::Point{core::X{300}, core::Y{40}}, input::buttons::left, false});
    route(input::TextInput{"co"});
    snap = tree.build_snapshot(400, 300, ++version);
    REQUIRE(overlay_has(*snap, "const"));
    tree.clear_focus();
    snap = tree.build_snapshot(400, 300, ++version);
    CHECK_FALSE(overlay_has(*snap, "const"));
}
