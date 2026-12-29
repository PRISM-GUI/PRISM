// A view with a highlighter, line numbers and the current line; an editor matching brackets; and
// vb.code_editor(doc, "cpp") putting them together.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/text/editor.hpp>
#include <prism/raster/canvas.hpp>
#include <prism/text/highlight.hpp>

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::text;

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
const core::Size window{core::Width{400}, core::Height{210}};   // ten lines

// The C++ rules, counting the lines it is asked to highlight.
struct Counting : Highlighter {
    mutable int lines = 0;
    State highlight(std::string_view line, State before, std::vector<Span>& out) const override {
        ++lines;
        return language("cpp").highlight(line, before, out);
    }
};

std::string many_lines(int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += "int v" + std::to_string(i) + " = " + std::to_string(i) + ";\n";
    return s;
}

const render::TextCmd* text_cmd(const render::DrawList& dl, std::string_view text) {
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text) return t;
    return nullptr;
}
} // namespace

TEST_CASE("a highlighted view draws keywords and types in their colors") {
    Document doc{"return 0;\nint x;"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &language("cpp")}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "return"));
    CHECK(text_cmd(dl, "return")->color == theme.syntax_keyword);
    REQUIRE(text_cmd(dl, "int"));
    CHECK(text_cmd(dl, "int")->color == theme.syntax_type);
}

TEST_CASE("doc.set_language recolors a live view, over the language it was built with") {
    Document doc{"# note\n// note"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &language("cpp")}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "# note"));
    CHECK(text_cmd(dl, "# note")->color == theme.syntax_preprocessor);

    doc.set_language("python");
    CHECK(view.highlighter() == &language("python"));
    dl.clear();
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "# note"));
    CHECK(text_cmd(dl, "# note")->color == theme.syntax_comment);

    doc.set_language("");
    CHECK(view.highlighter() == &language("cpp"));
}

TEST_CASE("typing on a line highlights that line again, not the ones below it") {
    Counting counting;
    Document doc{many_lines(2000)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &counting}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    counting.lines = 0;
    doc.insert({3, 0}, "  ");
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(counting.lines <= 4);
}

TEST_CASE("opening a block comment turns the lines below into comment, closing it turns them back") {
    Document doc{"int a;\nint b;\nint c;"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &language("cpp")}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    doc.insert({0, 6}, " /*");
    dl.clear();
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "int c;"));
    CHECK(text_cmd(dl, "int c;")->color == theme.syntax_comment);
    doc.insert({1, 6}, " */");
    dl.clear();
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "int"));
    CHECK(text_cmd(dl, "int")->color == theme.syntax_type);
}

TEST_CASE("line numbers sit in a gutter; the text starts after it") {
    Document doc{"one\ntwo\nthree"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "1"));
    REQUIRE(text_cmd(dl, "3"));
    REQUIRE(text_cmd(dl, "one"));
    CHECK(text_cmd(dl, "one")->origin.x.raw() > text_cmd(dl, "1")->origin.x.raw() + 10.f);
    CHECK(view.hit(core::Point{core::X{text_cmd(dl, "one")->origin.x.raw() + 11.f}, core::Y{5}}) == Position{0, 1});
}

TEST_CASE("the caret next to a bracket highlights it and its match, across lines") {
    Document doc{"f(a, {b,\n c});"};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}, .match_brackets = true}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    ed.set_caret({0, 5});   // before {
    REQUIRE(ed.view.marks);
    REQUIRE(ed.view.marks->highlights.size() == 2);
    CHECK(ed.view.marks->highlights[0].begin == Position{0, 5});
    CHECK(ed.view.marks->highlights[1].begin == Position{1, 2});
    ed.set_caret({0, 3});   // between a and ,
    CHECK(ed.view.marks->highlights.empty());
}

TEST_CASE("review: a bracket before the caret is matched even when the one at the caret has no match") {
    Document doc{"(a)("};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}, .match_brackets = true}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    ed.set_caret({0, 3});   // after ")", before the unmatched "("
    REQUIRE(ed.view.marks);
    REQUIRE(ed.view.marks->highlights.size() == 2);
    CHECK(ed.view.marks->highlights[0].begin == Position{0, 0});   // in document order: the view finds a line's by bisection
    CHECK(ed.view.marks->highlights[1].begin == Position{0, 2});
}

TEST_CASE("review: a composition stays shown when the document changes meanwhile") {
    Document doc{"ab"};
    Editor ed{doc};
    ed.handle(input::Composition{"x", 1, 0}, nullptr);
    doc.insert({0, 2}, "c");
    REQUIRE(ed.view.marks);
    CHECK(ed.view.marks->preedit == "x");
}

namespace {
struct Source {
    Document doc{"int main() {\n    return 0;\n}"};
    void view(app::ViewBuilder& vb) { vb.code_editor(doc, "cpp"); }
};
} // namespace

TEST_CASE("vb.code_editor(doc, \"cpp\"): numbered, highlighted, and Tab indents") {
    Source src;
    app::WidgetTree tree{src};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    bool numbered = false, keyword = false;
    for (const auto& dl : snap->draw_lists) {
        if (text_cmd(*dl, "3")) numbered = true;
        if (auto* t = text_cmd(*dl, "return"); t && t->color == tree.theme().syntax_keyword) keyword = true;
    }
    CHECK(numbered);
    CHECK(keyword);
    app::widget_detail::route_event(tree, snap.get(), input::MouseButton{core::Point{core::X{200}, core::Y{30}}, input::buttons::left, true});
    app::widget_detail::route_event(tree, snap.get(), input::MouseButton{core::Point{core::X{200}, core::Y{30}}, input::buttons::left, false});
    app::widget_detail::route_event(tree, snap.get(), input::KeyPress{input::keys::home, 0});
    app::widget_detail::route_event(tree, snap.get(), input::KeyPress{input::keys::tab, 0});
    CHECK(src.doc[1].text == "        return 0;");
}

namespace {
struct Marked {
    Document doc{"select * from trips"};
    core::Field<std::vector<Range>> errors{};
    void view(app::ViewBuilder& vb) { vb.code_editor(doc, "sql").highlights(errors); }
};

int match_rects(const render::SceneSnapshot& snap, const ui::Theme& t) {
    int n = 0;
    for (const auto& dl : snap.draw_lists)
        for (const auto& c : dl->commands)
            if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == t.text_match) ++n;
    return n;
}
} // namespace

TEST_CASE("another theme gives the lines already drawn its colours") {
    Source src;
    app::WidgetTree tree{src};
    tree.set_text_measurer(&fixed);
    tree.set_theme(ui::dark_theme());
    const auto keyword = [&](std::uint64_t version) {
        const auto snap = tree.build_snapshot(400, 300, version);
        tree.clear_dirty();
        for (const auto& dl : snap->draw_lists)
            if (auto* t = text_cmd(*dl, "return")) return t->color;
        return render::Color{};
    };
    CHECK(keyword(1) == ui::dark_theme().syntax_keyword);
    tree.set_theme(ui::light_theme());
    CHECK(keyword(2) == ui::light_theme().syntax_keyword);
    CHECK(ui::dark_theme().syntax_keyword != ui::light_theme().syntax_keyword);
}

TEST_CASE(".highlights(field): the app's ranges are drawn, focused or not, and follow the field") {
    Marked m;
    app::WidgetTree tree{m};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    CHECK(match_rects(*snap, tree.theme()) == 0);
    m.errors.set({{{0, 9}, {0, 13}}});   // "from"
    snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    CHECK(match_rects(*snap, tree.theme()) == 1);
    m.errors.set({});
    snap = tree.build_snapshot(400, 300, ++version);
    CHECK(match_rects(*snap, tree.theme()) == 0);
}

TEST_CASE("without wrapping, a long line scrolls sideways; the gutter stays put") {
    Document doc{"short\n" + std::string(200, 'x')};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0, .line_numbers = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    const float number_x = text_cmd(dl, "1")->origin.x.raw();
    const float text_x = text_cmd(dl, "short")->origin.x.raw();
    view.scroll_x = core::DX{20};
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(text_cmd(dl, "1")->origin.x.raw() == doctest::Approx(number_x));
    CHECK(text_cmd(dl, "short")->origin.x.raw() == doctest::Approx(text_x - 20));
    CHECK(text_cmd(dl, "2")->origin.y.raw() == doctest::Approx(21.f));   // lines stay where they are
    CHECK(text_cmd(dl, "short")->origin.y.raw() == doctest::Approx(0.f));
    view.scroll_x = core::DX{1e6f};
    dl.clear();
    view.draw(dl, window, theme);
    CHECK_FALSE(text_cmd(dl, "short"));   // out of sight
    CHECK(view.scroll_x.raw() == doctest::Approx(2000.f - (400.f - (text_x - 0.f))));   // held at the end
}

TEST_CASE("the caret is kept in sight sideways, and a sideways swipe scrolls") {
    Document doc{std::string(200, 'x')};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .wrap = false, .padding = 0}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    ed.handle(input::KeyPress{input::keys::end, 0}, nullptr);
    CHECK(ed.view.scroll_x.raw() > 1500.f);
    ed.handle(input::KeyPress{input::keys::home, 0}, nullptr);
    CHECK(ed.view.scroll_x.raw() == 0.f);
    // SDL's wheel: positive x is a swipe right, as positive y is one up (the same under the fingers)
    ed.handle(input::MouseScroll{core::Point{core::X{50}, core::Y{5}}, core::DX{10}, core::DY{0}}, nullptr);
    CHECK(ed.view.scroll_x.raw() > 0.f);
    // a click lands where the text is now drawn
    dl.clear();
    ed.view.draw(dl, window, theme);
    const float scrolled = ed.view.scroll_x.raw();
    CHECK(ed.view.hit(core::Point{core::X{20}, core::Y{5}}).byte == static_cast<std::size_t>((20.f + scrolled) / 10.f + 0.5f));
}

TEST_CASE("highlighting goes on ahead in idle time; a jump to the end then highlights only what is in sight") {
    Counting counting;
    Document doc{many_lines(20000)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &counting}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    int batches = 0;
    while (view.highlight_ahead(5000)) ++batches;
    CHECK(batches == 3);                 // 20 000 lines, 5 000 a batch: the fourth finishes
    CHECK_FALSE(view.highlight_ahead(5000));
    counting.lines = 0;
    view.scroll = core::DY{1e9f};
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(counting.lines < 40);
}

TEST_CASE("an append that drops lines from the top does not highlight the document again") {
    Counting counting;
    Document doc{many_lines(200)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &counting}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    while (view.highlight_ahead(5000)) {}
    counting.lines = 0;
    doc.append(std::vector<AnsiLine>(10, AnsiLine{"int w = 1;", {}}), 200);
    while (view.highlight_ahead(5000)) {}
    CHECK(counting.lines <= 12);
}

// --- Minimap ---------------------------------------------------------------------------------

namespace {
// The filled rectangles right of `x`: the minimap's bars and band.
std::vector<render::FilledRect> rects_right_of(const render::DrawList& dl, float x) {
    std::vector<render::FilledRect> out;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->rect.origin.x.raw() >= x) out.push_back(*r);
    return out;
}
} // namespace

