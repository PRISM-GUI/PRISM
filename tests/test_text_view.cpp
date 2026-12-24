// text::View: a document drawn into a rectangle, laying out only the blocks in sight, with a height
// map so it can scroll a document far taller than the window (doc/design/text-stack.md).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/view.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>
#include <variant>

using namespace prism;
using namespace prism::text;

namespace {
struct Fixed : ui::TextMeasurer {
    float width(std::string_view s, float size, render::FontStyle) const override {
        return static_cast<float>(s.size()) * 10.f * size / 14.f;
    }
    float line_height(float size, render::FontStyle) const override { return 1.5f * size; }
};
const Fixed fixed;

ui::Theme with_fixed_measurer() {
    ui::Theme t;
    t.measurer = &fixed;
    return t;
}
const ui::Theme theme = with_fixed_measurer();

std::string numbered_lines(int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += "line " + std::to_string(i) + (i + 1 < n ? "\n" : "");
    return s;
}

bool draws_text(const render::DrawList& dl, std::string_view text) {
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text) return true;
    return false;
}

const core::Size window{core::Width{400}, core::Height{200}};
} // namespace

TEST_CASE("a long document lays out only what is in sight") {
    Document doc{numbered_lines(10000)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(draws_text(dl, "line 0"));
    CHECK_FALSE(draws_text(dl, "line 50"));
    CHECK(view.laid_out() < 20);
    CHECK(view.content_h.raw() == doctest::Approx(10000 * 21.f));
}

TEST_CASE("scrolling shows the blocks at that height, found through the height map") {
    Document doc{numbered_lines(10000)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    view.scroll = core::DY{21.f * 5000};
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(view.first_drawn() == 5000);
    CHECK(draws_text(dl, "line 5000"));
    CHECK_FALSE(draws_text(dl, "line 0"));
}

TEST_CASE("scrolling past the end is held at the end") {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    view.scroll = core::DY{1e9f};
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(view.scroll.raw() == doctest::Approx(100 * 21.f - 200.f));
    CHECK(draws_text(dl, "line 99"));
}

TEST_CASE("an edit shows at the next draw; only the changed block is laid out again") {
    Document doc{numbered_lines(50)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    const auto before = view.layouts_made();
    doc.insert({1, 0}, "new\n");
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(draws_text(dl, "new"));
    CHECK(draws_text(dl, "line 1"));
    CHECK(view.layouts_made() - before == 2);   // block 1 became two
    CHECK(view.content_h.raw() == doctest::Approx(51 * 21.f));
}

TEST_CASE("a narrower window wraps again") {
    Document doc{"aaaa bbbb cccc dddd"};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(draws_text(dl, "aaaa bbbb cccc dddd"));
    dl.clear();
    view.draw(dl, {core::Width{100}, core::Height{200}}, theme);
    CHECK(draws_text(dl, "aaaa bbbb "));
}

TEST_CASE("a code block gets its background") {
    Document doc{std::vector<Block>{{.text = "int x;", .kind = BlockKind::code}}};
    View view{doc};
    render::DrawList dl;
    view.draw(dl, window, theme);
    bool background = false;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == theme.code_bg) background = true;
    CHECK(background);
}

// --- In a window: vb.text_view(doc) ---------------------------------------------------------

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

namespace {
struct Reader {
    Document doc{numbered_lines(2000)};
    void view(app::ViewBuilder& vb) { vb.text_view(doc, {.family = render::FontRole::Mono}); }
};

bool shows(const render::SceneSnapshot& snap, std::string_view text) {
    for (const auto& dl : snap.draw_lists)
        if (draws_text(*dl, text)) return true;
    return false;
}
} // namespace

TEST_CASE("vb.text_view: the wheel scrolls it, and an edit of the document redraws it") {
    Reader r;
    app::WidgetTree tree{r};
    tree.set_text_measurer(&fixed);
    std::uint64_t version = 0;
    auto snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    CHECK(shows(*snap, "line 0"));
    CHECK_FALSE(shows(*snap, "line 200"));

    const core::Point inside{core::X{100}, core::Y{100}};
    for (int i = 0; i < 40; ++i)
        app::widget_detail::route_event(tree, snap.get(), input::MouseScroll{inside, core::DX{0}, core::DY{-3}});
    snap = tree.build_snapshot(400, 300, ++version);
    tree.clear_dirty();
    CHECK_FALSE(shows(*snap, "line 0"));

    r.doc.insert({0, 0}, "edited ");
    for (int i = 0; i < 40; ++i)
        app::widget_detail::route_event(tree, snap.get(), input::MouseScroll{inside, core::DX{0}, core::DY{3}});
    snap = tree.build_snapshot(400, 300, ++version);
    CHECK(shows(*snap, "edited line 0"));
}

TEST_CASE("an empty document shows the placeholder, muted; any text replaces it") {
    Document doc{""};
    View view{doc, {.padding = 0, .placeholder = "Select a file"}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    bool muted = false;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "Select a file") muted = t->color == theme.text_placeholder;
    CHECK(muted);
    doc.insert({0, 0}, "x");
    dl.clear();
    view.draw(dl, window, theme);
    CHECK_FALSE(draws_text(dl, "Select a file"));
}

TEST_CASE("line_at_top: the block at the view's top and how far into it; scroll_to_line goes back there") {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    view.scroll = core::DY{21.f * 10 + 10.5f};
    CHECK(view.line_at_top() == doctest::Approx(10.5));
    view.scroll_to_line(42.25);
    CHECK(view.scroll.raw() == doctest::Approx(21.f * 42.25f));
    CHECK(view.line_at_top() == doctest::Approx(42.25));
}

TEST_CASE("preview_line: a source line to the preview block made from it, and how far into it") {
    std::vector<Block> blocks;
    for (int line : {0, 2, 5, 6})
        blocks.push_back(Block{.text = "b", .source_line = line});
    Document preview{std::move(blocks)};
    CHECK(preview_line(preview, 0.0) == doctest::Approx(0.0));
    CHECK(preview_line(preview, 1.0) == doctest::Approx(0.5));   // halfway through block 0's two lines
    CHECK(preview_line(preview, 3.5) == doctest::Approx(1.5));   // block 1 covers lines 2-4
    CHECK(preview_line(preview, 5.0) == doctest::Approx(2.0));
    CHECK(preview_line(preview, 6.5) == doctest::Approx(3.5));   // the last block: one line
    CHECK(preview_line(preview, 50.0) == doctest::Approx(4.0));  // past the end: the end
}

TEST_CASE("preview_line without source lines: the same line") {
    Document plain{numbered_lines(10)};
    CHECK(preview_line(plain, 3.25) == doctest::Approx(3.25));
}

namespace {
struct Tail {
    Document doc{numbered_lines(100)};
    View view;
    explicit Tail(bool follow = true)
        : view{doc, {.family = render::FontRole::Mono, .padding = 0, .follow_tail = follow}} { draw(); }
    void draw() {
        render::DrawList dl;
        view.draw(dl, window, theme);
    }
    float bottom() const { return view.content_h.raw() - view.viewport_h.raw(); }
    static std::vector<AnsiLine> lines(int n) {
        std::vector<AnsiLine> out;
        for (int i = 0; i < n; ++i) out.push_back({"new " + std::to_string(i), {}});
        return out;
    }
};
} // namespace

TEST_CASE("follow_tail keeps a bottom-scrolled view at the bottom") {
    Tail t;
    t.view.scroll = core::DY{t.bottom()};
    t.draw();
    t.doc.append(Tail::lines(5));
    t.draw();
    CHECK(t.view.scroll.raw() == doctest::Approx(t.bottom()));
    CHECK(t.view.scroll.raw() == doctest::Approx(21.f * 105 - t.view.viewport_h.raw()));
}

TEST_CASE("without follow_tail an append leaves a bottom-scrolled view where it was") {
    Tail t{false};
    t.view.scroll = core::DY{t.bottom()};
    t.draw();
    const float before = t.view.scroll.raw();
    t.doc.append(Tail::lines(5));
    t.draw();
    CHECK(t.view.scroll.raw() == doctest::Approx(before));
}

TEST_CASE("a view scrolled up stays put") {
    Tail t;
    t.view.scroll = core::DY{21.f * 40};
    t.draw();
    t.doc.append(Tail::lines(5));
    t.draw();
    CHECK(t.view.scroll.raw() == doctest::Approx(21.f * 40));
}

TEST_CASE("a view scrolled up stays put when an append drops lines from the top") {
    Tail t;
    t.view.scroll = core::DY{21.f * 40};
    t.draw();
    t.doc.append(Tail::lines(10), 100);   // ten dropped: "line 40" is block 30 now
    t.draw();
    REQUIRE(t.doc.size() == 100);
    CHECK(t.view.scroll.raw() == doctest::Approx(21.f * 30));
    render::DrawList dl;
    t.view.draw(dl, window, theme);
    CHECK(draws_text(dl, "line 40"));
}

TEST_CASE("a view scrolled up past what was dropped goes to the top") {
    Tail t;
    t.view.scroll = core::DY{21.f * 3};
    t.draw();
    t.doc.append(Tail::lines(10), 100);
    t.draw();
    CHECK(t.view.scroll.raw() == doctest::Approx(0.f));
}

TEST_CASE("a bottom-scrolled view stays at the bottom through a dropping append") {
    Tail t;
    t.view.scroll = core::DY{t.bottom()};
    t.draw();
    t.doc.append(Tail::lines(10), 100);
    t.draw();
    CHECK(t.view.scroll.raw() == doctest::Approx(t.bottom()));
}

TEST_CASE("follow_tail keeps the bottom without wrapping too") {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0, .follow_tail = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    view.scroll = core::DY{view.content_h.raw() - view.viewport_h.raw()};
    view.draw(dl, window, theme);
    doc.append(Tail::lines(5));
    view.draw(dl, window, theme);
    CHECK(view.scroll.raw() == doctest::Approx(21.f * 105 - view.viewport_h.raw()));
}

TEST_CASE("follow_tail shows the last line when wrapped lines are taller than their estimate") {
    Tail t;
    t.view.scroll = core::DY{t.bottom()};
    t.draw();
    std::string words;
    for (int i = 0; i < 40; ++i) words += "antidisestablishmentarian ";
    std::vector<AnsiLine> grown(6, AnsiLine{words, {}});
    grown.push_back({"THE_END", {}});
    t.doc.append(grown);
    render::DrawList dl;
    t.view.draw(dl, window, theme);
    CHECK(draws_text(dl, "THE_END"));
}

TEST_CASE("follow_tail stays at the bottom through a resize") {
    Tail t;
    t.view.scroll = core::DY{t.bottom()};
    t.draw();
    t.doc.append({{"the end", {}}});
    t.draw();
    render::DrawList dl;
    t.view.draw(dl, core::Size{core::Width{250}, core::Height{200}}, theme);
    CHECK(draws_text(dl, "the end"));
}

TEST_CASE("follow_tail lets the user scroll up between appends") {
    Tail t;
    t.view.scroll = core::DY{t.bottom()};
    t.draw();
    t.doc.append(Tail::lines(5));
    t.draw();
    t.view.scroll = core::DY{21.f * 10};
    t.draw();
    CHECK(t.view.scroll.raw() == doctest::Approx(21.f * 10));
}

TEST_CASE("an append before the first draw is laid out when it comes") {
    Document doc;
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .follow_tail = true}};
    doc.append(Tail::lines(50));
    render::DrawList dl;
    view.draw(dl, window, theme);
    CHECK(view.content_h.raw() == doctest::Approx(21.f * 50));
    CHECK(view.scroll.raw() == doctest::Approx(view.content_h.raw() - view.viewport_h.raw()));
}