TEST_CASE("the minimap draws each line as bars in its colors, in a column of its own") {
    Document doc{"int x;\n\nreturn 0;"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .highlighter = &language("cpp"), .minimap = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    const float column = view.minimap_left();
    CHECK(column > 300.f);
    CHECK(column < 400.f);
    const auto bars = rects_right_of(dl, column);
    bool type_bar = false, keyword_bar = false;
    for (const auto& r : bars) {
        if (r.color == View::minimap_tint(theme.syntax_type)) type_bar = true;
        if (r.color == View::minimap_tint(theme.syntax_keyword)) keyword_bar = true;
    }
    CHECK(type_bar);
    CHECK(keyword_bar);
    // the text no longer reaches under the minimap
    REQUIRE(text_cmd(dl, "int"));
    CHECK(text_cmd(dl, "int")->origin.x.raw() < column);
}

TEST_CASE("the minimap's band marks what is in sight, and follows the scroll on a long file") {
    Document doc{many_lines(5000)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .minimap = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(view.minimap_first() == 0);
    view.scroll = core::DY{1e9f};
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(view.minimap_first() + view.minimap_rows() >= 5000);   // the end of the file is shown
    bool band = false;
    for (const auto& r : rects_right_of(dl, view.minimap_left()))
        if (r.color == theme.scrollbar_thumb) band = true;
    CHECK(band);
}

TEST_CASE("a click in the minimap scrolls the editor there") {
    Document doc{many_lines(1000)};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .minimap = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const core::Point p{core::X{ed.view.minimap_left() + 5.f}, core::Y{100.f}};   // well down the map
    ed.handle(input::MouseButton{p, input::buttons::left, true}, nullptr);
    ed.handle(input::MouseButton{p, input::buttons::left, false}, nullptr);
    CHECK(ed.view.scroll.raw() > 0.f);
    CHECK(ed.caret() == Position{0, 0});   // the caret stays: the minimap only scrolls
}

namespace {
struct WithMap {
    Document doc{"int main() {}"};
    void view(app::ViewBuilder& vb) { vb.code_editor(doc, "cpp"); }
};
} // namespace

TEST_CASE("vb.code_editor shows a minimap") {
    WithMap m;
    app::WidgetTree tree{m};
    tree.set_text_measurer(&fixed);
    auto snap = tree.build_snapshot(600, 300, 1);
    bool bar = false;
    for (const auto& dl : snap->draw_lists)
        for (const auto& c : dl->commands)
            if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == View::minimap_tint(tree.theme().syntax_type)) bar = true;
    CHECK(bar);
}

TEST_CASE("the minimap's band is grabbed and dragged: no jump on the press, then it follows the pointer") {
    Document doc{many_lines(40)};   // the whole file fits in the minimap (105 rows of 2 px)
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .minimap = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    ed.view.scroll = core::DY{21.f * 10};   // block 10 at the top
    dl.clear();
    ed.view.draw(dl, window, theme);
    const float before = ed.view.scroll.raw();
    const float x = ed.view.minimap_left() + 5.f;
    const float band_y = ed.view.minimap_band_top() + 3.f;
    ed.handle(input::MouseButton{core::Point{core::X{x}, core::Y{band_y}}, input::buttons::left, true}, nullptr);
    CHECK(ed.view.scroll.raw() == doctest::Approx(before));   // grabbed, not jumped
    ed.handle(input::MouseMove{core::Point{core::X{x}, core::Y{band_y + 20.f}}, input::buttons::left_mask}, nullptr);
    // 20 px of minimap at 2 px a line: ten lines further down
    CHECK(ed.view.scroll.raw() == doctest::Approx(before + 10 * 21.f).epsilon(0.02));
    ed.handle(input::MouseButton{core::Point{core::X{x}, core::Y{band_y + 20.f}}, input::buttons::left, false}, nullptr);
}

TEST_CASE("on a file longer than the minimap, the band's travel spans the whole file") {
    Document doc{many_lines(5000)};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .minimap = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const float x = ed.view.minimap_left() + 5.f;
    const float band_y = ed.view.minimap_band_top() + 2.f;
    ed.handle(input::MouseButton{core::Point{core::X{x}, core::Y{band_y}}, input::buttons::left, true}, nullptr);
    ed.handle(input::MouseMove{core::Point{core::X{x}, core::Y{1000.f}}, input::buttons::left_mask}, nullptr);
    CHECK(ed.view.scroll.raw() == doctest::Approx(5001 * 21.f - 210.f));   // past the bottom: the end (5,001 blocks: a last empty one)
}

TEST_CASE("the gutter is tinted and divided from the text, with room on both sides of the divider") {
    Document doc{"one\ntwo"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::optional<render::FilledRect> tint, divider;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c)) {
            if (r->color == theme.gutter) tint = *r;
            if (r->color == theme.divider && r->rect.extent.w.raw() == 1.f) divider = *r;
        }
    REQUIRE(tint);
    REQUIRE(divider);
    CHECK(tint->rect.extent.h.raw() == doctest::Approx(window.h.raw()));
    const float number_right = text_cmd(dl, "1")->origin.x.raw() + 10.f;
    const float line_x = divider->rect.origin.x.raw();
    const float text_x = text_cmd(dl, "one")->origin.x.raw();
    CHECK(line_x - number_right >= 5.f);   // a gap before the divider
    CHECK(text_x - line_x >= 5.f);         // and after it
}

namespace {
struct Snippet {
    Document doc{"vb.widget(volume);  // a slider"};
    void view(app::ViewBuilder& vb) { vb.code_view(doc, "cpp").rows(1); }
};
} // namespace

TEST_CASE("vb.code_view: read-only code in its colors, with no gutter or minimap") {
    Snippet s;
    app::WidgetTree tree{s};
    tree.set_text_measurer(&fixed);
    auto snap = tree.build_snapshot(400, 100, 1);
    tree.clear_dirty();
    bool comment = false, number = false, map = false;
    for (const auto& dl : snap->draw_lists)
        for (const auto& c : dl->commands) {
            if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "// a slider") comment = t->color == tree.theme().syntax_comment;
            if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "1") number = true;
            if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == tree.theme().gutter) map = true;
        }
    CHECK(comment);
    CHECK_FALSE(number);
    CHECK_FALSE(map);
    app::widget_detail::route_event(tree, snap.get(), input::MouseButton{core::Point{core::X{50}, core::Y{10}}, input::buttons::left, true});
    app::widget_detail::route_event(tree, snap.get(), input::MouseButton{core::Point{core::X{50}, core::Y{10}}, input::buttons::left, false});
    app::widget_detail::route_event(tree, snap.get(), input::TextInput{"x"});
    CHECK(s.doc.text() == "vb.widget(volume);  // a slider");   // read-only
}

// --- Diagnostics, completion, hover, caret: what an IDE binding uses -----------------------

namespace {
std::vector<render::FilledRect> rects_of(const render::DrawList& dl, render::Color color) {
    std::vector<render::FilledRect> out;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == color) out.push_back(*r);
    return out;
}
std::vector<render::Circle> circles_of(const render::DrawList& dl, render::Color color) {
    std::vector<render::Circle> out;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::Circle>(&c); r && r->color == color) out.push_back(*r);
    return out;
}
} // namespace

TEST_CASE("a mark underlines its range in its kind's colour, and dots the gutter") {
    Document doc{"alpha\nbeta\ngamma"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    doc.set_marks({{{{0, 0}, {0, 2}}, MarkKind::error, "bad"},
                   {{{1, 0}, {1, 3}}, MarkKind::warning, "careful"},
                   {{{2, 1}, {2, 4}}, MarkKind::info, "note"}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    const auto error = rects_of(dl, theme.error);
    const auto warning = rects_of(dl, theme.warning);
    const auto info = rects_of(dl, theme.info);
    REQUIRE_FALSE(error.empty());
    REQUIRE_FALSE(warning.empty());
    REQUIRE_FALSE(info.empty());
    CHECK(error.front().rect.extent.h.raw() == doctest::Approx(2.f));   // a rule, not a highlight
    CHECK(warning.front().rect.origin.x.raw() == doctest::Approx(text_cmd(dl, "beta")->origin.x.raw()));
    CHECK(warning.front().rect.extent.w.raw() == doctest::Approx(30.f));   // three characters
    CHECK(info.front().rect.origin.x.raw() > text_cmd(dl, "gamma")->origin.x.raw());

    CHECK_FALSE(circles_of(dl, theme.error).empty());   // one dot per marked line
    CHECK_FALSE(circles_of(dl, theme.warning).empty());
    CHECK_FALSE(circles_of(dl, theme.info).empty());
}

TEST_CASE("a mark moves with an edit before its line, and clears when an edit touches it") {
    Document doc{"one\ntwo\nthree"};
    doc.set_marks({{{{2, 0}, {2, 3}}, MarkKind::error, "bad"}});
    doc.insert({0, 0}, "zero\n");   // a new first line: the mark's line moves down
    REQUIRE(doc.marks().size() == 1);
    CHECK(doc.marks().front().range.begin.block == 3);
    CHECK(doc.marks().front().range.end.block == 3);
    doc.insert({3, 0}, "X");   // an edit on the marked line: the mark goes
    CHECK(doc.marks().empty());
}

TEST_CASE("a press on the gutter reports its line and leaves the caret alone; a press on the text does not") {
    Document doc{"first\nsecond\nthird"};
    std::vector<std::size_t> clicked;
    doc.set_gutter_click([&](const Document&, std::size_t block) { clicked.push_back(block); });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const float y = ed.view.caret_rect({1, 0}).origin.y.raw() + 2.f;

    CHECK(ed.handle(input::MouseButton{core::Point{core::X{5.f}, core::Y{y}}, input::buttons::left, true}, nullptr));
    CHECK(clicked == std::vector<std::size_t>{1});
    CHECK(ed.caret() == Position{0, 0});
    CHECK(ed.selection().empty());

    (void)ed.handle(input::MouseButton{core::Point{core::X{60.f}, core::Y{y}}, input::buttons::left, true}, nullptr);
    CHECK(clicked.size() == 1);
    CHECK(ed.caret().block == 1);
}

TEST_CASE("a click on a header word calls the phantom click with its tag and word; the caret stays") {
    Document doc{"first\nsecond"};
    doc.set_phantom_lines({PhantomLine{1, PhantomKind::header, {"alpha", "beta"}, 7}});
    std::vector<std::pair<std::int64_t, std::size_t>> clicked;
    doc.set_phantom_click([&](std::int64_t tag, std::size_t word, const std::string&) { clicked.emplace_back(tag, word); });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const float header_y = ed.view.caret_rect({0, 0}).origin.y.raw() + 21.f + 10.f;
    const auto press = [&](float x, float y) {
        return ed.handle(input::MouseButton{core::Point{core::X{x}, core::Y{y}}, input::buttons::left, true}, nullptr);
    };

    CHECK(press(10.f, header_y));
    CHECK(clicked == std::vector<std::pair<std::int64_t, std::size_t>>{{7, 0}});
    CHECK(ed.caret() == Position{0, 0});
    CHECK(ed.selection().empty());

    float second_word_x = 10.f;
    while (second_word_x < 400.f && !(ed.view.phantom_at({core::X{second_word_x}, core::Y{header_y}}) &&
                                      ed.view.phantom_at({core::X{second_word_x}, core::Y{header_y}})->word == 1))
        second_word_x += 4.f;
    (void)press(second_word_x, header_y);
    CHECK(clicked.size() == 2);
    CHECK(clicked.back() == std::pair<std::int64_t, std::size_t>{7, 1});

    (void)press(10.f, ed.view.caret_rect({1, 0}).origin.y.raw() + 2.f);   // plain text: the caret moves
    CHECK(clicked.size() == 2);
    CHECK(ed.caret().block == 1);
}

TEST_CASE("a double click on a header word runs the phantom click once and selects nothing") {
    Document doc{"first\nsecond"};
    doc.set_phantom_lines({PhantomLine{1, PhantomKind::header, {"alpha", "beta"}, 7}});
    std::vector<std::string> clicked;
    doc.set_phantom_click([&](std::int64_t, std::size_t, const std::string& text) { clicked.push_back(text); });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const float header_y = ed.view.caret_rect({0, 0}).origin.y.raw() + 21.f + 10.f;
    for (const int clicks : {1, 2})
        (void)ed.handle(input::MouseButton{core::Point{core::X{10.f}, core::Y{header_y}}, input::buttons::left, true, 0, static_cast<std::uint8_t>(clicks)},
                        nullptr);
    CHECK(clicked == std::vector<std::string>{"alpha"});
    CHECK(ed.selection().empty());
}

TEST_CASE("a press on the gutter below the last line, or a double click, is not a toggle") {
    Document doc{"first\nsecond"};
    std::vector<std::size_t> clicked;
    doc.set_gutter_click([&](const Document&, std::size_t block) { clicked.push_back(block); });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);

    const core::Point below{core::X{5.f}, core::Y{window.h.raw() - 5.f}};
    CHECK(ed.handle(input::MouseButton{below, input::buttons::left, true}, nullptr));   // swallowed: no caret either
    CHECK(clicked.empty());
    CHECK(ed.caret() == Position{0, 0});

    const core::Point on_first{core::X{5.f}, core::Y{2.f}};
    (void)ed.handle(input::MouseButton{on_first, input::buttons::left, true, 0, 1}, nullptr);
    (void)ed.handle(input::MouseButton{on_first, input::buttons::left, true, 0, 2}, nullptr);
    CHECK(clicked == std::vector<std::size_t>{0});
}

TEST_CASE("setting the paused line again scrolls back to it") {
    std::string text;
    for (int i = 0; i < 100; ++i) text += "line " + std::to_string(i) + "\n";
    Document doc{text};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    doc.set_paused_line(80);
    const float there = view.scroll.raw();
    REQUIRE(there > 0.f);
    view.scroll = core::DY{0};
    doc.set_paused_line(80);
    CHECK(view.scroll.raw() == doctest::Approx(there));
}

TEST_CASE("a breakpoint mark draws a filled dot on its line, a disabled one a hollow dot, and it wins over a diagnostic") {
    Document doc{"alpha\nbeta\ngamma"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint}, {2, GutterMarkKind::breakpoint_disabled}});
    doc.set_marks({{{{1, 0}, {1, 2}}, MarkKind::error, "bad"}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    const auto dots = circles_of(dl, theme.breakpoint);
    REQUIRE(dots.size() == 2);
    const float middle1 = view.caret_rect({1, 0}).origin.y.raw() + 0.5f * view.caret_rect({1, 0}).extent.h.raw();
    CHECK(dots[0].center.y.raw() == doctest::Approx(middle1));
    CHECK(dots[0].thickness == 0.f);
    CHECK(dots[1].thickness > 0.f);
    CHECK(circles_of(dl, theme.error).empty());   // the diagnostic on line 1 gives way
}

TEST_CASE("a breakpoint moves with a line inserted above it and survives typing on its line") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{2, GutterMarkKind::breakpoint}});
    doc.insert({0, 0}, "zero\n");
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front().block == 3);
    doc.insert({3, 0}, "X");
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front().block == 3);
}