namespace {

struct PhantomRig {
    Document doc{"a\nb\nc"};
    View view;
    explicit PhantomRig(bool wrap)
        : view{doc, {.family = render::FontRole::Mono, .wrap = wrap, .padding = 0}} {
        draw();
    }
    void draw() {
        render::DrawList dl;
        view.draw(dl, window, theme);
    }
    void phantoms(std::vector<PhantomLine> p) {
        doc.set_phantom_lines(std::move(p));
        draw();
    }
    float top_of(std::size_t block) { return view.caret_rect({block, 0}).origin.y.raw(); }
    core::Point at(float x, float y) { return {core::X{x}, core::Y{y}}; }
};
const PhantomLine two_removed{1, PhantomKind::removed, {"x", "y"}, 0};
const PhantomLine heading{1, PhantomKind::header, {"alpha", "beta"}, 7};
} // namespace

TEST_CASE("block_top grows by the phantom rows above") {
    for (const bool wrap : {true, false}) {
        PhantomRig r{wrap};
        CHECK(r.top_of(1) == doctest::Approx(21.f));
        r.phantoms({two_removed, heading});
        CHECK(r.top_of(0) == doctest::Approx(0.f));
        CHECK(r.top_of(1) == doctest::Approx(21.f + 3 * 21.f));
        CHECK(r.top_of(2) == doctest::Approx(42.f + 3 * 21.f));
        CHECK(r.view.content_h.raw() == doctest::Approx(3 * 21.f + 3 * 21.f));
    }
}