TEST_CASE("an edit that moves or drops a breakpoint tells the observer; the app's own set does not") {
    Document doc{"one\ntwo\nthree"};
    std::vector<std::vector<GutterMark>> seen;
    auto conn = doc.on_gutter_marks_edited().connect([&](const std::vector<GutterMark>& m) { seen.push_back(m); });
    doc.set_gutter_marks({{2, GutterMarkKind::breakpoint}});
    CHECK(seen.empty());
    doc.insert({0, 0}, "zero\n");
    REQUIRE(seen.size() == 1);
    CHECK(seen[0] == std::vector<GutterMark>{{3, GutterMarkKind::breakpoint}});
    doc.insert({3, 0}, "X");   // typing on the line moves nothing
    CHECK(seen.size() == 1);
}

TEST_CASE("a breakpoint's tag travels with it through moves, and goes with a deleted line") {
    Document doc{"one\ntwo\nthree\nfour"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 10}, {3, GutterMarkKind::logpoint, 30}, {2, GutterMarkKind::breakpoint}});
    doc.insert({0, 0}, "zero\n");
    CHECK(doc.gutter_marks()[0] == GutterMark{2, GutterMarkKind::breakpoint, 10});
    CHECK(doc.gutter_marks()[1].tag == 30);
    CHECK_FALSE(doc.gutter_marks()[2].tag.has_value());
    doc.erase({{1, 0}, {2, 0}});   // the unmarked line "one" goes: "two" keeps its dot
    REQUIRE(doc.gutter_marks().size() == 3);
    CHECK(doc.gutter_marks()[0] == GutterMark{1, GutterMarkKind::breakpoint, 10});
    CHECK(doc.gutter_marks()[1] == GutterMark{3, GutterMarkKind::logpoint, 30});
}

TEST_CASE("deleting a whole marked line takes its mark and tag; the next line keeps its own") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 10}, {2, GutterMarkKind::logpoint, 30}});
    doc.erase({{1, 0}, {2, 0}});   // "two\n"
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks()[0] == GutterMark{1, GutterMarkKind::logpoint, 30});
}

TEST_CASE("Backspace at the start of a line keeps the mark of the line above") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{0, GutterMarkKind::breakpoint, 5}, {1, GutterMarkKind::logpoint, 6}});
    doc.erase({{0, 3}, {1, 0}});
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks()[0] == GutterMark{0, GutterMarkKind::breakpoint, 5});
}

TEST_CASE("the paused line follows a deleted line the same way") {
    Document doc{"one\ntwo\nthree"};
    doc.set_paused_line(1);
    doc.erase({{0, 0}, {1, 0}});   // the unmarked line before it goes
    CHECK(doc.paused_line() == std::optional<std::size_t>{0});
    doc.set_paused_line(0);
    doc.erase({{0, 0}, {1, 0}});   // the paused line itself goes
    CHECK(doc.paused_line() == std::nullopt);
}

TEST_CASE("a breakpoint's tag survives a line split and a line join") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{2, GutterMarkKind::breakpoint, 7}});
    doc.insert({0, 1}, "\n");
    CHECK(doc.gutter_marks().front() == GutterMark{3, GutterMarkKind::breakpoint, 7});
    doc.erase({{0, 1}, {1, 0}});
    CHECK(doc.gutter_marks().front() == GutterMark{2, GutterMarkKind::breakpoint, 7});
}

TEST_CASE("Enter at the start of a marked line takes the mark and its tag down with the text") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 9}});
    doc.insert({1, 0}, "\n");
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front() == GutterMark{2, GutterMarkKind::breakpoint, 9});
}

TEST_CASE("Enter in the middle or at the end of a marked line leaves the mark where it is") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint}});
    doc.insert({1, 1}, "\n");
    CHECK(doc.gutter_marks().front().block == 1);
    doc.insert({1, 1}, "\n");   // now "t" is line 1: its end
    CHECK(doc.gutter_marks().front().block == 1);
}

TEST_CASE("pasting whole lines at the start of a marked line moves the mark down by their count") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint}});
    doc.insert({1, 0}, "a\nb\n");
    CHECK(doc.gutter_marks().front().block == 3);
}

TEST_CASE("Enter at the start of an empty marked line keeps its mark") {
    Document doc{"one\n\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint}});
    doc.insert({1, 0}, "\n");
    CHECK(doc.gutter_marks().front().block == 1);
}

TEST_CASE("the paused line follows a split at the start of the line") {
    Document doc{"one\ntwo\nthree"};
    doc.set_paused_line(1);
    doc.insert({1, 0}, "\n");
    CHECK(doc.paused_line() == std::optional<std::size_t>{2});
}

TEST_CASE("undoing and redoing a split at the start of a line move the mark with it") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 9}});
    doc.insert({1, 0}, "\n");
    REQUIRE(doc.undo());
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front() == GutterMark{1, GutterMarkKind::breakpoint, 9});
    REQUIRE(doc.redo());
    CHECK(doc.gutter_marks().front() == GutterMark{2, GutterMarkKind::breakpoint, 9});
}

namespace {
void check_mark_round_trip(Document& doc, std::size_t from, std::size_t to, std::int64_t tag) {
    const GutterMark at_from{from, GutterMarkKind::breakpoint, tag}, at_to{to, GutterMarkKind::breakpoint, tag};
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front() == at_to);
    REQUIRE(doc.undo());
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front() == at_from);
    REQUIRE(doc.redo());
    REQUIRE(doc.gutter_marks().size() == 1);
    CHECK(doc.gutter_marks().front() == at_to);
}
}

TEST_CASE("undo and redo keep the mark when a prefix is replaced by Enter at the start of a line") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 5}});
    doc.replace({{1, 0}, {1, 2}}, "\n");
    check_mark_round_trip(doc, 1, 2, 5);
}

TEST_CASE("undo and redo keep the mark through two pastes at the start of the same line") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 5}});
    doc.insert({1, 0}, "a\nb\n");
    doc.insert({3, 0}, "a\nb\n");
    check_mark_round_trip(doc, 1, 5, 5);
}

TEST_CASE("undo and redo keep the mark through two Enters at the start of the same line") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{1, GutterMarkKind::breakpoint, 5}});
    doc.insert({1, 0}, "\n");
    doc.insert({2, 0}, "\n");
    check_mark_round_trip(doc, 1, 3, 5);
}

TEST_CASE("undoing an erase from the start of a line puts the mark back on its line") {
    Document doc{"one\ntwo\nthree"};
    doc.set_gutter_marks({{2, GutterMarkKind::breakpoint, 5}});
    doc.erase({{1, 0}, {2, 0}});
    check_mark_round_trip(doc, 2, 1, 5);
}

TEST_CASE("the paused line has a background across its line, and setting it scrolls it into view") {
    std::string text;
    for (int i = 0; i < 100; ++i) text += "line " + std::to_string(i) + "\n";
    Document doc{text};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    render::DrawList first;
    view.draw(first, window, theme);
    CHECK(rects_of(first, theme.paused_line).empty());

    doc.set_paused_line(1);
    render::DrawList dl;
    view.draw(dl, window, theme);
    const auto bands = rects_of(dl, theme.paused_line);
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].rect.origin.y.raw() == doctest::Approx(view.caret_rect({1, 0}).origin.y.raw()));
    CHECK(bands[0].rect.extent.h.raw() == doctest::Approx(view.caret_rect({1, 0}).extent.h.raw()));
    CHECK(bands[0].rect.extent.w.raw() > 100.f);

    doc.set_paused_line(80);
    CHECK(view.scroll.raw() > 0.f);
    render::DrawList scrolled;
    view.draw(scrolled, window, theme);
    CHECK(rects_of(scrolled, theme.paused_line).size() == 1);

    doc.set_paused_line(std::nullopt);
    render::DrawList none;
    view.draw(none, window, theme);
    CHECK(rects_of(none, theme.paused_line).empty());
}