TEST_CASE("phantoms after the last block grow the total height") {
    PhantomRig r{true};
    r.phantoms({{3, PhantomKind::removed, {"x", "y"}, 0}});
    CHECK(r.view.content_h.raw() == doctest::Approx(5 * 21.f));
    CHECK(r.view.hit(r.at(5, 3 * 21.f + 10.f)) == r.doc.end());
}

TEST_CASE("hit on a phantom row gives its block's start") {
    for (const bool wrap : {true, false}) {
        PhantomRig r{wrap};
        r.phantoms({two_removed});
        CHECK(r.view.hit(r.at(50, 21.f + 10.f)) == Position{1, 0});
        CHECK(r.view.hit(r.at(50, 21.f + 30.f)) == Position{1, 0});
        CHECK(r.view.hit(r.at(0, 21.f + 42.f + 5.f)) == Position{1, 0});
        CHECK(r.view.hit(r.at(50, 21.f + 42.f + 5.f)) == Position{1, 1});
    }
}

TEST_CASE("phantom_at finds a header word and not a removed row") {
    for (const bool wrap : {true, false}) {
        PhantomRig r{wrap};
        r.phantoms({heading, {2, PhantomKind::removed, {"gone"}, 3}});
        CHECK(r.view.phantom_at(r.at(10, 21.f + 10.f)).value().tag == 7);
        CHECK(r.view.phantom_at(r.at(10, 21.f + 10.f)).value().word == 0);
        CHECK(r.view.phantom_at(r.at(100, 21.f + 10.f)).value().word == 1);
        CHECK_FALSE(r.view.phantom_at(r.at(60, 21.f + 10.f)));   // in the separator
        CHECK_FALSE(r.view.phantom_at(r.at(10, 21.f + 21.f + 21.f + 10.f)));   // block 1's own text row
        CHECK_FALSE(r.view.phantom_at(r.at(10, 3 * 21.f + 10.f)));             // the removed row above block 2
    }
}