TEST_CASE("a document completer is asked when completion opens, and a refresh re-asks it") {
    Document doc{"pri"};
    int asks = 0;
    bool more = false;
    doc.set_completer([&](const Document&, Position) {
        ++asks;
        std::vector<Completion> items{{"printf", "printf", "int printf(...)"}};
        if (more) items.push_back({"print", "print", ""});
        return items;
    });
    Editor ed{doc};
    ed.handle(input::KeyPress{input::keys::space, input::mods::ctrl}, nullptr);
    REQUIRE(ed.completing());
    CHECK(asks == 1);
    REQUIRE(ed.completing()->items.size() == 1);
    CHECK(ed.completing()->items.front().label == "printf");

    more = true;
    doc.refresh_completion();   // the source has a later answer: the open list follows
    REQUIRE(ed.completing());
    CHECK(asks == 2);
    CHECK(ed.completing()->items.size() == 2);
}

TEST_CASE("a completer that answers later opens the list when its answer arrives") {
    Document doc{""};
    bool ready = false;
    doc.set_completer([&](const Document&, Position) {
        std::vector<Completion> items;
        if (ready) items.push_back({"printf", "printf", ""});
        return items;
    });
    Editor ed{doc};
    ed.handle(input::TextInput{"p"}, nullptr);
    CHECK_FALSE(ed.completing());   // the language server has not answered yet

    ready = true;
    doc.refresh_completion();
    REQUIRE(ed.completing());
    CHECK(ed.completing()->items.front().label == "printf");
}

TEST_CASE("a later answer opens nothing once the caret moved or a key was pressed") {
    Document doc{"x"};
    bool ready = false;
    doc.set_completer([&](const Document&, Position) {
        std::vector<Completion> items;
        if (ready) items.push_back({"printf", "printf", ""});
        return items;
    });
    Editor ed{doc};
    ed.handle(input::KeyPress{input::keys::end, 0}, nullptr);
    ed.handle(input::TextInput{"p"}, nullptr);
    ed.handle(input::KeyPress{input::keys::left, 0}, nullptr);
    ready = true;
    doc.refresh_completion();
    CHECK_FALSE(ed.completing());

    ready = false;
    ed.handle(input::KeyPress{input::keys::end, 0}, nullptr);
    ed.handle(input::TextInput{"r"}, nullptr);
    ed.handle(input::KeyPress{input::keys::escape, 0}, nullptr);
    ready = true;
    doc.refresh_completion();
    CHECK_FALSE(ed.completing());
}

TEST_CASE("the hover source is asked once the pointer rests, and again after a refresh") {
    Document doc{"hello world"};
    std::optional<Position> asked;
    bool answer = false;
    doc.set_hover([&](const Document&, Position p) {
        asked = p;
        return answer ? std::string{"greeting"} : std::string{};
    });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);

    const core::Point p{core::X{21.f}, core::Y{5.f}};   // over "l" of hello (10 px a character)
    CHECK(ed.handle(input::MouseMove{p, 0}, nullptr));
    CHECK(ed.hover_text().empty());   // not yet: the pointer has to rest
    auto wake = ed.hover_wake();
    REQUIRE(wake);
    ed.hover_tick(*wake);
    REQUIRE(asked);
    CHECK(asked->block == 0);
    CHECK(asked->byte == 2);
    CHECK(ed.hover_text().empty());

    answer = true;
    doc.refresh_hover();   // the source's answer arrived: ask again at once
    ed.hover_tick(std::chrono::steady_clock::now());
    CHECK(ed.hover_text() == "greeting");

    CHECK_FALSE(ed.handle(input::MouseMove{p, 0}, nullptr));   // the same spot: the rest goes on
    ed.hover_clear();
    CHECK(ed.hover_text().empty());
}

namespace {
// The hover asked and answered at once at (21, 5): over "hello".
void rest(Editor& ed) {
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    (void)ed.handle(input::MouseMove{core::Point{core::X{21.f}, core::Y{5.f}}, 0}, nullptr);
    auto wake = ed.hover_wake();
    REQUIRE(wake);
    ed.hover_tick(*wake);
}
} // namespace

TEST_CASE("a hover stays while the pointer moves within its word, and goes with the word") {
    Document doc{"hello world"};
    int asked = 0;
    doc.set_hover([&](const Document&, Position) { ++asked; return std::string{"greeting"}; });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    REQUIRE(ed.hover_text() == "greeting");
    const auto at = [](float x) { return input::MouseMove{core::Point{core::X{x}, core::Y{5.f}}, 0}; };
    for (const float x : {31.f, 41.f, 12.f}) {
        CHECK_FALSE(ed.handle(at(x), nullptr));   // another letter of "hello": nothing to draw again
        CHECK(ed.hover_text() == "greeting");
        CHECK_FALSE(ed.hover_wake());
    }
    CHECK(asked == 1);
    CHECK(ed.handle(at(81.f), nullptr));   // "world"
    CHECK(ed.hover_text().empty());
    CHECK(ed.hover_wake());
}

TEST_CASE("an answer that is late for one word does not open a hover over the next before the pointer rests there") {
    Document doc{"hello world"};
    doc.set_hover([&](const Document&, Position p) { return p.byte > 5 ? std::string{"earth"} : std::string{}; });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    (void)ed.handle(input::MouseMove{core::Point{core::X{81.f}, core::Y{5.f}}, 0}, nullptr);
    const auto due = ed.hover_wake();
    REQUIRE(due);
    doc.refresh_hover();   // the answer for "hello"
    CHECK(ed.hover_wake() == due);   // and not at once
    ed.hover_tick(*due);
    CHECK(ed.hover_text() == "earth");
}

TEST_CASE("an answer that comes while the pointer moves on within the word is shown") {
    Document doc{"hello world"};
    std::string answer;
    doc.set_hover([&](const Document&, Position) { return answer; });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    answer = "greeting";
    doc.refresh_hover();
    (void)ed.handle(input::MouseMove{core::Point{core::X{31.f}, core::Y{5.f}}, 0}, nullptr);
    ed.hover_tick(std::chrono::steady_clock::now());
    CHECK(ed.hover_text() == "greeting");
}

TEST_CASE("a pointer over the gutter asks the gutter source for the line, not the text source") {
    Document doc{"first\nsecond"};
    std::optional<std::size_t> gutter_block;
    bool text_asked = false;
    doc.set_hover([&](const Document&, Position) { text_asked = true; return std::string{"text"}; });
    doc.set_gutter_hover([&](const Document&, std::size_t block) {
        gutter_block = block;
        return std::string{"line warning"};
    });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);

    const core::Point in_gutter{core::X{5.f}, core::Y{ed.view.caret_rect({1, 0}).origin.y.raw() + 2.f}};
    CHECK(ed.handle(input::MouseMove{in_gutter, 0}, nullptr));
    auto wake = ed.hover_wake();
    REQUIRE(wake);
    ed.hover_tick(*wake);
    CHECK(gutter_block == 1);
    CHECK_FALSE(text_asked);
    CHECK(ed.hover_text() == "line warning");

    const core::Point in_text{core::X{60.f}, in_gutter.y};
    CHECK(ed.handle(input::MouseMove{in_text, 0}, nullptr));   // text again: the gutter's answer goes
    CHECK(ed.hover_text().empty());
    ed.hover_tick(*ed.hover_wake());
    CHECK(text_asked);
    CHECK(ed.hover_text() == "text");
}

TEST_CASE("a gutter source alone shows nothing over the text, and a refresh asks it again") {
    Document doc{"hello"};
    std::string answer;
    doc.set_gutter_hover([&](const Document&, std::size_t) { return answer; });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    (void)ed.handle(input::MouseMove{core::Point{core::X{5.f}, core::Y{5.f}}, 0}, nullptr);
    ed.hover_tick(*ed.hover_wake());
    CHECK(ed.hover_text().empty());
    answer = "late";
    doc.refresh_hover();
    ed.hover_tick(std::chrono::steady_clock::now());
    CHECK(ed.hover_text() == "late");
}

TEST_CASE("without a hover format the tooltip draws the source's text as it is") {
    Document doc{"hello world"};
    doc.set_hover([](const Document&, Position) { return std::string{"**greeting**"}; });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    render::DrawList dl;
    ed.draw_hover(dl, window, theme);
    CHECK(text_cmd(dl, "**greeting**"));
}

TEST_CASE("a hover format turns the text into a document, drawn in the tooltip") {
    Document doc{"hello world"};
    doc.set_hover([](const Document&, Position) { return std::string{"**greeting**"}; });
    int formatted = 0;
    doc.set_hover_format([&](std::string_view text) {
        ++formatted;
        return Document{std::string{text.substr(2, text.size() - 4)} + "\nsecond line"};
    });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    render::DrawList dl;
    ed.draw_hover(dl, window, theme);
    const auto* first = text_cmd(dl, "greeting");
    const auto* second = text_cmd(dl, "second line");
    REQUIRE(first);
    REQUIRE(second);
    CHECK(second->origin.y.raw() > first->origin.y.raw());
    CHECK_FALSE(text_cmd(dl, "**greeting**"));

    render::DrawList again;
    ed.draw_hover(again, window, theme);
    CHECK(formatted == 1);   // once per answer, not once per frame
    ed.hover_clear();
    render::DrawList cleared;
    ed.draw_hover(cleared, window, theme);
    CHECK(cleared.commands.empty());
}

TEST_CASE("a hover card is as wide as its code drawn in the monospace font: no wrap") {
    struct MonoWider : ui::TextMeasurer {
        float width(std::string_view s, float, render::FontStyle f) const override {
            return (f.family == render::FontRole::Mono ? 14.f : 10.f) * static_cast<float>(s.size());
        }
        float line_height(float, render::FontStyle) const override { return 21.f; }
    };
    const MonoWider mono_wider;
    ui::Theme wide = theme;
    wide.measurer = &mono_wider;
    Document doc{"hello world"};
    doc.set_hover([](const Document&, Position) { return std::string{"x"}; });
    doc.set_hover_format([](std::string_view) {
        Document card{"(variable) line: int"};   // basedpyright's hover: one line of code
        card.set_kind(0, BlockKind::code, 0, "python");
        return card;
    });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    render::DrawList dl;
    ed.draw_hover(dl, window, wide);
    std::vector<float> rows;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c)) rows.push_back(t->origin.y.raw());
    REQUIRE_FALSE(rows.empty());
    CHECK(std::ranges::all_of(rows, [&](float y) { return y == rows.front(); }));
}

TEST_CASE("Ctrl+click moves the caret there and asks to follow the symbol") {
    Document doc{"hello world"};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    std::vector<Position> followed;
    auto conn = doc.on_follow().connect([&](const Position& p) { followed.push_back(p); });
    const core::Point at{core::X{71.f}, core::Y{5.f}};   // "w" of world
    CHECK(ed.handle(input::MouseButton{at, input::buttons::left, true, input::mods::ctrl}, nullptr));
    (void)ed.handle(input::MouseButton{at, input::buttons::left, false, input::mods::ctrl}, nullptr);
    REQUIRE(followed.size() == 1);
    CHECK(followed.front() == Position{0, 7});
    CHECK(ed.caret() == Position{0, 7});

    (void)ed.handle(input::MouseButton{at, input::buttons::left, true, input::mods::gui}, nullptr);
    CHECK(followed.size() == 2);   // Cmd+click on macOS

    (void)ed.handle(input::MouseButton{at, input::buttons::left, true}, nullptr);
    CHECK(followed.size() == 2);   // a plain click only moves the caret
}

TEST_CASE("doc.set_caret moves every editor showing it, and on_caret reports each move") {
    Document doc{"one\ntwo"};
    Editor ed{doc};
    std::vector<Position> seen;
    auto conn = doc.on_caret().connect([&](const Position& p) { seen.push_back(p); });
    doc.set_caret({1, 2});
    CHECK(ed.caret() == Position{1, 2});
    REQUIRE(doc.caret());
    CHECK(*doc.caret() == Position{1, 2});
    REQUIRE_FALSE(seen.empty());
    CHECK(seen.back() == Position{1, 2});
}

TEST_CASE("a caret set before any editor shows the document waits for the first one") {
    Document doc{"one\ntwo"};
    doc.set_caret({1, 2});   // go-to-definition opens a file and moves its caret in one step
    CHECK(doc.caret() == Position{1, 2});
    Editor ed{doc};
    CHECK(ed.caret() == Position{1, 2});
    Editor second{doc};
    CHECK(second.caret() == Position{0, 0});   // only the first editor takes it
}

TEST_CASE("line changes are document state; setting them repaints the views, the same ones do not") {
    Document doc{"one\ntwo"};
    int repaints = 0;
    auto conn = doc.on_marks_change().connect([&] { ++repaints; });
    const std::vector<LineChange> changes{{0, 1, LineChangeKind::modified}, {2, 0, LineChangeKind::deleted}};
    doc.set_line_changes(changes);
    CHECK(doc.line_changes() == changes);
    CHECK(repaints == 1);
    doc.set_line_changes(changes);
    CHECK(repaints == 1);
}

TEST_CASE("line coverage follows edits, and an edited line loses its own") {
    Document doc{"one\ntwo\nthree\nfour"};
    int repaints = 0;
    auto conn = doc.on_marks_change().connect([&] { ++repaints; });
    doc.set_line_coverage({{3, false}, {0, true}, {1, true}});
    CHECK(doc.line_coverage() == std::vector<LineCoverage>{{0, true}, {1, true}, {3, false}});
    CHECK(repaints == 1);

    doc.insert({1, 0}, "x");   // line 1 says something else
    CHECK(doc.line_coverage() == std::vector<LineCoverage>{{0, true}, {3, false}});
    CHECK(repaints == 2);
    doc.insert({2, 5}, "\nnew");   // a line more after the third
    CHECK(doc.line_coverage() == std::vector<LineCoverage>{{0, true}, {4, false}});
}

TEST_CASE("a caret set before the editor was drawn is in sight at its first draw") {
    std::string text;
    for (int i = 0; i < 100; ++i) text += "line " + std::to_string(i) + "\n";
    Document doc{text};
    doc.set_caret({80, 0});   // go-to-definition into a file not shown yet
    Editor ed{doc};
    render::DrawList dl;
    const core::Size size{core::Width{400}, core::Height{105}};
    ed.view.draw(dl, size, theme);
    const core::Rect caret = ed.view.caret_rect({80, 0});
    CHECK(caret.origin.y.raw() >= 0.f);
    CHECK(caret.origin.y.raw() + caret.extent.h.raw() <= size.h.raw());
}

TEST_CASE("a selection set before an editor shows the document is selected in it") {
    Document doc{"int main() {}\nvoid helper() {}"};
    doc.set_caret({1, 5});         // go-to-definition selects the name, in a file not shown yet
    doc.set_caret({1, 11}, true);
    CHECK(doc.selection() == Range{{1, 5}, {1, 11}});
    {
        Editor ed{doc};
        CHECK(ed.selected_text() == "helper");
        CHECK(ed.caret() == Position{1, 11});
        ed.set_caret({0, 4}, true);
        CHECK(doc.selection() == Range{{0, 4}, {1, 5}});   // the document reads its editor's
    }
    CHECK(doc.selection() == Range{{0, 4}, {1, 5}});       // and keeps it for the next editor
}

TEST_CASE("several carets set before an editor shows the document, or left by the one before, are all there in the next") {
    Document doc{"one two\nthree\nfour"};
    const std::vector<Range> three{{{0, 0}, {0, 3}}, {{1, 5}, {1, 0}}, {{2, 1}, {2, 1}}};
    doc.set_selections(three);
    CHECK(doc.selections() == three);
    CHECK(doc.caret() == Position{2, 1});
    {
        Editor ed{doc};
        CHECK(ed.selections() == three);
    }
    CHECK(doc.selections() == three);   // its tab was left for another one
    Editor back{doc};
    CHECK(back.selections() == three);
    Editor beside{doc};
    CHECK(beside.selections() == std::vector<Range>{{{0, 0}, {0, 0}}});
}

TEST_CASE("one caret set before an editor shows the document takes the place of several") {
    Document doc{"one two\nthree"};
    doc.set_selections({{{0, 0}, {0, 3}}, {{1, 0}, {1, 2}}});
    doc.set_caret({1, 4});
    CHECK(doc.selections() == std::vector<Range>{{{1, 4}, {1, 4}}});
    Editor ed{doc};
    CHECK(ed.selections() == std::vector<Range>{{{1, 4}, {1, 4}}});
}

TEST_CASE("the caret outlives the editor: the next editor of the document opens there") {
    Document doc{"one\ntwo"};
    {
        Editor ed{doc};   // a tab page, rebuilt or switched away from
        ed.set_caret({1, 1});
    }
    CHECK(doc.caret() == Position{1, 1});
    Editor next{doc};
    CHECK(next.caret() == Position{1, 1});
}

// --- A debugger's read-only code, line notes and more breakpoint kinds ---------------------

namespace {
struct Copied : ui::Clipboard {
    mutable std::string text;
    void set_text(std::string utf8) const override { text = std::move(utf8); }
};

struct LibraryFile {
    Document doc{"int a;\nint b;"};
    std::shared_ptr<Editor> shown;
    void view(app::ViewBuilder& vb) { shown = vb.code_editor(doc, "cpp", true).editor; }
};

// The innermost clip a text drawn with `text` was under, in the view's coordinates.
std::optional<core::Rect> clip_of(const render::DrawList& dl, std::string_view text) {
    std::vector<core::Rect> clips;
    for (const auto& c : dl.commands) {
        if (auto* p = std::get_if<render::ClipPush>(&c)) clips.push_back(clips.empty() ? p->rect : clips.back().intersect(p->rect));
        else if (std::get_if<render::ClipPop>(&c)) clips.pop_back();
        else if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text && !clips.empty()) return clips.back();
    }
    return std::nullopt;
}
} // namespace

TEST_CASE("vb.code_editor(read_only): typing, paste, delete and cut do nothing; the caret moves and copy works") {
    LibraryFile m;
    app::WidgetTree tree{m};
    tree.set_text_measurer(&fixed);
    (void)tree.build_snapshot(400, 100, 1);
    REQUIRE(m.shown);
    Copied clip;
    auto send = [&](const input::InputEvent& ev) { (void)m.shown->handle(ev, &clip); };

    send(input::TextInput{"x"});
    send(input::Paste{"pasted"});
    send(input::KeyPress{input::keys::enter, 0});
    CHECK_FALSE(m.shown->handle(input::KeyPress{input::keys::tab, 0}, &clip));   // not swallowed: focus moves on
    CHECK_FALSE(m.shown->handle(input::KeyPress{input::keys::tab, input::mods::shift}, &clip));
    send(input::KeyPress{input::keys::delete_, 0});
    send(input::KeyPress{input::keys::backspace, 0});
    CHECK(m.doc.text() == "int a;\nint b;");

    send(input::KeyPress{input::keys::down, 0});
    send(input::KeyPress{input::keys::right, 0});
    CHECK(m.shown->caret() == Position{1, 1});

    send(input::KeyPress{input::keys::a, input::mods::ctrl});
    send(input::KeyPress{input::keys::x, input::mods::ctrl});
    CHECK(clip.text == "int a;\nint b;");
    CHECK(m.doc.text() == "int a;\nint b;");
}