TEST_CASE("phantom_at follows a header scrolled sideways") {
    Document doc{std::string(100, 'w') + "\nb"};
    doc.set_phantom_lines({heading});
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    const auto point = [](float x) { return core::Point{core::X{x}, core::Y{31.f}}; };
    float beta = 0.f;
    while (beta < 300.f && !(view.phantom_at(point(beta)) && view.phantom_at(point(beta))->word == 1)) beta += 1.f;
    REQUIRE(beta < 300.f);
    view.scroll_sideways(30.f);
    view.draw(dl, window, theme);
    CHECK(view.phantom_at(point(beta - 30.f + 1.f)).value().word == 1);
    CHECK(view.phantom_at(point(beta - 30.f + 1.f)).value().text == "beta");
    CHECK_FALSE(view.phantom_at(point(beta - 30.f - 4.f)));   // the separator before beta
}

TEST_CASE("follow_tail keeps the bottom when phantom rows are above and at the end") {
    Document doc{numbered_lines(100)};
    doc.set_phantom_lines({{50, PhantomKind::header, {"a"}, 1}, {50, PhantomKind::removed, {"x", "y"}, 0},
                           {100, PhantomKind::removed, {"z"}, 0}});
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .follow_tail = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    view.scroll = core::DY{view.content_h.raw() - view.viewport_h.raw()};
    view.draw(dl, window, theme);
    doc.append(Tail::lines(5));
    view.draw(dl, window, theme);
    CHECK(view.scroll.raw() == doctest::Approx(view.content_h.raw() - view.viewport_h.raw()));
    CHECK(view.content_h.raw() == doctest::Approx(21.f * (105 + 4)));
}

TEST_CASE("a removed row is drawn on the deleted colour, its text muted") {
    PhantomRig r{true};
    r.phantoms({two_removed});
    render::DrawList dl;
    r.view.draw(dl, window, theme);
    bool text = false, ground = false;
    for (const auto& c : dl.commands) {
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "x") text = t->color == theme.text_muted;
        if (auto* f = std::get_if<render::FilledRect>(&c); f)
            ground = ground || (f->color.r == theme.line_deleted.r && f->color.a < 255);
    }
    CHECK(text);
    CHECK(ground);
}

TEST_CASE("scrolled into the phantom rows after the last block, first and last drawn agree") {
    Document doc{"a\nb\nc\nd"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const core::Size small{core::Width{400}, core::Height{40}};
    render::DrawList dl;
    view.draw(dl, small, theme);
    doc.set_phantom_lines({{4, PhantomKind::removed, std::vector<std::string>(30, "x"), 0}});
    view.scroll = core::DY{10000.f};
    render::DrawList later;
    view.draw(later, small, theme);
    CHECK(view.first_drawn() == 3);
    CHECK(view.last_drawn() == view.first_drawn());
}

TEST_CASE("reveal going up brings the phantom rows above the block into sight too") {
    PhantomRig r{true};
    r.phantoms({two_removed});
    r.view.scroll = core::DY{100.f};
    r.view.reveal({1, 0});
    CHECK(r.view.scroll.raw() == doctest::Approx(21.f));
}

TEST_CASE("without wrapping, phantom rows scroll sideways with the text") {
    Document doc{std::string(100, 'w') + "\nb"};
    doc.set_phantom_lines({{1, PhantomKind::removed, {"x", "y"}, 0}});
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0}};
    const auto origin_of = [&](std::string_view word) {
        render::DrawList dl;
        view.draw(dl, window, theme);
        for (const auto& c : dl.commands)
            if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == word) return t->origin;
        return core::Point{core::X{-1e6f}, core::Y{-1e6f}};
    };
    const core::Point x0 = origin_of("x");
    const core::Point y0 = origin_of("y");
    CHECK(y0.y.raw() - x0.y.raw() == doctest::Approx(21.f));
    view.scroll_sideways(30.f);
    CHECK(origin_of("x").x.raw() == doctest::Approx(x0.x.raw() - 30.f));
}