TEST_CASE("a line note is drawn after its line's text, two characters on, in the note colour; clearing removes it") {
    Document doc{"alpha\nbeta"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    doc.set_line_notes({{1, "x = 42"}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    const render::TextCmd* note = text_cmd(dl, "x = 42");
    REQUIRE(note);
    const core::Rect end = view.caret_rect({1, 4});
    CHECK(note->origin.x.raw() == doctest::Approx(end.origin.x.raw() + 20.f));
    CHECK(note->origin.y.raw() == doctest::Approx(end.origin.y.raw()));
    CHECK(note->color == theme.line_note);
    CHECK(doc.text() == "alpha\nbeta");

    doc.set_line_notes({});
    render::DrawList cleared;
    view.draw(cleared, window, theme);
    CHECK(text_cmd(cleared, "x = 42") == nullptr);
}

TEST_CASE("a line note takes the colour of its tone; muted is the note colour") {
    Document doc{"alpha\nbeta"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_line_notes({{0, "plain", ui::Tone::muted}, {1, "boom", ui::Tone::error}});
    render::DrawList dl;
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "plain"));
    CHECK(text_cmd(dl, "plain")->color == theme.line_note);
    REQUIRE(text_cmd(dl, "boom"));
    CHECK(text_cmd(dl, "boom")->color == theme.error);
}

TEST_CASE("the other tones use the colours of a toned list row") {
    Document doc{"a\nb\nc"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_line_notes({{0, "w", ui::Tone::warning}, {1, "i", ui::Tone::info}, {2, "n", ui::Tone::normal}});
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(text_cmd(dl, "w")->color == theme.warning);
    CHECK(text_cmd(dl, "i")->color == theme.info);
    CHECK(text_cmd(dl, "n")->color == theme.text);
}

TEST_CASE("notes joined on one line take the most severe tone") {
    Document doc{"for i in r: x = f(i)"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_line_notes({{0, "i = 3"}, {0, "boom", ui::Tone::error}, {0, "x = 9", ui::Tone::info}});
    render::DrawList dl;
    view.draw(dl, window, theme);
    REQUIRE(text_cmd(dl, "i = 3  boom  x = 9"));
    CHECK(text_cmd(dl, "i = 3  boom  x = 9")->color == theme.error);
}

TEST_CASE("a note is not text: it is not selected or copied, and moves no caret and no other line") {
    Document doc{"alpha\nbeta"};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    render::DrawList before;
    ed.view.draw(before, window, theme);
    const core::Rect caret_before = ed.view.caret_rect({1, 2});
    const core::Rect other_before = ed.view.caret_rect({0, 3});

    doc.set_line_notes({{0, "a = 1"}, {1, "b = 2"}});
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    CHECK(ed.view.caret_rect({1, 2}) == caret_before);
    CHECK(ed.view.caret_rect({0, 3}) == other_before);

    Copied clip;
    (void)ed.handle(input::KeyPress{input::keys::a, input::mods::ctrl}, &clip);
    (void)ed.handle(input::KeyPress{input::keys::c, input::mods::ctrl}, &clip);
    CHECK(clip.text == "alpha\nbeta");
}

TEST_CASE("a note too long for the view is clipped at its right edge") {
    Document doc{"alpha"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const std::string note(100, 'n');
    doc.set_line_notes({{0, note}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    const render::TextCmd* t = text_cmd(dl, note);
    REQUIRE(t);
    const auto clip = clip_of(dl, note);
    REQUIRE(clip);
    CHECK(t->origin.x.raw() + 10.f * static_cast<float>(note.size()) > clip->origin.x.raw() + clip->extent.w.raw());
    CHECK(clip->origin.x.raw() + clip->extent.w.raw() <= window.w.raw());
}

TEST_CASE("with word wrap a note goes after the line's last row") {
    Document doc{"aaaa bbbb cccc"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const core::Size narrow{core::Width{100}, core::Height{210}};
    doc.set_line_notes({{0, "n"}});
    render::DrawList dl;
    view.draw(dl, narrow, theme);

    const render::TextCmd* t = text_cmd(dl, "n");
    REQUIRE(t);
    const core::Rect last_row = view.caret_rect({0, 14});
    REQUIRE(last_row.origin.y.raw() > view.caret_rect({0, 0}).origin.y.raw());
    CHECK(t->origin.y.raw() == doctest::Approx(last_row.origin.y.raw()));
    CHECK(t->origin.x.raw() == doctest::Approx(last_row.origin.x.raw() + 20.f));
}

namespace {
// What is drawn in the gutter beside block `block`: every command whose box lies on its row, left of the text.
std::vector<render::DrawCmd> gutter_beside(View& view, const render::DrawList& dl, std::size_t block) {
    const core::Rect row = view.caret_rect({block, 0});
    const float y0 = row.origin.y.raw(), y1 = y0 + row.extent.h.raw(), x1 = row.origin.x.raw();
    std::vector<render::DrawCmd> out;
    for (const auto& c : dl.commands) {
        if (auto* r = std::get_if<render::Circle>(&c); r && r->center.y.raw() > y0 && r->center.y.raw() < y1 && r->center.x.raw() < x1) out.push_back(c);
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->rect.origin.y.raw() > y0 && r->rect.origin.y.raw() < y1 &&
                                                            r->rect.origin.x.raw() + r->rect.extent.w.raw() < x1 &&
                                                            r->color == render::Color::rgba(255, 255, 255)) out.push_back(c);
        if (auto* p = std::get_if<render::FilledPolygon>(&c); p && !p->points.empty() && p->points[0].y.raw() > y0 - 1.f && p->points[0].y.raw() < y1) out.push_back(c);
    }
    return out;
}
} // namespace

TEST_CASE("a conditional breakpoint is a red dot with a mark inside; a logpoint is a red diamond; a plain one is a dot") {
    Document doc{"alpha\nbeta\ngamma"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    doc.set_gutter_marks({{0, GutterMarkKind::breakpoint}, {1, GutterMarkKind::breakpoint_conditional}, {2, GutterMarkKind::logpoint}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    const auto plain = gutter_beside(view, dl, 0);
    const auto conditional = gutter_beside(view, dl, 1);
    const auto logpoint = gutter_beside(view, dl, 2);
    REQUIRE(plain.size() == 1);
    CHECK(std::holds_alternative<render::Circle>(plain[0]));

    REQUIRE(conditional.size() >= 2);
    CHECK(std::holds_alternative<render::Circle>(conditional[0]));
    CHECK(std::holds_alternative<render::FilledRect>(conditional[1]));

    REQUIRE(logpoint.size() == 2);   // two triangles
    for (const auto& half : logpoint) {
        const auto* triangle = std::get_if<render::FilledPolygon>(&half);
        REQUIRE(triangle);
        CHECK(triangle->points.size() == 3);
        CHECK(triangle->color == theme.breakpoint);
    }
    CHECK(circles_of(dl, theme.breakpoint).size() == 2);   // the plain dot and the conditional's, not the logpoint's
}

TEST_CASE("a bookmark is a ribbon left of the number, with the line's breakpoint or problem still shown") {
    Document doc{"alpha\nbeta\ngamma"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    doc.set_gutter_marks({{0, GutterMarkKind::bookmark}, {1, GutterMarkKind::bookmark}, {1, GutterMarkKind::breakpoint}, {2, GutterMarkKind::bookmark}});
    doc.set_marks({{{{2, 0}, {2, 5}}, prism::text::MarkKind::error}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    const float number = text_cmd(dl, "1")->origin.x.raw();
    std::vector<core::Rect> ribbons;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == theme.accent && r->rect.origin.x.raw() < number) ribbons.push_back(r->rect);
    REQUIRE(ribbons.size() == 3);
    for (const core::Rect& r : ribbons) CHECK(r.origin.x.raw() + r.extent.w.raw() <= number);
    CHECK(circles_of(dl, theme.breakpoint).size() == 1);
    CHECK(circles_of(dl, theme.error).size() == 1);

    doc.insert({0, 0}, "new\n");
    CHECK(doc.gutter_marks()[0] == GutterMark{1, GutterMarkKind::bookmark});
}

TEST_CASE("a logpoint's diamond fills whole on the software rasterizer") {
    Document doc{"alpha\nbeta"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    doc.set_gutter_marks({{1, GutterMarkKind::logpoint}});
    render::DrawList dl;
    view.draw(dl, window, theme);

    constexpr int w = 400, h = 210;
    std::vector<std::uint32_t> px(w * h);
    raster::Canvas canvas{px, w, h, w};
    canvas.clear(core::Color::rgba(0, 0, 0));
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (const auto& c : dl.commands)
        if (auto* p = std::get_if<render::FilledPolygon>(&c); p && p->color == theme.breakpoint) {
            canvas.filled_polygon(p->points, p->color);
            for (const auto& q : p->points) {
                x0 = std::min(x0, q.x.raw()); x1 = std::max(x1, q.x.raw());
                y0 = std::min(y0, q.y.raw()); y1 = std::max(y1, q.y.raw());
            }
        }
    REQUIRE(x1 > x0);
    const float cx = 0.5f * (x0 + x1), cy = 0.5f * (y0 + y1), reach = 0.3f * (x1 - x0) / 2.f;
    for (const auto& [dx, dy] : {std::pair{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}}) {
        INFO("quarter " << dx << ", " << dy);
        const int x = static_cast<int>(cx + dx * reach), y = static_cast<int>(cy + dy * reach);
        CHECK(px[static_cast<std::size_t>(y) * w + x] != 0xFF000000u);
    }
}

TEST_CASE("a read-only rich editor's Backspace does not turn a heading into a paragraph") {
    Document doc{"title"};
    doc.set_kind(0, BlockKind::heading, 1);
    Editor ed{doc, {.read_only = true, .rich = true}};
    (void)ed.handle(input::KeyPress{input::keys::backspace, 0}, nullptr);
    CHECK(doc[0].kind == BlockKind::heading);
}

TEST_CASE("several notes on one line are joined into one, two spaces apart") {
    Document doc{"for i in r: x = f(i)"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_line_notes({{0, "i = 3"}, {0, "x = 9"}});
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(text_cmd(dl, "i = 3  x = 9") != nullptr);
}

namespace {
struct TwoLogs {
    Document first{"ab\nab"}, second{"cd"};
    std::shared_ptr<Editor> editor;
    void view(app::ViewBuilder& vb) {
        editor = vb.log_view(first).editor;
        vb.log_view(second);
    }
};
} // namespace

TEST_CASE("Tab leaves a log_view with the find bar open and the text focused, and stays in a focused box") {
    TwoLogs model;
    app::WidgetTree tree{model};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    const auto route = [&](const input::InputEvent& ev) { app::widget_detail::route_event(tree, snap.get(), ev); };
    const core::Point in_text{core::X{20}, core::Y{10}};
    route(input::MouseButton{in_text, input::buttons::left, true});
    route(input::MouseButton{in_text, input::buttons::left, false});
    const auto log_id = tree.focused_id();
    REQUIRE(log_id != 0);

    route(input::KeyPress{input::keys::f, input::mods::ctrl});
    REQUIRE(model.editor->find_bar().has_value());
    route(input::KeyPress{input::keys::tab, 0});
    CHECK(tree.focused_id() == log_id);   // a box has the focus: Tab stays in the bar

    model.editor->focus_find(FindBar::Focus::text);
    route(input::KeyPress{input::keys::tab, 0});
    CHECK(tree.focused_id() != log_id);
}

namespace {
struct Pair {
    Document first{"x\ny"}, second{"b a b"};
    void view(app::ViewBuilder& vb) {
        vb.code_editor(first, "");
        vb.code_editor(second, "");
    }
};

bool shows_text(const render::SceneSnapshot& snap, std::string_view text) {
    const auto in = [&](const render::DrawList& dl) { return text_cmd(dl, text) != nullptr; };
    return in(snap.overlay) || std::ranges::any_of(snap.draw_lists, [&](const auto& dl) { return in(*dl); });
}

void click_in(app::WidgetTree& tree, const render::SceneSnapshot* snap, float x, float y) {
    const core::Point p{core::X{x}, core::Y{y}};
    app::widget_detail::route_event(tree, snap, input::MouseButton{p, input::buttons::left, true});
    app::widget_detail::route_event(tree, snap, input::MouseButton{p, input::buttons::left, false});
}
} // namespace

TEST_CASE("doc.open_find from the app draws the bar and gives its editor the keyboard") {
    Pair m;
    app::WidgetTree tree{m};
    tree.set_text_measurer(&fixed);
    auto snap = tree.build_snapshot(800, 300, 1);
    tree.clear_dirty();
    click_in(tree, snap.get(), 200, 30);   // the keyboard is in the first editor
    m.second.open_find("b");
    snap = tree.build_snapshot(800, 300, 2);
    CHECK(shows_text(*snap, "1 of 2"));
    app::widget_detail::route_event(tree, snap.get(), input::TextInput{"z"});
    snap = tree.build_snapshot(800, 300, 3);
    CHECK(shows_text(*snap, "No results"));
    CHECK(m.first.text() == "x\ny");
}

TEST_CASE("step_find on a closed bar draws the bar too") {
    Pair m;
    app::WidgetTree tree{m};
    tree.set_text_measurer(&fixed);
    auto snap = tree.build_snapshot(800, 300, 1);
    tree.clear_dirty();
    m.second.open_find("b");
    m.second.step_find(1);
    snap = tree.build_snapshot(800, 300, 2);
    CHECK(shows_text(*snap, "2 of 2"));
}

TEST_CASE("close_find on the document: a view shown later starts with the bar closed, the query remembered") {
    Document doc{"alpha\nbeta alpha"};
    {
        Editor gone{doc};
        gone.open_find("alpha");
    }
    doc.close_find();
    Editor again{doc};
    CHECK_FALSE(again.find_bar().has_value());
    again.open_find();
    REQUIRE(again.find_bar().has_value());
    CHECK(again.find_bar()->query.text == "alpha");
}

TEST_CASE("close_find on the document closes the bar of a view that is still there") {
    Document doc{"alpha"};
    Editor shown{doc};
    shown.open_find("alpha");
    doc.close_find();
    CHECK_FALSE(shown.find_bar().has_value());
}

TEST_CASE("without close_find a view built again keeps the bar open") {
    Document doc{"alpha"};
    {
        Editor gone{doc};
        gone.open_find("alpha");
    }
    Editor again{doc};
    CHECK(again.find_bar().has_value());
}

namespace {
// The strongest wash of the primary colour across a line whose top is at `y`; 0 without one.
int glow_at(const render::DrawList& dl, float y) {
    int most = 0;
    for (const auto& c : dl.commands)
        if (const auto* r = std::get_if<render::FilledRect>(&c); r && r->rect.origin.y.raw() == doctest::Approx(y) && r->rect.extent.w.raw() > 100.f)
            if (const auto k = r->color; k.r == theme.primary.r && k.g == theme.primary.g && k.b == theme.primary.b) most = std::max<int>(most, k.a);
    return most;
}
const ViewOptions code_look{.family = render::FontRole::Mono, .wrap = false, .padding = 0};
} // namespace

TEST_CASE("a jump puts its line in the middle of the view and selects the target") {
    Document doc{many_lines(200)};
    Editor ed{doc, {.view = code_look}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);   // ten lines of 21
    for (const std::size_t line : {std::size_t{100}, std::size_t{20}}) {   // down, then up
        doc.jump_to({{line, 4}, {line, 6}});
        dl.clear();
        ed.view.draw(dl, window, theme);
        const float top = ed.view.caret_rect({line, 0}).origin.y.raw();
        CHECK(top == doctest::Approx((210.f - 21.f) / 2.f).epsilon(0.02));
        CHECK(ed.caret() == Position{line, 4});   // at its start
        CHECK(ed.anchor() == Position{line, 6});
    }
}

TEST_CASE("a jump to a line near the middle leaves the view where it is; one at the edge moves it") {
    Document doc{many_lines(200)};
    Editor ed{doc, {.view = code_look}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    ed.view.scroll = core::DY{21.f * 50.f};   // lines 50 to 59
    doc.jump_to({{56, 0}, {56, 0}});
    CHECK(ed.view.scroll.raw() == doctest::Approx(21.f * 50.f));
    doc.jump_to({{59, 0}, {59, 0}});
    CHECK(ed.view.scroll.raw() > 21.f * 53.f);
}

TEST_CASE("a jump made before an editor shows the document centres and lights its line once shown") {
    Document doc{many_lines(200)};
    doc.jump_to({{100, 4}, {100, 6}});
    CHECK(doc.caret() == Position{100, 4});
    Editor ed{doc, {.view = code_look}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const float top = ed.view.caret_rect({100, 0}).origin.y.raw();
    CHECK(top == doctest::Approx((210.f - 21.f) / 2.f).epsilon(0.02));
    CHECK(glow_at(dl, top) > 0);
    CHECK(ed.view.glowing());
}

TEST_CASE("a jump lights its line, not another; a caret that moves, or an edit, does not") {
    Document doc{many_lines(200)};
    Editor ed{doc, {.view = code_look}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    doc.set_caret({3, 0});
    CHECK_FALSE(ed.view.glowing());
    doc.jump_to({{5, 0}, {5, 0}});
    dl.clear();
    ed.view.draw(dl, window, theme);
    CHECK(glow_at(dl, 5.f * 21.f) > 0);
    CHECK(glow_at(dl, 4.f * 21.f) == 0);
    doc.insert({0, 0}, "new\n");   // the line is elsewhere now
    CHECK_FALSE(ed.view.glowing());
}

TEST_CASE("the light holds, fades, and ends") {
    using namespace std::chrono_literals;
    CHECK(jump_glow(0ms) == 1.f);
    CHECK(jump_glow(300ms) == 1.f);
    CHECK(jump_glow(700ms) > 0.f);
    CHECK(jump_glow(700ms) < 1.f);
    CHECK(jump_glow(2s) == 0.f);
}

TEST_CASE("a jump past the end of the document goes to its end") {
    Document doc{"one\ntwo"};
    Editor ed{doc, {.view = code_look}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    doc.jump_to({{90, 4}, {91, 0}});
    ed.view.draw(dl, window, theme);
    CHECK(ed.caret() == Position{1, 3});
}

TEST_CASE("a jump to where the caret already is still draws the editor, and again until the light ends") {
    Document doc{"one\ntwo"};
    int drawn = 0;
    auto conn = doc.on_marks_change().connect([&] { ++drawn; });
    Editor ed{doc};
    doc.jump_to({{0, 0}, {0, 0}});
    CHECK(drawn == 1);
}

TEST_CASE("the line a debugger stops on and the next search hit land in the middle when they were out of sight") {
    Document doc{many_lines(200)};
    Editor ed{doc, {.view = code_look}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const auto top_of = [&](std::size_t line) { return ed.view.caret_rect({line, 0}).origin.y.raw(); };
    doc.set_paused_line(9);   // in sight, the last line: stepping does not move the text
    CHECK(ed.view.scroll.raw() == 0.f);
    doc.set_paused_line(100);
    CHECK(top_of(100) == doctest::Approx((210.f - 21.f) / 2.f).epsilon(0.02));
    ed.open_find("v150 ");
    CHECK(ed.caret().block == 150);
    CHECK(top_of(150) == doctest::Approx((210.f - 21.f) / 2.f).epsilon(0.02));
}

TEST_CASE("a bracket in a string or a comment does not pair with one of the code") {
    Document doc{"f(\")\", ')', // )\n  a);\n// (x) (\ng();  // )\n/* (one\n two) */"};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .highlighter = &language("cpp")},
                    .match_brackets = true}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    const auto pair_at = [&](Position p) {
        ed.set_caret(p);
        std::vector<Position> found;
        for (const Range& r : ed.view.marks->highlights) found.push_back(r.begin);
        return found;
    };
    CHECK(pair_at({0, 1}) == std::vector<Position>{{0, 1}, {1, 3}});   // over the three in quotes
    CHECK(pair_at({1, 3}) == std::vector<Position>{{0, 1}, {1, 3}});   // and back
    CHECK(pair_at({2, 3}) == std::vector<Position>{{2, 3}, {2, 5}});   // within a comment
    CHECK(pair_at({2, 7}).empty());                                    // another comment's is not its match
    CHECK(pair_at({4, 3}) == std::vector<Position>{{4, 3}, {5, 4}});   // one comment over two lines
}

TEST_CASE("the wheel scrolls a hover card longer than it shows; a short one leaves it to the text") {
    std::string lines = "first";
    for (int i = 0; i < 100; ++i) lines += "\nline " + std::to_string(i);
    Document doc{"hello world"};
    std::string answer = lines + "\nlast";
    doc.set_hover([&](const Document&, Position) { return answer; });
    doc.set_hover_format([](std::string_view text) { return Document{std::string{text}}; });
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    rest(ed);
    render::DrawList dl;
    ed.draw_hover(dl, window, theme);
    CHECK(text_cmd(dl, "first"));
    CHECK_FALSE(text_cmd(dl, "last"));
    REQUIRE(ed.hover_scrolls());
    CHECK(ed.handle(input::MouseScroll{core::Point{core::X{21.f}, core::Y{5.f}}, core::DX{0}, core::DY{-1000}}, nullptr));
    for (int frame = 0; frame < 2; ++frame) {   // and it stays there
        dl.clear();
        ed.draw_hover(dl, window, theme);
        CHECK(text_cmd(dl, "last"));
        CHECK_FALSE(text_cmd(dl, "first"));
    }
    ed.hover_clear();
    answer = "short";
    rest(ed);
    dl.clear();
    ed.draw_hover(dl, window, theme);
    CHECK_FALSE(ed.hover_scrolls());
}

namespace {
const EditorOptions numbered{.view = {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};

std::vector<std::string> texts_starting(const render::DrawList& dl, std::string_view with) {
    std::vector<std::string> out;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text.starts_with(with)) out.push_back(t->text);
    return out;
}
render::DrawList drawn(View& view) {
    render::DrawList dl;
    view.draw(dl, window, theme);
    return dl;
}
} // namespace

TEST_CASE("margin texts: a column as wide as the longest, left of the numbers; neighbours saying the same show it once") {
    Document doc{"a\nb\nc\nd"};
    Editor ed{doc, numbered};
    const float plain = (drawn(ed.view), ed.view.caret_rect({0, 0}).origin.x.raw());
    CHECK(doc.margin_columns() == 0);

    doc.set_margin_texts({{0, 2, "@Ann"}, {2, 1, "@Ann"}, {3, 1, "@Robert"}});
    const auto dl = drawn(ed.view);
    CHECK(texts_starting(dl, "@") == std::vector<std::string>{"@Ann", "@Robert"});
    CHECK(text_cmd(dl, "@Ann")->color == theme.text_muted);
    CHECK(ed.view.caret_rect({0, 0}).origin.x.raw() == doctest::Approx(plain + 8.5f * 10.f));
    CHECK(text_cmd(dl, "1")->origin.x.raw() >= 7 * 10.f);

    doc.set_margin_texts({});
    CHECK(texts_starting(drawn(ed.view), "@").empty());
    CHECK(ed.view.caret_rect({0, 0}).origin.x.raw() == doctest::Approx(plain));
}

TEST_CASE("a margin text past the limit ends with an ellipsis, and its tip says it whole") {
    Document doc{"a\nb"};
    Editor ed{doc, numbered};
    doc.set_margin_texts({{0, 1, "@élodie, today"}, {1, 1, "@Bo", "fix: a bug"}}, 6);
    CHECK(doc.margin_columns() == 6);
    CHECK(texts_starting(drawn(ed.view), "@") == std::vector<std::string>{"@élod\u2026", "@Bo"});
    CHECK(ed.view.margin_tip(0) == "@élodie, today");
    CHECK(ed.view.margin_tip(1) == "fix: a bug");
}

TEST_CASE("margin texts follow edits: a new line has none, a removed one takes its own along") {
    using Texts = std::vector<MarginText>;
    Document doc{"a\nb\nc\nd"};
    doc.set_margin_texts({{0, 3, "@Ann"}, {3, 1, "@Bo"}});
    int repaints = 0;
    auto conn = doc.on_marks_change().connect([&] { ++repaints; });
    doc.insert({1, 1}, "!");   // the line stays its author's
    CHECK(doc.margin_texts() == Texts{{0, 3, "@Ann"}, {3, 1, "@Bo"}});
    CHECK(repaints == 0);
    doc.insert({1, 2}, "\nnew");
    CHECK(doc.margin_texts() == Texts{{0, 2, "@Ann"}, {3, 1, "@Ann"}, {4, 1, "@Bo"}});
    CHECK(repaints == 1);
    doc.erase({{1, 0}, {2, 3}});
    CHECK(doc.margin_text_at(0)->text == "@Ann");
    doc.erase({{0, 0}, {3, 0}});
    CHECK(doc.margin_texts() == Texts{{0, 1, "@Bo"}});
}

TEST_CASE("the pointer is a beam over the text only: a hand over what a click acts on, else an arrow") {
    using enum ui::CursorShape;
    Document doc{"def f():\n    x\n    y\nend\n" + many_lines(60)};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .wrap = false, .padding = 0, .line_numbers = true, .minimap = true}}};
    doc.set_sections_by_indent(true);
    (void)drawn(ed.view);
    const float text = ed.view.caret_rect({0, 0}).origin.x.raw();
    const auto over = [&](float x, float y) {
        (void)ed.handle(input::MouseMove{core::Point{core::X{x}, core::Y{y}}, 0}, nullptr);
        return ed.cursor();
    };
    CHECK(over(text + 5.f, 5.f) == Text);
    CHECK(over(ed.view.minimap_left() + 5.f, 5.f) == Default);
    CHECK(over(2.f, 5.f) == Default);         // a number, and nobody listens
    bool triangle = false;
    for (float x = 2.f; x < text; x += 1.f) triangle = triangle || (ed.view.section_under({core::X{x}, core::Y{5.f}}) && over(x, 5.f) == Pointer);
    CHECK(triangle);
    CHECK(over(text + 5.f, -30.f) == Pointer);   // a line kept at the top
    doc.set_gutter_click([](const Document&, std::size_t) {});
    CHECK(over(2.f, 26.f) == Pointer);
    doc.close_sections();
    (void)drawn(ed.view);
    CHECK(over(ed.view.caret_rect({0, 8}).origin.x.raw() + 25.f, 5.f) == Pointer);   // what stands for the hidden lines
}

TEST_CASE("a margin text whose first lines are scrolled away shows at the first line in sight") {
    Document doc{many_lines(100)};
    Editor ed{doc, numbered};
    doc.set_margin_texts({{0, 50, "@Ann"}, {50, 50, "@Bo"}});
    (void)drawn(ed.view);
    ed.view.scroll = core::DY{40.5f * 21.f};
    const auto dl = drawn(ed.view);
    CHECK(texts_starting(dl, "@") == std::vector<std::string>{"@Ann", "@Bo"});
    CHECK(text_cmd(dl, "@Ann")->origin.y.raw() == 0.f);   // whole, on a line half out of sight
}

TEST_CASE("a press on a margin text tells the app its line; it moves no caret and toggles no breakpoint") {
    Document doc{"a\nb\nc"};
    std::vector<std::size_t> margin, gutter;
    doc.set_gutter_click([&](const Document&, std::size_t block) { gutter.push_back(block); });
    Editor ed{doc, numbered};
    doc.set_margin_texts({{0, 2, "@Ann", "commit 1"}});
    (void)drawn(ed.view);
    const auto press = [&](float x, int line) {
        return ed.handle(input::MouseButton{core::Point{core::X{x}, core::Y{21.f * static_cast<float>(line) + 5.f}}, input::buttons::left, true}, nullptr);
    };
    CHECK(press(5.f, 1));   // nobody listens
    doc.set_margin_click([&](const Document&, std::size_t block) { margin.push_back(block); });
    CHECK(press(5.f, 1));
    CHECK(press(5.f, 2));   // a line without one
    CHECK(margin == std::vector<std::size_t>{1});
    CHECK(gutter.empty());
    CHECK(press(70.f, 1));
    CHECK(gutter == std::vector<std::size_t>{1});
    CHECK(ed.caret() == Position{0, 0});

    (void)ed.handle(input::MouseMove{core::Point{core::X{5.f}, core::Y{26.f}}, 0}, nullptr);
    CHECK(ed.cursor() == ui::CursorShape::Pointer);
    ed.hover_tick(*ed.hover_wake());
    CHECK(ed.hover_text() == "commit 1");
}

TEST_CASE("going to the matching bracket, there and back, and from between two") {
    Document doc{"f(a, [b,\n \")\" c]);\ng(\"x (y z\")"};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0, .highlighter = &language("cpp")}, .match_brackets = true}};
    render::DrawList dl;
    ed.view.draw(dl, window, theme);
    ed.set_caret({0, 1});
    doc.go_to_bracket();
    CHECK(ed.caret() == Position{1, 7});
    doc.go_to_bracket();
    CHECK(ed.caret() == Position{0, 1});
    ed.set_caret({1, 5});   // before c: the innermost one open, not the quoted one
    doc.go_to_bracket();
    CHECK(ed.caret() == Position{0, 5});
    ed.set_caret({1, 5});
    doc.go_to_bracket(true);
    CHECK(ed.anchor() == Position{0, 5});
    CHECK(ed.caret() == Position{1, 7});
    ed.set_caret({2, 8});   // in a string: its own, though never closed
    doc.go_to_bracket();
    CHECK(ed.caret() == Position{2, 5});
    ed.set_caret({2, 4});   // in a string with none before: the one around it
    doc.go_to_bracket();
    CHECK(ed.caret() == Position{2, 1});
    ed.set_caret({0, 0});
    doc.go_to_bracket();   // none is open
    CHECK(ed.caret() == Position{0, 0});
}

namespace {
// Where the thin lines are: the x of each, by the line of text it is on.
std::vector<std::vector<int>> guides_of(View& view) {
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::vector<std::vector<int>> found(10);
    for (const auto& c : dl.commands)
        if (const auto* r = std::get_if<render::FilledRect>(&c); r && r->rect.extent.w.raw() == 1.f && r->color == theme.divider)
            found[static_cast<std::size_t>(r->rect.origin.y.raw() / 21.f)].push_back(static_cast<int>(r->rect.origin.x.raw()));
    return found;
}
} // namespace

TEST_CASE("a thin line at each step of the indentation, through empty lines too") {
    Document doc{"class A:\n    def f():\n\n        return 1\n\n    x = 1\n\ny = 2\n\tz"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    CHECK(guides_of(view)[3].empty());
    doc.set_indent_guides(true);
    const auto lines = guides_of(view);
    CHECK(lines[0].empty());
    CHECK(lines[1] == std::vector<int>{0});
    CHECK(lines[2] == std::vector<int>{0});       // between 4 and 8
    CHECK(lines[3] == std::vector<int>{0, 40});
    CHECK(lines[4] == std::vector<int>{0});
    CHECK(lines[5] == std::vector<int>{0});
    CHECK(lines[6].empty());                      // before what is not indented
    CHECK(lines[8] == std::vector<int>{0});       // a tab goes to the stop
    doc.set_indent({.width = 2});
    CHECK(guides_of(view)[3] == std::vector<int>{0, 20, 40, 60});
}

TEST_CASE("spaces show as dots, a tab as an arrow, a no-break space as a line of its own colour") {
    Document doc{"a  b\tc\xC2\xA0" "d "};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const auto drawn = [&] {
        render::DrawList dl;
        view.draw(dl, window, theme);
        int dots = 0, arrows = 0, unbreaking = 0;
        for (const auto& c : dl.commands) {
            if (const auto* r = std::get_if<render::FilledRect>(&c)) {
                dots += r->rect.extent.w.raw() == 2.f && r->rect.extent.h.raw() == 2.f;
                unbreaking += r->color == theme.error;
            }
            arrows += std::holds_alternative<render::Line>(c);
        }
        return std::vector<int>{dots, arrows, unbreaking};
    };
    CHECK(drawn() == std::vector<int>{0, 0, 0});
    doc.set_spaces_shown(true);
    CHECK(drawn() == std::vector<int>{3, 1, 1});
    doc.set_spaces_shown(false);
    CHECK(drawn() == std::vector<int>{0, 0, 0});
}

namespace {
struct Suggesting {
    Document doc;
    Editor ed;
    explicit Suggesting(std::string_view text) : doc{text}, ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}, .tab_inserts = true}} {}
    render::DrawList draw() {
        render::DrawList dl;
        ed.show_suggestion(true);
        ed.view.draw(dl, window, theme);
        return dl;
    }
    void key(std::int32_t k, std::uint16_t m = 0) { ed.handle(input::KeyPress{k, m}, nullptr); draw(); }
    void type(std::string text) { ed.handle(input::TextInput{std::move(text)}, nullptr); draw(); }
    void suggest(std::string text) { doc.suggest(ed.caret(), std::move(text)); draw(); }
    std::string text() const { return doc.text(); }
};
} // namespace

TEST_CASE("a suggested text is drawn greyed at the caret, its other lines under it") {
    Suggesting s{"if (a\nnext"};
    s.ed.set_caret({0, 5});
    s.suggest(" < b) {\n  a = b;\n}");
    const auto dl = s.draw();
    const auto* first = text_cmd(dl, " < b) {");
    const auto* second = text_cmd(dl, "  a = b;");
    const auto* next = text_cmd(dl, "next");
    REQUIRE((first && second && next));
    CHECK(first->color == theme.text_placeholder);
    CHECK(first->origin.x.raw() == 50.f);
    CHECK(second->origin.y.raw() == 21.f);
    CHECK(next->origin.y.raw() == 63.f);
    CHECK(s.ed.view.caret_rect({0, 5}).origin.x.raw() == 50.f);           // the caret before it
    CHECK(s.ed.view.hit({core::X{5}, core::Y{30}}) == Position{0, 5});    // a click on its lines: the end of the caret's
    CHECK(s.ed.view.hit({core::X{0}, core::Y{70}}) == Position{1, 0});
    s.key(input::keys::escape);
    CHECK(text_cmd(s.draw(), "next")->origin.y.raw() == 21.f);
    CHECK(s.text() == "if (a\nnext");
}

TEST_CASE("Tab writes what is suggested in one step, Ctrl+Right a word of it") {
    Suggesting s{"x = "};
    s.ed.set_caret({0, 4});
    s.suggest("max(a, b)\ny = x");
    s.key(input::keys::right, input::mods::ctrl);
    CHECK(s.text() == "x = max");
    s.key(input::keys::right, input::mods::ctrl);
    CHECK(s.text() == "x = max(");
    s.key(input::keys::tab);
    CHECK(s.text() == "x = max(a, b)\ny = x");
    CHECK(s.ed.caret() == Position{1, 5});
    CHECK_FALSE(s.doc.suggestion());
    s.doc.undo();
    CHECK(s.text() == "x = max(");
    s.key(input::keys::tab);   // nothing suggested: it indents
    CHECK(s.text().size() > 8);
}

TEST_CASE("typing the letters of a suggestion keeps the rest; anything else drops it") {
    Suggesting s{"x = "};
    s.ed.set_caret({0, 4});
    s.suggest("max(a)");
    s.type("m");
    REQUIRE(s.doc.suggestion());
    CHECK(s.doc.suggestion()->text == "ax(a)");
    CHECK(text_cmd(s.draw(), "ax(a)"));
    s.type("i");
    CHECK_FALSE(s.doc.suggestion());
    s.suggest("n(a)");
    s.key(input::keys::left);
    CHECK_FALSE(s.doc.suggestion());
    s.key(input::keys::end);
    s.suggest("n(a)");
    s.key(input::keys::backspace);
    CHECK_FALSE(s.doc.suggestion());
    s.suggest("in(a)");
    s.type("in(a)");
    CHECK_FALSE(s.doc.suggestion());
    CHECK(s.text() == "x = min(a)");
}

TEST_CASE("nothing is suggested while the list of completions is open, nor in the middle of a selection") {
    Suggesting s{"alpha alp"};
    s.doc.set_completer([](const Document&, Position) { return std::vector<Completion>{{.label = "alpha", .insert = "", .detail = ""}}; });
    s.ed.set_caret({0, 9});
    s.suggest("habet");
    CHECK(s.ed.suggesting());
    s.ed.complete(true);
    s.draw();
    CHECK_FALSE(s.ed.suggesting());
    s.key(input::keys::tab);
    CHECK(s.text() == "alpha alpha");
    s.suggest("!");
    s.ed.set_caret({0, 0}, true);
    s.draw();
    CHECK_FALSE(s.ed.suggesting());
}

TEST_CASE("a place jumped to before the editor has a height lands in the middle once it has one") {
    std::string text = "0";
    for (int i = 1; i < 200; ++i) text += "\n" + std::to_string(i);
    Suggesting s{text};
    s.ed.jump_to({{100, 0}, {100, 3}});
    render::DrawList none;
    s.ed.view.draw(none, core::Size{window.w, core::Height{0}}, theme);
    s.draw();
    const float middle = s.ed.view.caret_rect({100, 0}).origin.y.raw() + 10.5f;
    CHECK(std::abs(middle - window.h.raw() / 2.f) < 21.f);
}