TEST_CASE("line numbers skip phantom rows and a numbered block keeps its number") {
    Document doc{"a\nb\nc"};
    doc.set_phantom_lines({two_removed});
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .line_numbers = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::vector<std::string> numbers;
    float two_y = -1.f;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && !t->text.empty() && std::isdigit(static_cast<unsigned char>(t->text[0]))) {
            numbers.push_back(t->text);
            if (t->text == "2") two_y = t->origin.y.raw();
        }
    CHECK(numbers == std::vector<std::string>{"1", "2", "3"});
    CHECK(two_y == doctest::Approx(view.caret_rect({1, 0}).origin.y.raw()));
}

namespace {
struct FoldRig {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    FoldRig() { draw(); }
    render::DrawList draw() {
        render::DrawList dl;
        view.draw(dl, window, theme);
        return dl;
    }
    core::Point at(float x, float y) { return {core::X{x}, core::Y{y}}; }
};
} // namespace

TEST_CASE("folded blocks are not drawn: one row stands for them") {
    FoldRig r;
    r.doc.set_folds({{.first = 2, .count = 90, .label = "90 unchanged lines"}});
    const auto dl = r.draw();
    CHECK(draws_text(dl, "line 1"));
    CHECK(draws_text(dl, "\u2026  90 unchanged lines"));
    CHECK_FALSE(draws_text(dl, "line 2"));
    CHECK_FALSE(draws_text(dl, "line 91"));
    CHECK(draws_text(dl, "line 92"));
    CHECK(r.view.content_h.raw() == doctest::Approx(11 * 21.f));
    CHECK(r.view.caret_rect({92, 0}).origin.y.raw() == doctest::Approx(3 * 21.f));
}

TEST_CASE("a fold on the first or the last lines, and one over everything") {
    FoldRig r;
    r.doc.set_folds({{0, 50}, {60, 40}});
    auto dl = r.draw();
    CHECK(draws_text(dl, "\u2026  50 lines"));
    CHECK(draws_text(dl, "line 50"));
    r.view.scroll = core::DY{10000.f};
    dl = r.draw();
    CHECK(draws_text(dl, "line 59"));
    CHECK(draws_text(dl, "\u2026  40 lines"));
    CHECK(r.view.content_h.raw() == doctest::Approx(12 * 21.f));
    r.doc.set_folds({{0, 100}});
    dl = r.draw();
    CHECK(r.view.content_h.raw() == doctest::Approx(21.f));
    CHECK(draws_text(dl, "\u2026  100 lines"));
    r.doc.set_folds({});
    r.draw();
    CHECK(r.view.content_h.raw() == doctest::Approx(100 * 21.f));
}

TEST_CASE("the row of a fold is found under the pointer, and is no place for a caret") {
    FoldRig r;
    r.doc.set_folds({{2, 90}});
    r.draw();
    CHECK(r.view.fold_row_at(r.at(5, 50)) == 2);
    CHECK_FALSE(r.view.fold_row_at(r.at(5, 30)));
    CHECK_FALSE(r.view.fold_row_at(r.at(5, 70)));
    CHECK(r.view.hit(r.at(5, 50)) == Position{1, 6});
    CHECK(r.view.step_lines({1, 0}, 1, 0.f) == Position{92, 0});
    CHECK(r.view.step_lines({92, 0}, -1, 0.f) == Position{1, 0});
}

TEST_CASE("bringing a hidden line into sight opens its fold and no other") {
    FoldRig r;
    r.doc.set_folds({{2, 40}, {50, 40}});
    r.draw();
    r.view.reveal({60, 0});
    REQUIRE(r.doc.folds().size() == 1);
    CHECK(r.doc.folds()[0].first == 2);
    CHECK(draws_text(r.draw(), "line 60"));
}

TEST_CASE("phantom rows: hidden in a fold, before its row on its first block, kept after it") {
    FoldRig r;
    r.doc.set_phantom_lines({{2, PhantomKind::removed, {"first"}, 0}, {10, PhantomKind::removed, {"inner"}, 0},
                             {92, PhantomKind::removed, {"after"}, 0}});
    r.doc.set_folds({{2, 90}});
    const auto dl = r.draw();
    CHECK(draws_text(dl, "first"));
    CHECK_FALSE(draws_text(dl, "inner"));
    CHECK(draws_text(dl, "after"));
    CHECK(r.view.content_h.raw() == doctest::Approx(13 * 21.f));
    CHECK(r.view.fold_row_at(r.at(5, 3 * 21.f + 5)) == 2);
}

TEST_CASE("an edit moves the folds after it and the view follows") {
    FoldRig r;
    r.doc.set_folds({{10, 80}});
    r.draw();
    r.doc.insert({0, 0}, "new\n");
    auto dl = r.draw();
    CHECK(r.doc.folds() == std::vector<Fold>{{11, 80}});
    CHECK(r.view.content_h.raw() == doctest::Approx(22 * 21.f));
    r.doc.insert({20, 0}, "x");   // inside: it opens
    r.draw();
    CHECK(r.doc.folds().empty());
    CHECK(r.view.content_h.raw() == doctest::Approx(101 * 21.f));
}

TEST_CASE("the words changed in a line, and in a removed row, have a stronger ground") {
    Document doc{"one two three"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_changed_words({{{0, 4}, {0, 7}}});
    doc.set_phantom_lines({{.block = 0, .kind = PhantomKind::removed, .rows = {"one 2 three"}, .words = {{{4, 5}}}}});
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::vector<core::Rect> grounds;
    for (const auto& c : dl.commands)
        if (auto* f = std::get_if<render::FilledRect>(&c)) grounds.push_back(f->rect);
    const auto has = [&](float x, float w) {
        return std::ranges::any_of(grounds, [&](const core::Rect& r) {
            return r.origin.x.raw() == doctest::Approx(x) && r.extent.w.raw() == doctest::Approx(w);
        });
    };
    CHECK(has(40.f, 30.f));   // "two"
    CHECK(has(40.f, 10.f));   // "2"
}

TEST_CASE("a line brought into the middle stays there when the first height was not the view's own") {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    view.show_jump({40, 0});
    const auto draw = [&](float height) {
        render::DrawList dl;
        view.draw(dl, core::Size{core::Width{400}, core::Height{height}}, theme);
    };
    draw(1050.f);
    draw(210.f);
    CHECK(view.caret_rect({40, 0}).origin.y.raw() == doctest::Approx(105.f - 10.5f));
    draw(210.f);
    draw(420.f);   // the user makes the window taller: the text stays where it is
    CHECK(view.caret_rect({40, 0}).origin.y.raw() == doctest::Approx(105.f - 10.5f));
}

TEST_CASE("in a table whose cells wrap, a click lands in the cell under it, and up and down stay in the column") {
    std::vector<Block> rows{{.text = "aaaa bbbb cccc\tone two six", .kind = BlockKind::table_row},
                            {.text = "x\tyy", .kind = BlockKind::table_row}};
    Document doc{rows};   // no columns measured: equal ones, 100 px each
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    const core::Size narrow{core::Width{200}, core::Height{200}};
    view.draw(dl, narrow, theme);
    CHECK(draws_text(dl, "aaaa bbbb ") == false);   // 100 px less the gap: a word a line
    CHECK(draws_text(dl, "bbbb "));
    const auto at = [](float x, float y) { return core::Point{core::X{x}, core::Y{y}}; };
    CHECK(view.hit(at(2, 30)) == Position{0, 5});      // "bbbb", second line of the first cell
    CHECK(view.hit(at(101, 30)).byte >= 15);            // the second cell
    const Position in_second = view.hit(at(101, 10));
    CHECK(in_second == Position{0, 15});
    Position p = in_second;
    while (p.block == 0) {
        const Position next = view.step_lines(p, 1, 101);
        REQUIRE(next > p);
        if (next.block == 0) CHECK(next.byte >= 15);
        p = next;
    }
    CHECK(p == Position{1, 2});                         // "yy", under it
    CHECK(view.step_lines(p, -1, 101).byte > 15);       // back up to the cell's last line
}

TEST_CASE("a picture given to the document is drawn, there and in the text set after") {
    const Block b{.text = "see words", .spans = {{4, 9, Style::image, "a.png"}}};
    Document doc{std::vector{b, Block{.text = "after"}}};
    View view{doc};
    const auto images = [&] {
        render::DrawList dl;
        view.draw(dl, {core::Width{400}, core::Height{300}}, theme);
        return std::ranges::count_if(dl.commands, [](const auto& c) { return std::holds_alternative<render::ImageCmd>(c); });
    };
    CHECK(images() == 0);
    const float before = view.content_h.raw();
    doc.set_picture("a.png", {*render::Image::from_rgba(50, 100, std::vector<std::uint8_t>(50 * 100 * 4)), 1.f});
    CHECK_FALSE(doc.can_undo());
    CHECK(images() == 1);
    CHECK(view.content_h.raw() > before + 70.f);
    doc.reset(Document{std::vector{b}});
    CHECK(images() == 1);
    doc.set_picture("a.png", {});
    CHECK(images() == 0);
}

TEST_CASE("a page's code is coloured by its fence's language, each block on its own") {
    const auto code = [](std::string text, std::string info, int line) {
        return Block{.text = std::move(text), .kind = BlockKind::code, .info = std::move(info), .source_line = line};
    };
    Document doc{std::vector{Block{.text = "return"}, code("s = \"\"\"", "python", 2), code("return", "python", 3),   // in a string
                             code("return 1", "python", 7), code("return", "", 11), code("return", "cpp title=x", 14)}};
    View view{doc};
    render::DrawList dl;
    view.draw(dl, {core::Width{400}, core::Height{400}}, theme);
    std::vector<render::Color> colors;
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text.starts_with("return")) colors.push_back(t->color);
    CHECK(colors == std::vector{theme.text, theme.syntax_string, theme.syntax_keyword, theme.text, theme.syntax_keyword});
}

TEST_CASE("a closed section takes no row: its first line says it") {
    FoldRig r;
    r.doc.set_sections({{2, 90, true}});
    auto dl = r.draw();
    CHECK(draws_text(dl, "line 2"));
    CHECK_FALSE(draws_text(dl, "line 3"));
    CHECK(draws_text(dl, "line 93"));
    CHECK(r.view.content_h.raw() == doctest::Approx(10 * 21.f));
    CHECK(r.view.caret_rect({93, 0}).origin.y.raw() == doctest::Approx(3 * 21.f));
    CHECK(r.view.hit(r.at(5, 70)).block == 93);
    CHECK(r.view.section_under(r.at(5, 50)) == 2);   // without a gutter, the whole line
    CHECK_FALSE(r.view.section_under(r.at(5, 70)));
    r.doc.open_sections();
    r.draw();
    CHECK(r.view.content_h.raw() == doctest::Approx(100 * 21.f));
}

TEST_CASE("sections to the end, one in the other") {
    FoldRig r;
    r.doc.set_sections({{1, 98, true}, {5, 94, true}});
    r.draw();
    CHECK(r.view.content_h.raw() == doctest::Approx(2 * 21.f));
    CHECK(r.view.hit(r.at(5, 90)).block == 1);
    r.doc.toggle_section(1);
    r.draw();
    CHECK(r.view.content_h.raw() == doctest::Approx(6 * 21.f));
}

TEST_CASE("the gutter has a column for the triangles, and a press elsewhere in it is none") {
    Document doc{"def f():\n    x\nend"};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0, .line_numbers = true}};
    const auto draw = [&] {
        render::DrawList dl;
        view.draw(dl, window, theme);
        return dl;
    };
    draw();
    const float plain = view.caret_rect({0, 0}).origin.x.raw();
    doc.set_sections_by_indent(true);
    draw();
    const float text = view.caret_rect({0, 0}).origin.x.raw();
    CHECK(text > plain);
    const auto under = [&](float x, float y) { return view.section_under({core::X{x}, core::Y{y}}); };
    const float triangle = text - 1.25f * (text - plain) / 1.25f - 0.1f * (text - plain);
    CHECK(under(triangle, 5) == 0);
    CHECK_FALSE(under(triangle, 30));
    CHECK_FALSE(under(1.f, 5));
    CHECK_FALSE(under(text + 2.f, 5));
    const float past = view.caret_rect({0, 8}).origin.x.raw();
    CHECK_FALSE(under(past + 25.f, 5));
    doc.close_sections();
    const auto dl = draw();
    CHECK(draws_text(dl, "\u2026"));
    CHECK(under(past + 25.f, 5) == 0);
}

// --- A page: selected, copied, its links followed -------------------------------------------

#include <prism/text/web_address.hpp>

namespace {
struct Copied : ui::Clipboard {
    mutable std::string text;
    void set_text(std::string t) const override { text = std::move(t); }
};
struct Opened : ui::UrlOpener {
    mutable std::vector<std::string> urls;
    void open(std::string url) const override { urls.push_back(std::move(url)); }
};

Document linked() {   // 10 px a character, 8 px in
    Document doc{"see the docs now\nplain https://b.org/x. end"};
    doc.style({{0, 8}, {0, 12}}, Style::link, "https://a.org");
    return doc;
}

template <class Model>
struct Page {
    Model model{};
    app::WidgetTree tree{model};
    Copied clipboard;
    Opened opener;
    std::unique_ptr<render::SceneSnapshot> snap;
    std::uint64_t version = 0;
    Page() {
        tree.set_text_measurer(&fixed);
        tree.set_clipboard(&clipboard);
        tree.set_url_opener(&opener);
        frame();
    }
    void frame() { snap = tree.build_snapshot(400, 300, ++version); tree.clear_dirty(); }
    static core::Point over(float column, int line = 0) { return {core::X{8.f + 10.f * column + 2.f}, core::Y{8.f + 21.f * static_cast<float>(line) + 5.f}}; }
    void send(const input::InputEvent& ev) { app::widget_detail::route_event(tree, snap.get(), ev); frame(); }
    void press(core::Point p, std::uint16_t mods = 0) { send(input::MouseButton{p, input::buttons::left, true, mods}); }
    void release(core::Point p, std::uint16_t mods = 0) { send(input::MouseButton{p, input::buttons::left, false, mods}); }
    void click(core::Point p, std::uint16_t mods = 0) { press(p, mods); release(p, mods); }
    void drag(core::Point from, core::Point to) {
        press(from);
        send(input::MouseMove{to, input::buttons::left_mask});
        release(to);
    }
    int rects(render::Color c) const {
        int n = 0;
        for (const auto& dl : snap->draw_lists)
            for (const auto& cmd : dl->commands)
                if (auto* r = std::get_if<render::FilledRect>(&cmd); r && r->color == c) ++n;
        return n;
    }
};

struct Prose {
    Document doc = linked();
    void view(app::ViewBuilder& vb) { vb.text_view(doc, {.family = render::FontRole::Mono}); }
};
struct Code {
    Document doc{"x = 1  # https://c.org/y"};
    void view(app::ViewBuilder& vb) { vb.text_editor(doc, {.view = {.family = render::FontRole::Mono}}); }
};
#ifdef __APPLE__
constexpr std::uint16_t command = input::mods::gui;
#else
constexpr std::uint16_t command = input::mods::ctrl;
#endif
} // namespace

TEST_CASE("vb.text_view: a drag selects, Ctrl+C copies, and no caret shows") {
    Page<Prose> p;
    p.drag(p.over(0), p.over(7));
    CHECK(p.rects(p.tree.theme().text_selection) == 1);
    CHECK(p.rects(p.tree.theme().cursor) == 0);
    p.send(input::KeyPress{input::keys::c, command});
    CHECK(p.clipboard.text == "see the");
    CHECK(p.opener.urls.empty());
    p.send(input::KeyPress{input::keys::escape, 0});
    CHECK(p.rects(p.tree.theme().text_selection) == 0);
    p.send(input::KeyPress{input::keys::a, command});
    p.send(input::KeyPress{input::keys::c, command});
    CHECK(p.clipboard.text == "see the docs now\nplain https://b.org/x. end");
    p.send(input::TextInput{"typed"});
    CHECK(p.model.doc.text() == "see the docs now\nplain https://b.org/x. end");
}

TEST_CASE("vb.text_view: a click opens a web link; the document's own link click comes first; other schemes do not open") {
    Page<Prose> p;
    p.click(p.over(9));
    CHECK(p.opener.urls == std::vector<std::string>{"https://a.org"});
    p.model.doc.style({{0, 0}, {0, 3}}, Style::link, "file:///etc/passwd");
    p.frame();
    p.click(p.over(1));
    CHECK(p.opener.urls.size() == 1);
    std::string asked;
    p.model.doc.set_link_click([&](const Document&, const std::string& target) { asked = target; });
    p.click(p.over(1));
    CHECK(asked == "file:///etc/passwd");
    CHECK(p.opener.urls.size() == 1);
}

TEST_CASE("the page of a document is none of its editors: its caret stays the editor's") {
    Document doc{"one\ntwo"};
    Editor editor{doc};
    editor.set_caret({1, 2});
    Editor page{doc, {.read_only = true, .page = true}};
    page.set_caret({0, 1});
    CHECK(doc.caret() == Position{1, 2});
    doc.set_caret({0, 3});
    CHECK(page.caret() == Position{0, 1});
}

TEST_CASE("Ctrl+click opens the web address under the pointer, underlined while Ctrl is held; a plain click does not") {
    Page<Code> p;
    p.click(p.over(12));
    CHECK(p.opener.urls.empty());
    p.send(input::MouseMove{p.over(12), 0, command});
    CHECK(p.rects(p.tree.theme().primary) == 1);
    std::string asked;
    p.model.doc.set_link_click([&](const Document&, const std::string& target) { asked = target; });   // for its links
    int follows = 0;
    const auto link = p.model.doc.on_follow().connect([&](const Position&) { ++follows; });
    p.click(p.over(12), command);
    CHECK(p.opener.urls == std::vector<std::string>{"https://c.org/y"});
    CHECK(follows == 0);
    CHECK(asked.empty());
    p.click(p.over(0), command);   // a name: its definition, as before
    CHECK(follows == 1);
    p.send(input::MouseMove{p.over(12), 0, 0});
    CHECK(p.rects(p.tree.theme().primary) == 0);
}

TEST_CASE("a web address in a line, without the punctuation round it") {
    const auto found = [](std::string_view line, std::string_view under) -> std::string_view {
        const auto r = web_address_at(line, line.find(under));
        return r ? line.substr(r->first, r->second - r->first) : std::string_view{};
    };
    CHECK(found("see https://a.org/b.", "a.org") == "https://a.org/b");
    CHECK(found("(https://a.org/x_(y))", "a.org") == "https://a.org/x_(y)");
    CHECK(found("['https://a.org','b']", "a.org") == "https://a.org");
    CHECK(found("[text](http://a.org/?q=1&r=2#top)", "top") == "http://a.org/?q=1&r=2#top");
    CHECK(found("https://web.org/http://b.org", "b.org") == "https://web.org/http://b.org");
    CHECK(found("\"https://a.org\": 1", "a.org") == "https://a.org");
    CHECK(found("https://a.org and more", "and").empty());
    CHECK(found("xhttps://a.org", "a.org").empty());
    CHECK(found("https:// nothing", "http").empty());
    CHECK(found("file:///etc/passwd", "etc").empty());
    CHECK_FALSE(web_address_at("", 0));
    CHECK_FALSE(web_address_at("short", 99));
}
