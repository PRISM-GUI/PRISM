#include <map>
#include <memory>
// text::View: a document drawn into a rectangle, laying out only the blocks in sight, with a height
// map so it can scroll a document far taller than the window (doc/design/text-stack.md).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>
#include <prism/render/moving_picture.hpp>

#include <prism/text/view.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <optional>
#include <span>
#include <string>
#include <thread>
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

TEST_CASE("a text set again replaces only the blocks that differ: those it starts and ends with are not laid out again") {
    Document doc{numbered_lines(5)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::vector<Change> changes;
    const auto told = doc.on_change().connect([&](const Change& c) { changes.push_back(c); });
    const auto before = view.layouts_made();
    doc.reset(Document{numbered_lines(5) + " and more\nline 5"});   // a reply streamed further: its last line grows
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(changes == std::vector<Change>{{4, 1, 2}});
    CHECK(view.layouts_made() - before == 2);
    CHECK(doc.text() == numbered_lines(5) + " and more\nline 5");
    doc.reset(Document{doc.text()});   // the same text: nothing changes
    CHECK(changes.size() == 1);
    doc.reset(Document{"line 0\nline X\nline 2\nline 3\nline 4 and more\nline 5"});   // one in the middle
    CHECK(changes.back() == Change{1, 1, 1});
}

TEST_CASE("a log scrolled up stays where its reader is when its text is set again, longer at its end") {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0, .follow_tail = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    view.scroll = core::DY{600.f};   // up from the end, which follows
    dl.clear();
    view.draw(dl, window, theme);
    doc.reset(Document{numbered_lines(100) + " and more"});
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(view.scroll.raw() == doctest::Approx(600.f));
    doc.reset(Document{"just this"});   // all of it replaced, the text in sight too
    dl.clear();
    view.draw(dl, window, theme);
    CHECK(view.scroll.raw() == doctest::Approx(0.f));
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

TEST_CASE("a document's long lines wrap, or not, whatever the view was made with") {
    Document doc{"aaaa bbbb cccc dddd\nend"};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0}};
    const auto drawn = [&](std::string_view word) {
        render::DrawList dl;
        view.draw(dl, {core::Width{100}, core::Height{200}}, theme);
        return draws_text(dl, word);
    };
    CHECK(drawn("aaaa bbbb cccc dddd"));
    view.scroll_sideways(40.f);
    CHECK(view.scroll_x.raw() > 0.f);
    doc.set_wrap(true);
    CHECK_FALSE(drawn("aaaa bbbb cccc dddd"));
    CHECK(view.scroll_x.raw() == 0.f);
    CHECK(view.content_h.raw() > 2 * 21.f);
    doc.set_wrap(false);
    CHECK(drawn("aaaa bbbb cccc dddd"));
    CHECK(view.content_h.raw() == doctest::Approx(2 * 21.f));
}

TEST_CASE("the first line in sight stays the first when the lines wrap, and when the window gets narrower") {
    std::string text;
    for (int i = 0; i < 300; ++i) text += "line " + std::to_string(i) + " aaaa bbbb cccc dddd eeee ffff\n";
    Document doc{text};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    view.scroll = core::DY{21.f * 200};
    view.draw(dl, window, theme);
    REQUIRE(view.first_drawn() == 200);
    const auto after = [&](float width) {
        view.draw(dl, {core::Width{width}, core::Height{200}}, theme);
        return view.first_drawn();
    };
    doc.set_wrap(true);
    CHECK(after(100) == 200);
    CHECK(after(300) == 200);
    doc.set_wrap(false);
    CHECK(after(300) == 200);
    CHECK(view.scroll.raw() == doctest::Approx(21.f * 200));
}

TEST_CASE("a log at its end stays there when it wraps") {
    Document doc{numbered_lines(200)};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0, .follow_tail = true}};
    render::DrawList dl;
    view.scroll = core::DY{1e6f};
    view.draw(dl, window, theme);
    doc.set_wrap(true);
    dl.clear();
    view.draw(dl, {core::Width{40}, core::Height{200}}, theme);
    CHECK(view.scroll.raw() == doctest::Approx(view.content_h.raw() - 200.f));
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

TEST_CASE("two fences one after the other have a gap between their backgrounds; a toned one is tinted") {
    std::vector<Block> blocks{{.text = "ls", .kind = BlockKind::code, .info = "bash", .source_line = 1},
                              {.text = "out", .kind = BlockKind::code, .info = "console", .source_line = 4, .tone = ui::Tone::muted}};
    space_groups(blocks);
    Document doc{std::move(blocks)};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::vector<core::Rect> grounds;
    bool tinted = false;
    const auto muted = ui::tone_color(ui::Tone::muted, theme);
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::FilledRect>(&c)) {
            if (r->color == theme.code_bg) grounds.push_back(r->rect);
            else if (r->color.r == muted.r && r->color.g == muted.g && r->color.b == muted.b && r->color.a < 255) tinted = true;
        }
    REQUIRE(grounds.size() == 2);
    CHECK(grounds[0].origin.y.raw() + grounds[0].extent.h.raw() < grounds[1].origin.y.raw());
    CHECK(tinted);
}

TEST_CASE("toned blocks are one rounded box of a pale tone, their text kept off its sides") {
    using ui::Tone;
    Document doc{std::vector<Block>{{.text = "you", .tone = Tone::info}, {.text = "asked", .tone = Tone::info},
                                    {.text = "plain"}}};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    const auto pale = ui::mix(theme.canvas_bg, ui::tone_color(Tone::info, theme), 40.f / 255.f);
    std::vector<render::RoundedRect> boxes;
    for (const auto& c : dl.commands)
        if (auto* r = std::get_if<render::RoundedRect>(&c); r && r->color == pale) boxes.push_back(*r);
    REQUIRE(boxes.size() == 2);   // a part for each block, square where they meet
    CHECK(boxes[0].rect.origin.y.raw() + boxes[0].rect.extent.h.raw() == doctest::Approx(boxes[1].rect.origin.y.raw()));   // no gap
    CHECK(boxes[0].radius == doctest::Approx(0.6f * 14.f));
    const auto x_of = [&](std::string_view text) {
        for (const auto& c : dl.commands)
            if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == text) return t->origin.x.raw();
        return -1.f;
    };
    CHECK(x_of("you") > x_of("plain"));
    CHECK(x_of("plain") >= 0.f);
}

TEST_CASE("a fence in a toned run stays in its box, inside its sides, and does not end it") {
    using ui::Tone;
    std::vector<Block> blocks{{.text = "run this", .tone = Tone::muted},
                              {.text = "ls -l", .kind = BlockKind::code, .info = "bash", .tone = Tone::muted},
                              {.text = "then this", .tone = Tone::muted},
                              {.text = "plain"}};
    space_groups(blocks);
    Document doc{std::move(blocks)};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    const auto pale = ui::mix(theme.canvas_bg, ui::tone_color(Tone::muted, theme), 40.f / 255.f);
    std::vector<core::Rect> box, code;
    for (const auto& c : dl.commands) {
        if (auto* r = std::get_if<render::RoundedRect>(&c); r && r->color == pale) box.push_back(r->rect);
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == theme.code_bg) code.push_back(r->rect);
    }
    REQUIRE(box.size() == 3);
    for (std::size_t k = 0; k + 1 < box.size(); ++k)   // one box down the three
        CHECK(box[k].origin.y.raw() + box[k].extent.h.raw() == doctest::Approx(box[k + 1].origin.y.raw()));
    REQUIRE(code.size() == 1);
    CHECK(code[0].origin.x.raw() > box[1].origin.x.raw());   // inside the box's sides
    CHECK(code[0].origin.x.raw() + code[0].extent.w.raw() < box[1].origin.x.raw() + box[1].extent.w.raw());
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

TEST_CASE("a view made shorter keeps in sight the caret's line, or that where a program is paused") {
    Document doc{numbered_lines(100)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const auto draw = [&](float height) {
        render::DrawList dl;
        view.draw(dl, core::Size{core::Width{400}, core::Height{height}}, theme);
    };
    const auto shows = [&](std::size_t line, float height) {
        const auto r = view.caret_rect({line, 0});
        return r.origin.y.raw() >= 0.f && r.origin.y.raw() + r.extent.h.raw() <= height + 0.5f;
    };
    view.marks = View::Marks{.caret = {15, 0}, .anchor = {15, 0}};
    draw(420.f);
    draw(210.f);
    CHECK(shows(15, 210.f));
    view.scroll = core::DY{0};   // the user looks elsewhere
    draw(210.f);
    draw(105.f);
    CHECK(view.scroll.raw() == 0.f);
    doc.set_paused_line(18);
    view.scroll = core::DY{0};   // setting it brought it into sight
    draw(420.f);
    draw(210.f);
    CHECK(shows(18, 210.f));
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

TEST_CASE("the letters beside a deep picture stand on its line, above the line's bottom") {
    Document doc{std::vector{Block{.text = "see words", .spans = {{4, 9, Style::image, "a.png"}}}}};
    doc.set_picture("a.png", {.image = *render::Image::from_rgba(40, 60, std::vector<std::uint8_t>(40 * 60 * 4)), .depth = 30.f});
    View view{doc};
    render::DrawList dl;
    view.draw(dl, {core::Width{500}, core::Height{300}}, theme);
    std::optional<float> text_bottom, picture_bottom;
    for (const auto& c : dl.commands) {
        if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "see ") text_bottom = t->origin.y.raw() + ui::line_height(nullptr, t->size, t->font);
        if (const auto* p = std::get_if<render::ImageCmd>(&c)) picture_bottom = p->rect.origin.y.raw() + p->rect.extent.h.raw();
    }
    REQUIRE((text_bottom && picture_bottom));
    CHECK(*picture_bottom - *text_bottom > 20.f);
    CHECK(*picture_bottom - *text_bottom < 30.f);
}

TEST_CASE("the first picture of an animation says that it is one, when it has the room") {
    Document doc{std::vector{Block{.text = "see words", .spans = {{4, 9, Style::image, "a.gif"}}}}};
    View view{doc};
    const auto noted = [&](int w, int h, bool animated) {
        doc.set_picture("a.gif", {*render::Image::from_rgba(w, h, std::vector<std::uint8_t>(static_cast<std::size_t>(w * h * 4))), 1.f, animated});
        render::DrawList dl;
        view.draw(dl, {core::Width{500}, core::Height{300}}, theme);
        return std::ranges::any_of(dl.commands, [](const auto& c) {
            const auto* t = std::get_if<render::TextCmd>(&c);
            return t && t->text.starts_with("Animated");
        });
    };
    CHECK(noted(400, 200, true));
    CHECK_FALSE(noted(400, 200, false));
    CHECK_FALSE(noted(80, 20, true));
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

TEST_CASE("the first lines of the sections one reads stay at the top") {
    Document doc{"class A:\n    def f():\n        a\n        b\n        c\n    def g():\n        d\n        e\n" + numbered_lines(40)};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_sections_by_indent(true);
    const auto kept_at = [&](float scroll) {
        view.scroll = core::DY{scroll};
        render::DrawList dl;
        view.draw(dl, window, theme);
        return view.kept_heads();
    };
    using Heads = std::vector<std::size_t>;
    CHECK(kept_at(50.f) == Heads{});   // nobody asked
    doc.set_kept_heads(4);
    CHECK(kept_at(0.f) == Heads{});
    CHECK(kept_at(5.f) == Heads{0, 1});        // as soon as its line begins to leave
    CHECK(kept_at(4 * 21.f) == Heads{0});      // g's own line shows, under the class's
    CHECK(kept_at(5 * 21.f) == Heads{0, 5});
    CHECK(kept_at(9 * 21.f) == Heads{});
    doc.set_kept_heads(1);
    CHECK(kept_at(5.f) == Heads{0});
    doc.set_kept_heads(4);
    doc.close_sections();
    CHECK(kept_at(21.f) == Heads{});
}

TEST_CASE("the line kept is the one that names the section, wherever its brace is") {
    const auto heads = [](std::string_view text, std::string_view line) {
        Document doc{std::string{text}};
        doc.set_sections_by_indent(true);
        std::size_t block = 0;
        while (doc[block].text.find(line) == std::string::npos) ++block;
        std::string said;
        for (const std::size_t head : doc.heads_over(block)) said += doc[head].text + "\n";
        return said;
    };
    constexpr std::string_view cpp = R"(// about
namespace app::core // here
{
namespace
{

template <typename T>
class Shape final : public Base,
                    public Other
{
public:
    Shape(int a,
          int b)
        : a_(a)
        , b_(b)
    {
        for (int i = 0; i < a; ++i)
        {
            first();
        }
        first_of_all();   // it names no block
        {
            second();
        }
    }
    static int count(int a,
                     int b) {
        return third();
    }
    int table[2][1] = {
        { 1 },
        {
            4
        }
    };
};
}
}
)";
    const std::string outer = "namespace app::core // here\nnamespace\nclass Shape final : public Base,\n";
    CHECK(heads(cpp, "first()") == outer + "    Shape(int a,\n        for (int i = 0; i < a; ++i)\n");
    CHECK(heads(cpp, "second()") == outer + "    Shape(int a,\n");
    CHECK(heads(cpp, ", b_(b)") == outer + "    Shape(int a,\n");
    CHECK(heads(cpp, "third()") == outer + "    static int count(int a,\n");
    CHECK(heads(cpp, "   4") == outer + "    int table[2][1] = {\n");
    CHECK(heads(cpp, "class Shape") == "namespace app::core // here\nnamespace\n");

    constexpr std::string_view python = "class A:\n    def f(\n        self,\n        a,\n    ):\n        if a:\n            body\n";
    CHECK(heads(python, "body") == "class A:\n    def f(\n        if a:\n");
    CHECK(heads("a)\n{\n    b\n}\n", "b") == "a)\n");   // what it closes is nowhere
    CHECK(heads("{\n    b\n}\n", "b") == "");
}

TEST_CASE("a line brought into sight is not left under the kept ones, and a point on one of these is on its line") {
    Document doc{"def f():\n    a\n    if a:\n" + [] { std::string s; for (int i = 0; i < 60; ++i) s += "        x\n"; return s; }()};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    doc.set_sections_by_indent(true);
    doc.set_kept_heads(4);
    const auto draw = [&] { render::DrawList dl; view.draw(dl, window, theme); return dl; };
    view.scroll = core::DY{30 * 21.f};
    CHECK(draws_text(draw(), "def f():"));
    REQUIRE(view.kept_heads() == std::vector<std::size_t>{0, 2});
    CHECK(view.hit(view.on_its_line({core::X{45}, core::Y{25}})) == Position{2, 4});
    CHECK(view.on_its_line({core::X{45}, core::Y{45}}).y == core::Y{45});
    view.reveal({20, 0});
    draw();
    CHECK(view.caret_rect({20, 0}).origin.y.raw() == doctest::Approx(2 * 21.f));
    view.reveal({2, 0});   // where its row was
    draw();
    CHECK(view.caret_rect({2, 0}).origin.y.raw() == doctest::Approx(21.f));
    CHECK(view.kept_heads() == std::vector<std::size_t>{0});
    for (int again = 0; again < 2; ++again) {
        view.place_line(30, LinePlace::top);
        draw();
        CHECK(view.caret_rect({30, 0}).origin.y.raw() == doctest::Approx(2 * 21.f));
        CHECK(view.visible_lines().first == 30);
    }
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

TEST_CASE("vb.text_view: a page with a GIF is drawn again at the time of its next picture, and not once it is over") {
    // Two frames of a pixel, 50 ms each, played once.
    const std::string pixel = std::string("!\xf9\x04\x04\x05\0\0\0,\0\0\0\0\x01\0\x01\0\0\x02\x02" "D\x01\0", 23);
    const std::string file = std::string("GIF89a\x01\0\x01\0\x80\0\0\xff\0\0\0\0\xff", 19) + pixel + pixel + ";";
    const auto bytes = std::as_bytes(std::span{file});
    auto frames = render::GifFrames::open({bytes.begin(), bytes.end()});
    REQUIRE(frames.has_value());
    REQUIRE(frames->count() == 2);
    Reader r;
    r.doc.reset(Document{std::vector{Block{.text = "words", .spans = {{0, 5, Style::image, "a.gif"}}}}});
    r.doc.set_picture("a.gif", {.image = *render::Image::from_rgba(1, 1, {0, 0, 0, 255}), .moving = std::make_shared<render::MovingPicture>(*frames)});
    app::WidgetTree tree{r};
    auto draw = [&, version = std::uint64_t{1}]() mutable { (void)tree.build_snapshot(300, 200, version++); };
    draw();
    const auto wake = tree.next_wake();
    REQUIRE(wake.has_value());
    CHECK(*wake <= std::chrono::steady_clock::now() + std::chrono::milliseconds(50));
    std::this_thread::sleep_until(*wake);
    tree.tick(std::chrono::steady_clock::now());
    draw();
    CHECK_FALSE(tree.next_wake().has_value());
}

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
    CHECK_FALSE(web_address_at("http://a" + std::string(1'000'000, ')'), 3));   // at once, however long the line
    CHECK(web_address_at("http://a" + std::string(4000, ')') + " b", 3) == std::pair<std::size_t, std::size_t>{0, 8});
    CHECK_FALSE(web_address_at("short", 99));
}

// --- The application's own keys (Vim's), the caret's shape, a line's place ------------------

namespace {
struct Modal : Page<Code> {
    std::vector<std::string> told;
    bool take = true;
    Modal() {
        model.doc.set_key_handler([this](const input::InputEvent& ev) {
            if (const auto* k = std::get_if<input::KeyPress>(&ev)) told.push_back("key " + ui::pressed_text(*k));
            if (const auto* t = std::get_if<input::TextInput>(&ev)) told.push_back("text " + t->text);
            if (const auto* q = std::get_if<input::Paste>(&ev)) told.push_back("paste " + q->text);
            return take;
        });
        click(over(0));
    }
    void type(char c) {
        send(input::KeyPress{c, 0});
        send(input::TextInput{std::string(1, c)});
    }
};
using Told = std::vector<std::string>;
} // namespace

TEST_CASE("a pressed key's name: what types is empty, a Mac's two modifiers keep their names") {
    namespace k = input::keys;
    namespace m = input::mods;
    CHECK(ui::pressed_text({k::d, 0x40}) == "Ctrl+D");
    CHECK(ui::pressed_text({k::d, m::gui}) == "Cmd+D");
    CHECK(ui::pressed_text({k::tab, 0x01}) == "Shift+Tab");
    CHECK(ui::pressed_text({k::escape, 0}) == "Esc");
    CHECK(ui::pressed_text({k::backspace, 0}) == "Backspace");
    CHECK(ui::pressed_text({k::delete_, 0}) == "Delete");
    CHECK(ui::pressed_text({k::enter, 0}) == "Enter");
    CHECK(ui::pressed_text({'[', 0x40}) == "Ctrl+[");
    CHECK(ui::pressed_text({k::a, 0}).empty());
    CHECK(ui::pressed_text({k::a, 0x01}).empty());
    CHECK(ui::pressed_text({k::space, 0}).empty());
    CHECK(ui::pressed_text({k::space, 0x40}) == "Ctrl+Space");
    CHECK(ui::pressed_text({k::e, 0x0200}).empty());   // AltGr
    CHECK(ui::pressed_text({0x400000E0, 0x40}).empty());   // Ctrl alone
}

TEST_CASE("a document's key handler gets keys, text and pastes before the editor, and what it takes does nothing") {
    Modal p;
    const std::string before = p.model.doc.text();
    p.type('x');
    p.send(input::KeyPress{input::keys::backspace, 0});
    p.send(input::KeyPress{input::keys::tab, 0});
    p.send(input::Paste{"pasted"});
    CHECK(p.told == Told{"text x", "key Backspace", "key Tab", "paste pasted"});
    CHECK(p.model.doc.text() == before);
    p.send(input::KeyPress{input::keys::v, 0x40});
    p.send(input::Paste{"the key's"});   // taken with its key
    CHECK(p.told.back() == "key Ctrl+V");
    p.take = false;
    p.type('x');
    CHECK(p.model.doc.text() == "x" + before);
    p.model.doc.set_key_handler({});
    p.type('y');
    CHECK(p.told.size() == 6);
    CHECK(p.model.doc.text() == "xy" + before);
}

TEST_CASE("a key the handler took brings neither its paste nor its letter") {
    Modal p;
    const std::string before = p.model.doc.text();
    p.send(input::KeyPress{input::keys::v, command});
    p.send(input::Paste{"clipboard"});
    CHECK(p.told.size() == 1);
    p.send(input::KeyPress{input::keys::x, 0x0100});
    p.send(input::TextInput{"x"});
    p.type('z');
    CHECK(p.told.back() == "text z");
    CHECK(p.model.doc.text() == before);
}

TEST_CASE("the find bar and an open completion list keep their keys from the handler, Escape excepted") {
    Modal p;
    p.take = false;
    p.model.doc.set_completer([](const Document&, Position) { return std::vector<Completion>{{.label = "one"}, {.label = "two"}}; });
    p.model.doc.complete(true);
    p.frame();
    p.told.clear();
    p.send(input::KeyPress{input::keys::down, 0});
    CHECK(p.told.empty());
    p.send(input::KeyPress{input::keys::escape, 0});
    CHECK(p.told == Told{"key Esc"});
    p.model.doc.open_find("x");
    p.frame();
    p.told.clear();
    p.type('q');
    p.send(input::KeyPress{input::keys::enter, 0});
    CHECK(p.told.empty());
}

TEST_CASE("a page offers no keys to the document's handler") {
    Page<Prose> p;
    int asked = 0;
    p.model.doc.set_key_handler([&](const input::InputEvent&) { return ++asked > 0; });
    p.click(p.over(0));
    p.send(input::KeyPress{input::keys::down, 0});
    p.send(input::TextInput{"x"});
    CHECK(asked == 0);
}

namespace {
std::optional<core::Rect> caret_box(const Page<Code>& p) {
    for (const auto& dl : p.snap->draw_lists)
        for (const auto& cmd : dl->commands)
            if (auto* r = std::get_if<render::FilledRect>(&cmd); r && r->color == p.tree.theme().cursor) return r->rect;
    return std::nullopt;
}
} // namespace

TEST_CASE("the caret as a block or an underline is as wide as its character, and a space at the line's end") {
    Page<Code> p;
    p.click(p.over(0));
    REQUIRE(caret_box(p));
    CHECK(caret_box(p)->extent.w.raw() == 2.f);
    p.model.doc.set_caret_shape(CaretShape::block);
    p.frame();
    REQUIRE(caret_box(p));
    const float tall = caret_box(p)->extent.h.raw();
    CHECK(caret_box(p)->extent.w.raw() == doctest::Approx(10.f));
    CHECK(tall > 10.f);
    p.model.doc.set_caret({0, p.model.doc[0].text.size()});
    p.frame();
    CHECK(caret_box(p)->extent.w.raw() == doctest::Approx(10.f));
    p.model.doc.set_caret_shape(CaretShape::underline);
    p.frame();
    CHECK(caret_box(p)->extent.h.raw() == 2.f);
}

TEST_CASE("selections set from outside, the lines in sight, and a line brought to a place") {
    Page<Code> p;
    std::string many;
    for (int i = 0; i < 200; ++i) many += "line\n";
    p.model.doc.assign(Document{many});
    p.click(p.over(0));
    const std::vector<Range> two{{{3, 1}, {3, 0}}, {{5, 0}, {5, 2}}};
    p.model.doc.set_selections(two);
    CHECK(p.model.doc.selections() == two);
    p.frame();
    const auto [first, count] = p.model.doc.visible_lines();
    CHECK(first == 0);
    CHECK(count >= 10);
    const auto seen = [&](LinePlace place) {
        p.model.doc.scroll_to(100, place);
        p.frame();
        return p.model.doc.visible_lines();
    };
    CHECK(seen(LinePlace::top).first == 100);
    const auto low = seen(LinePlace::bottom);
    CHECK(low.first + low.second - 1 == 100);
    const auto mid = seen(LinePlace::middle);
    CHECK(std::abs(static_cast<int>(mid.first + mid.second / 2) - 100) <= 1);
    CHECK(p.model.doc.caret() == Position{5, 2});
}

namespace {
struct Rows {
    Document doc{"one\ntwo"};
    render::FontRole family = render::FontRole::Ui;
    std::shared_ptr<View> shown;
    void view(app::ViewBuilder& vb) {
        vb.vstack([&] { shown = vb.text_view(doc, {.family = family}).rows(2).view; });
    }
};
} // namespace

TEST_CASE("rows(n) makes room for n lines of the font in use: nothing to scroll") {
    Page<Rows> p;
    CHECK(p.model.shown->content_h.raw() > 2 * 21.f);
    CHECK(p.model.shown->content_h.raw() == doctest::Approx(p.model.shown->viewport_h.raw()));
    p.model.doc.assign(Document{"one\ntwo\nthree"});
    p.frame();
    CHECK(p.model.shown->content_h.raw() > p.model.shown->viewport_h.raw() + 10.f);
}

TEST_CASE("what changes above the lines in sight does not move them: a picture that arrives, an edit elsewhere") {
    std::string many = "first\n";
    for (int i = 0; i < 200; ++i) many += "line " + std::to_string(i) + "\n";
    Document doc{many};
    View view{doc, {.family = render::FontRole::Mono, .wrap = false}};
    const auto draw = [&] { render::DrawList dl; view.draw(dl, window, theme); };
    draw();
    doc.replace({{0, 0}, {0, 0}}, "new\n");
    draw();
    CHECK(view.scroll.raw() == 0.f);   // at the top, the top shows
    view.scroll_to_line(100);
    draw();
    CHECK(view.line_at_top() == doctest::Approx(100));
    doc.replace({{0, 0}, {0, 0}}, "two\nmore\n");
    draw();
    CHECK(view.line_at_top() == doctest::Approx(102));
    doc.replace({{10, 0}, {20, 0}}, "");
    draw();
    CHECK(view.line_at_top() == doctest::Approx(92));
    doc.replace({{150, 0}, {150, 0}}, "below\n");
    draw();
    CHECK(view.line_at_top() == doctest::Approx(92));
}

// --- What a language server knows at the caret: a call's arguments, a name's uses ------------------

TEST_CASE("a call's hint is drawn over its line, the argument typed now in bold, and Escape takes it away") {
    Page<Code> p;
    p.click(p.over(0));
    p.model.doc.set_call_hint(CallHint{.at = {0, 0}, .text = "area(width, height)", .lit_begin = 5, .lit_end = 10, .note = "Of a box."});
    const auto bold = [&] {
        p.frame();
        std::string said;
        for (const auto& c : p.snap->overlay.commands)
            if (const auto* t = std::get_if<render::TextCmd>(&c); t && t->font.bold) said += t->text;
        return said;
    };
    CHECK(bold() == "width");
    p.send(input::KeyPress{input::keys::escape, 0});
    CHECK_FALSE(p.model.doc.call_hint());
    CHECK(bold().empty());
}

TEST_CASE("a call's hint out of sight, or past the end, is not drawn") {
    Document doc{numbered_lines(100)};
    Editor ed{doc, {.view = {.family = render::FontRole::Mono, .padding = 0}}};
    const auto drawn = [&] {
        render::DrawList dl;
        ed.view.draw(dl, window, theme);
        dl.clear();
        ed.draw_call_hint(dl, window, theme);
        return !dl.commands.empty();
    };
    doc.set_call_hint(CallHint{.at = {2, 0}, .text = "f(x)"});
    CHECK(drawn());
    CHECK(ed.call_hint_rect().origin.y.raw() + ed.call_hint_rect().extent.h.raw() == doctest::Approx(2 * 21.f));
    ed.view.scroll = core::DY{21.f * 50};
    CHECK_FALSE(drawn());
    doc.set_call_hint(CallHint{.at = {2000, 0}, .text = "f(x)"});
    CHECK_FALSE(drawn());
}

TEST_CASE("a name's uses are lit until the next edit") {
    Document doc{"name = 1\nprint(name)"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const auto lit = [&] {
        render::DrawList dl;
        view.draw(dl, window, theme);
        return std::ranges::count_if(dl.commands, [&](const auto& c) {
            const auto* r = std::get_if<render::FilledRect>(&c);
            return r && r->color.r == theme.text_muted.r && r->color.g == theme.text_muted.g && r->color.a < 255;
        });
    };
    doc.set_uses({{{0, 0}, {0, 4}}, {{1, 6}, {1, 10}}});
    CHECK(lit() == 2);
    doc.insert({0, 8}, "0");
    CHECK(lit() == 0);
}

TEST_CASE("lit lines have a colour of their own, and follow the edits") {
    Document doc{"one\ntwo\nthree"};
    View view{doc, {.family = render::FontRole::Mono, .padding = 0}};
    const auto lit = [&] {
        render::DrawList dl;
        view.draw(dl, window, theme);
        return std::ranges::count_if(dl.commands, [&](const auto& c) {
            const auto* r = std::get_if<render::FilledRect>(&c);
            return r && r->color == theme.lit_line;
        });
    };
    doc.set_lit_lines({2, 1, 2, 99});
    CHECK(doc.lit_lines() == std::vector<std::size_t>{1, 2});
    CHECK(lit() == 2);
    doc.insert({0, 0}, "zero\n");
    CHECK(doc.lit_lines() == std::vector<std::size_t>{2, 3});
    doc.erase({{2, 0}, {3, 0}});
    CHECK(doc.lit_lines().size() == 1);
    doc.set_lit_lines({});
    CHECK(lit() == 0);
}

// --- Editors as tall as their text, one above another ------------------------------------------------

namespace {
struct Cells {
    core::List<std::string> names;
    std::map<std::string, std::unique_ptr<Document>> docs;
    Cells() {
        names.push_back("a");
        names.push_back("b");
    }
    Document& doc(const std::string& name) {
        auto& kept = docs[name];
        if (!kept) kept = std::make_unique<Document>(name + "1\n" + name + "2");
        return *kept;
    }
    void view(app::ViewBuilder& vb) {
        vb.scroll([&] {
            vb.each(names, [this](app::ViewBuilder& part, const std::string& name) {
                part.text_editor(doc(name), {.view = {.family = render::FontRole::Mono, .padding = 0}}).grows();
            });
        });
    }
};

struct Notebook {
    Cells model;
    app::WidgetTree tree{model};
    std::unique_ptr<render::SceneSnapshot> snap;
    std::uint64_t version = 0;
    Notebook() { tree.set_text_measurer(&fixed); frame(); }
    void frame() {
        for (int i = 0; i < 4; ++i) {   // what asks for another frame gets it
            tree.tick(std::chrono::steady_clock::now());
            snap = tree.build_snapshot(400, 210, ++version);
            tree.clear_dirty();
        }
    }
    std::vector<const ui::WidgetNode*> editors() const {
        std::vector<const ui::WidgetNode*> found;
        const auto look = [&](auto& self, const ui::WidgetNode& n) -> void {
            if (n.canvas_text_height) found.push_back(&n);
            for (const auto& c : n.children) self(self, c);
        };
        look(look, tree.root());
        return found;
    }
    void type(const std::string& text) { app::widget_detail::route_event(tree, snap.get(), input::TextInput{text}); frame(); }
    void key(std::int32_t k) { app::widget_detail::route_event(tree, snap.get(), input::KeyPress{k, 0}); frame(); }
};
} // namespace

TEST_CASE("an editor that grows is as tall as its text, and the area around it follows the caret") {
    Notebook n;
    REQUIRE(n.editors().size() == 2);
    CHECK(n.editors()[0]->arranged_extent.h.raw() == doctest::Approx(42.f));
    CHECK(n.editors()[1]->absolute_y.raw() - n.editors()[0]->absolute_y.raw() >= 42.f);

    n.tree.set_focused(n.editors()[1]->id);
    n.frame();
    for (int i = 0; i < 12; ++i) n.key(input::keys::enter);
    const auto* typed = n.editors()[1];
    CHECK(typed->arranged_extent.h.raw() == doctest::Approx(14 * 21.f));
    const float caret_top = typed->absolute_y.raw() + 12 * 21.f;   // it began on the first line
    CHECK(caret_top >= 0.f);
    CHECK(caret_top + 21.f <= 210.5f);
}

TEST_CASE("a text as tall as it asks never shows a scrollbar, whatever its height rounds to") {
    for (float size = 11.f; size < 40.f; size += 0.37f) {
        Document doc{"One line"};
        View view(doc, {.size = size, .padding = 8.3f});
        render::DrawList dl;
        ui::Theme theme;
        theme.measurer = &fixed;
        view.draw(dl, {core::Width{300}, core::Height{100}}, theme);
        const float above = 1234.7f;   // its place in the page takes digits from it
        const float room = (above + view.ask_whole_height()) - above;
        view.draw(dl, {core::Width{300}, core::Height{room}}, theme);
        CHECK(view.content_h.raw() <= view.viewport_h.raw());
    }
}

TEST_CASE("a part keeps its widgets and the keyboard as others come, go and move") {
    Notebook n;
    const auto b = n.editors()[1]->id;
    n.tree.set_focused(b);
    n.model.names.insert(0, "new");
    n.frame();
    REQUIRE(n.editors().size() == 3);
    CHECK(n.editors()[2]->id == b);
    CHECK(n.tree.focused_id() == b);
    n.model.names.move(2, 0);
    n.frame();
    CHECK(n.editors()[0]->id == b);
    n.type("!");
    CHECK(n.model.doc("b")[0].text == "!b1");
    n.model.names.erase(1);
    n.frame();
    CHECK(n.editors().size() == 2);
    CHECK(n.tree.focused_id() == b);
}

TEST_CASE("a document says when the keyboard comes to it, not when its text or caret is changed for it") {
    Notebook p;
    int a = 0, b = 0;
    auto of_a = p.model.doc("a").on_focus().connect([&] { ++a; });
    auto of_b = p.model.doc("b").on_focus().connect([&] { ++b; });
    p.model.doc("b").assign(Document{"other\ntext"});
    p.model.doc("b").set_caret({1, 0});
    p.frame();
    CHECK(b == 0);
    p.model.doc("a").focus();
    p.frame();
    const int before = a;
    p.model.doc("b").focus();
    p.frame();
    CHECK(b == 1);
    p.model.doc("b").focus();   // it has it
    p.frame();
    CHECK(b == 1);
    CHECK(a == before);
    p.model.doc("a").focus();
    CHECK(a == before + 1);
}

namespace {
struct CountingHighlighter : Highlighter {
    mutable std::size_t letters = 0;
    State highlight(std::string_view line, State before, std::vector<Span>& out) const override {
        letters += line.size();
        for (std::size_t at = 0; at + 4 < line.size(); at += 8) out.push_back({at, at + 4, Style::keyword});
        return before;
    }
};

std::size_t letters_drawn(const render::DrawList& dl) {
    std::size_t n = 0;
    for (const auto& c : dl.commands)
        if (const auto* t = std::get_if<render::TextCmd>(&c)) n += t->text.size();
    return n;
}
} // namespace

TEST_CASE("of a file that is one long line, only what is in sight is drawn, and it has no colours") {
    std::string text;
    while (text.size() < 1'000'000) text += "<tag a=\"b\"/>";
    Document doc{"<head>\n" + text + "\n<tail>"};
    for (const bool wrap : {false, true}) {
        CAPTURE(wrap);
        const CountingHighlighter colours;
        View view{doc, {.family = render::FontRole::Mono, .wrap = wrap, .padding = 0, .highlighter = &colours, .minimap = true}};
        render::DrawList dl, again, further;
        view.draw(dl, window, theme);
        CHECK(colours.letters < 1000);
        CHECK(letters_drawn(dl) < 2000);
        view.draw(again, window, theme);
        CHECK(colours.letters < 1000);
        if (wrap) view.scroll = core::DY{50'000};
        else view.scroll_sideways(5'000'000.f);
        view.draw(further, window, theme);
        CHECK(letters_drawn(further) > 20);
        CHECK(letters_drawn(further) < 2000);
    }
}

TEST_CASE("the minimap colours the start of each line, no more than it shows") {
    std::string text;
    for (int k = 0; k < 50; ++k) text += std::string(5000, 'x') + "\n";
    Document doc{text};
    const CountingHighlighter colours;
    View view{doc, {.family = render::FontRole::Mono, .wrap = false, .padding = 0, .highlighter = &colours, .minimap = true}};
    render::DrawList first, second;
    view.draw(first, window, theme);
    const std::size_t before = colours.letters;
    view.draw(second, window, theme);
    CHECK(colours.letters - before < 60 * 400);
}

TEST_CASE("a selection in what a text set again keeps stays; on_selection tells of each, on a page to read too") {
    Document doc{numbered_lines(5)};
    Editor page{doc, {.read_only = true, .page = true}};
    std::vector<std::optional<Range>> told;
    const auto selected = doc.on_selection().connect([&](const std::optional<Range>& r) { told.push_back(r); });
    page.set_caret({1, 0});
    page.set_caret({1, 4}, true);
    REQUIRE(told.size() == 1);
    CHECK(told.back() == Range{{1, 0}, {1, 4}});
    doc.reset(Document{numbered_lines(5) + " and more"});
    CHECK(page.anchor() == Position{1, 0});
    CHECK(page.caret() == Position{1, 4});
    CHECK(told.size() == 1);   // the same selection: nothing to tell
    page.set_caret({2, 0});
    CHECK(told.back() == std::nullopt);
}

// --- Bubbles: <div data-bubble="right" data-time="14:02"> ------------------------------------------------------------

namespace {
struct Drawn {
    std::vector<render::RoundedRect> boxes;
    std::vector<render::TextCmd> texts;
    std::vector<prism::core::Rect> lines;
};

Drawn bubbles_of(std::vector<Block> blocks, const ui::Theme& t) {
    space_groups(blocks);
    Document doc{std::move(blocks)};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, t);
    Drawn out;
    for (const auto& c : dl.commands) {
        if (auto* r = std::get_if<render::RoundedRect>(&c)) out.boxes.push_back(*r);
        if (auto* x = std::get_if<render::TextCmd>(&c)) out.texts.push_back(*x);
        if (auto* f = std::get_if<render::FilledRect>(&c); f && std::min(f->rect.extent.w.raw(), f->rect.extent.h.raw()) <= 1.f) out.lines.push_back(f->rect);
    }
    return out;
}

const render::TextCmd* text_named(const Drawn& d, std::string_view s) {
    for (const auto& t : d.texts)
        if (t.text == s) return &t;
    return nullptr;
}

ui::Theme rounded() {
    ui::Theme t = theme;
    t.corner_radius = 8.f;
    return t;
}
} // namespace

TEST_CASE("a bubble is as wide as its text, on its side, rounded, and its blocks are one box as wide as the widest") {
    const Bubble right_last{.side = BubbleSide::right, .ends = true, .time = "14:02"};
    const auto d = bubbles_of({{.text = "hello", .tone = ui::Tone::info, .bubble = {.side = BubbleSide::right, .starts = true}},
                               {.text = "a longer line", .tone = ui::Tone::info, .bubble = right_last},
                               {.text = "hi", .bubble = {.side = BubbleSide::left, .starts = true, .ends = true}}},
                              rounded());
    REQUIRE(d.boxes.size() == 3);
    const auto& top = d.boxes[0].rect;
    const auto& under = d.boxes[1].rect;
    CHECK(top.origin.x.raw() + top.extent.w.raw() == doctest::Approx(window.w.raw()));   // on the right
    CHECK(top.extent.w.raw() < 0.75f * window.w.raw());                                  // shrunk to its text
    CHECK(under.origin.x == top.origin.x);                                               // one box: the widest's width
    CHECK(under.extent.w == top.extent.w);
    CHECK(d.boxes[0].radius == doctest::Approx(0.6f * 14.f));                             // 0.6em
    CHECK(d.boxes[0].color.a == 255);                                                     // opaque: its parts meet unseen
    const auto* hello = text_named(d, "hello");
    REQUIRE(hello);
    CHECK(hello->origin.x.raw() > top.origin.x.raw());                                   // the text inside the box
    const auto* meta = text_named(d, "14:02");
    REQUIRE(meta);
    CHECK(meta->size < hello->size);
    CHECK(meta->color == theme.text_muted);
    const float meta_right = meta->origin.x.raw() + fixed.width("14:02", meta->size, {});
    CHECK(meta_right <= under.origin.x.raw() + under.extent.w.raw());
    CHECK(meta_right > under.origin.x.raw() + under.extent.w.raw() - 20.f);              // in its right corner
    CHECK(meta->origin.y.raw() > text_named(d, "a longer line")->origin.y.raw() - 1.f);
    const auto& left = d.boxes[2].rect;
    CHECK(left.origin.x.raw() == doctest::Approx(0.f));                                  // the other side
    CHECK(left.origin.y.raw() > under.origin.y.raw() + under.extent.h.raw());
}

TEST_CASE("a long bubble wraps at its maximum width; two of one side are closer than two of different sides") {
    const std::string words = "many words that do not fit on one line of the bubble at all";
    const auto wide = bubbles_of({{.text = words, .bubble = {.side = BubbleSide::right, .max_width = 0.5f, .ends = true}}}, theme);
    REQUIRE(wide.boxes.size() == 1);
    CHECK(wide.boxes[0].rect.extent.w.raw() <= 0.5f * window.w.raw() + 0.5f);
    CHECK(wide.boxes[0].rect.extent.w.raw() > 0.4f * window.w.raw());
    CHECK(wide.boxes[0].rect.extent.h.raw() > 40.f);   // wrapped

    const auto gap_after = [](BubbleSide second) {
        const auto d = bubbles_of({{.text = "one", .bubble = {.side = BubbleSide::right, .ends = true}},
                                   {.text = "two", .bubble = {.side = second, .ends = true}}}, theme);
        REQUIRE(d.boxes.size() == 2);
        return d.boxes[1].rect.origin.y.raw() - (d.boxes[0].rect.origin.y.raw() + d.boxes[0].rect.extent.h.raw());
    };
    CHECK(gap_after(BubbleSide::right) > 0.f);
    CHECK(gap_after(BubbleSide::right) < gap_after(BubbleSide::left));
}

TEST_CASE("a fence in a bubble stays in it; two bubbles one after the other are two boxes") {
    const auto d = bubbles_of({{.text = "look:", .bubble = {.side = BubbleSide::right, .starts = true}},
                               {.text = "make all", .kind = BlockKind::code, .bubble = {.side = BubbleSide::right, .ends = true}},
                               {.text = "next", .bubble = {.side = BubbleSide::right, .starts = true, .ends = true}}},
                              theme);
    REQUIRE(d.boxes.size() == 3);
    CHECK(d.boxes[0].rect.origin.x == d.boxes[1].rect.origin.x);   // the fence's part: the bubble's width
    CHECK(d.boxes[0].rect.extent.w == d.boxes[1].rect.extent.w);
    const auto* make = text_named(d, "make all");
    REQUIRE(make);
    CHECK(make->origin.x.raw() > d.boxes[1].rect.origin.x.raw() + 0.6f * 14.f);   // its own room, in the box's
    const float end_of_first = d.boxes[1].rect.origin.y.raw() + d.boxes[1].rect.extent.h.raw();
    CHECK(d.boxes[2].rect.origin.y.raw() > end_of_first);                     // a gap: two messages
    CHECK(d.boxes[2].rect.origin.y.raw() - end_of_first < 0.5f * 14.f);       // a small one
}

TEST_CASE("a bubble that ends with a table is as wide as its columns, with its time under it") {
    const auto columns = std::make_shared<const std::vector<Column>>(std::vector<Column>{{.widest = "name"}, {.widest = "size"}});
    const auto row = [&](std::string text, int level, Bubble bubble) {
        return Block{.text = std::move(text), .kind = BlockKind::table_row, .level = level, .bubble = std::move(bubble), .columns = columns};
    };
    const auto d = bubbles_of({row("name\tsize", 1, {.side = BubbleSide::right, .starts = true}),
                               row("a.cpp\t12", 0, {.side = BubbleSide::right, .ends = true, .time = "14:02"})}, theme);
    REQUIRE(d.boxes.size() == 2);
    const auto& box = d.boxes[1].rect;
    for (const auto& line : d.lines) CHECK(line.origin.x.raw() >= box.origin.x.raw());   // the table's lines stay in it
    CHECK(d.lines.size() == 3);   // under the header, and between the cells of each row
    CHECK(box.extent.w.raw() < 0.5f * window.w.raw());
    CHECK(d.boxes[0].rect.extent.w == box.extent.w);
    CHECK(box.origin.x.raw() + box.extent.w.raw() == doctest::Approx(window.w.raw()));
    REQUIRE(text_named(d, "14:02"));
    CHECK(text_named(d, "14:02")->origin.y.raw() > text_named(d, "12")->origin.y.raw() + 10.f);
    CHECK(text_named(d, "14:02")->origin.y.raw() < box.origin.y.raw() + box.extent.h.raw());
}

TEST_CASE("a transcript set again with one more bubble lays out little, and keeps its bubbles") {
    const auto message = [](std::string text, BubbleSide side) {
        return Block{.text = std::move(text), .bubble = {.side = side, .starts = true, .ends = true}};
    };
    std::vector<Block> before;
    for (int k = 0; k < 200; ++k) before.push_back(message("message " + std::to_string(k), k % 2 ? BubbleSide::right : BubbleSide::left));
    auto after = before;
    after.push_back(message("the newest", BubbleSide::left));
    space_groups(before);
    space_groups(after);
    Document doc{before};
    View view{doc, {.padding = 0, .follow_tail = true}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    for (float was = -1.f; was != view.content_h.raw();) {   // at the bottom, once the heights there are known
        was = view.content_h.raw();
        view.scroll = core::DY{view.content_h.raw() - view.viewport_h.raw()};
        dl = {};
        view.draw(dl, window, theme);
    }
    const auto made = view.layouts_made();
    doc.assign(Document{after});
    dl = {};
    view.draw(dl, window, theme);
    CHECK(view.layouts_made() - made <= 4);   // the new one and the one before, whose gap after it changed
    bool newest = false;
    for (const auto& c : dl.commands)
        if (auto* t = std::get_if<render::TextCmd>(&c); t && t->text == "the newest") newest = true;
    CHECK(newest);   // followed to the end
    std::size_t boxes = 0;
    for (const auto& c : dl.commands) boxes += std::holds_alternative<render::RoundedRect>(c);
    CHECK(boxes > 3);
}

TEST_CASE("a bubble ending in a fence has its time under the fence, drawn over the box, not hidden by the fence") {
    std::vector<Block> blocks{{.text = "look:", .bubble = {.side = BubbleSide::right, .starts = true}},
                              {.text = "make all", .kind = BlockKind::code,
                               .bubble = {.side = BubbleSide::right, .ends = true, .time = "14:02"}}};
    space_groups(blocks);
    Document doc{std::move(blocks)};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    std::optional<std::size_t> ground_at, time_at;
    core::Rect ground{};
    float time_y = 0.f;
    for (std::size_t k = 0; k < dl.commands.size(); ++k) {
        if (auto* r = std::get_if<render::FilledRect>(&dl.commands[k]); r && r->color == theme.code_bg) { ground_at = k; ground = r->rect; }
        if (auto* t = std::get_if<render::TextCmd>(&dl.commands[k]); t && t->text == "14:02") { time_at = k; time_y = t->origin.y.raw(); }
    }
    REQUIRE(ground_at);
    REQUIRE(time_at);
    CHECK(*time_at > *ground_at);
    CHECK(time_y >= ground.origin.y.raw() + ground.extent.h.raw() - 0.5f);   // under it: its own line
}

namespace {
struct CodeBubble {
    std::vector<render::RoundedRect> boxes;
    std::vector<core::Rect> grounds;   // the code's grey bands
    std::vector<render::TextCmd> texts;
};

CodeBubble code_bubble(std::vector<Block> blocks) {
    space_groups(blocks);
    Document doc{std::move(blocks)};
    View view{doc, {.padding = 0}};
    render::DrawList dl;
    view.draw(dl, window, theme);
    CodeBubble out;
    for (const auto& c : dl.commands) {
        if (auto* r = std::get_if<render::RoundedRect>(&c)) out.boxes.push_back(*r);
        if (auto* r = std::get_if<render::FilledRect>(&c); r && r->color == theme.code_bg) out.grounds.push_back(r->rect);
        if (auto* x = std::get_if<render::TextCmd>(&c)) out.texts.push_back(*x);
    }
    return out;
}

bool within(const core::Rect& inner, const core::Rect& outer) {
    return inner.origin.x.raw() >= outer.origin.x.raw() - 0.5f
        && inner.origin.x.raw() + inner.extent.w.raw() <= outer.origin.x.raw() + outer.extent.w.raw() + 0.5f
        && inner.origin.y.raw() >= outer.origin.y.raw() - 0.5f
        && inner.origin.y.raw() + inner.extent.h.raw() <= outer.origin.y.raw() + outer.extent.h.raw() + 0.5f;
}

core::Rect hull(const std::vector<render::RoundedRect>& boxes) {
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (const auto& x : boxes) {
        l = std::min(l, x.rect.origin.x.raw());
        t = std::min(t, x.rect.origin.y.raw());
        r = std::max(r, x.rect.origin.x.raw() + x.rect.extent.w.raw());
        b = std::max(b, x.rect.origin.y.raw() + x.rect.extent.h.raw());
    }
    return {core::Point{core::X{l}, core::Y{t}}, core::Size{core::Width{r - l}, core::Height{b - t}}};
}
} // namespace

TEST_CASE("a bubble of a fence only holds the fence's band, as wide as its code, on its side") {
    const auto d = code_bubble({{.text = "make", .kind = BlockKind::code, .tone = ui::Tone::info,
                                 .bubble = {.side = BubbleSide::right, .starts = true, .ends = true}}});
    REQUIRE(!d.boxes.empty());
    REQUIRE(d.grounds.size() == 1);
    const auto box = hull(d.boxes);
    CHECK(within(d.grounds[0], box));
    CHECK(d.grounds[0].origin.x.raw() > box.origin.x.raw());   // within its padding
    CHECK(box.origin.x.raw() + box.extent.w.raw() == doctest::Approx(window.w.raw()));
    CHECK(box.extent.w.raw() < 0.5f * window.w.raw());         // shrunk to "make"
}

TEST_CASE("a bubble of text then a fence: one box, its width the wider's, the band inside it") {
    const std::string line = "make all of it again";
    const auto d = code_bubble({{.text = "run:", .tone = ui::Tone::info, .bubble = {.side = BubbleSide::right, .starts = true}},
                                {.text = line, .kind = BlockKind::code, .tone = ui::Tone::info,
                                 .bubble = {.side = BubbleSide::right, .ends = true}}});
    REQUIRE(d.grounds.size() == 1);
    const auto box = hull(d.boxes);
    CHECK(within(d.grounds[0], box));
    const render::TextCmd* code = nullptr;
    for (const auto& t : d.texts)
        if (t.text == line) code = &t;
    REQUIRE(code);
    CHECK(code->origin.x.raw() + fixed.width(line, code->size, {}) <= box.origin.x.raw() + box.extent.w.raw());
    CHECK(box.extent.w.raw() <= 0.75f * window.w.raw() + 0.5f);
}

TEST_CASE("a bubble ending in a fence has its time on a line of its own under the band, in the box") {
    const auto d = code_bubble({{.text = "make", .kind = BlockKind::code, .tone = ui::Tone::info,
                                 .bubble = {.side = BubbleSide::right, .starts = true, .ends = true, .time = "14:06"}}});
    REQUIRE(d.grounds.size() == 1);
    const render::TextCmd *time = nullptr, *code = nullptr;
    for (const auto& t : d.texts) {
        if (t.text == "14:06") time = &t;
        if (t.text == "make") code = &t;
    }
    REQUIRE((time && code));
    const auto box = hull(d.boxes);
    CHECK(time->origin.y.raw() >= d.grounds[0].origin.y.raw() + d.grounds[0].extent.h.raw() - 0.5f);
    CHECK(time->origin.x.raw() + fixed.width("14:06", time->size, {}) <= box.origin.x.raw() + box.extent.w.raw() + 0.5f);
    CHECK(time->origin.y.raw() + time->size <= box.origin.y.raw() + box.extent.h.raw() + 0.5f);
    CHECK(within(d.grounds[0], box));
}

TEST_CASE("a document's selection is that of the view last used: a click in another view leaves none") {
    Document doc{numbered_lines(5)};
    Editor one{doc, {}}, other{doc, {}};
    std::vector<std::optional<Range>> told;
    const auto selected = doc.on_selection().connect([&](const std::optional<Range>& r) { told.push_back(r); });
    one.set_caret({1, 0});
    one.set_caret({1, 4}, true);
    REQUIRE(doc.selected() == Range{{1, 0}, {1, 4}});
    other.set_caret({3, 0});
    CHECK(doc.selected() == std::nullopt);
    REQUIRE(told.size() == 2);
    CHECK(told.back() == std::nullopt);
    doc.insert({0, 0}, "x\n");   // the first view's selection moves; it is still not the one in use
    CHECK(doc.selected() == std::nullopt);
}

TEST_CASE("a bubble of very many blocks is cut into boxes, each as wide as all its blocks") {
    constexpr int blocks_in_all = 192, wide = 100;
    std::vector<Block> blocks;
    for (int i = 0; i < blocks_in_all; ++i)
        blocks.push_back({.text = i == wide ? "a line much wider than the others" : "short",
                          .bubble = {.side = BubbleSide::right, .starts = i == 0, .ends = i + 1 == blocks_in_all}});
    Document doc{std::move(blocks)};
    View view{doc, {}};
    const auto widths_of_parts = [](View& shown) {   // a part of the box for each block
        render::DrawList draws;
        shown.draw(draws, core::Size{window.w, core::Height{20000}}, theme);
        std::vector<float> widths;
        for (const auto& cmd : draws.commands)
            if (const auto* box = std::get_if<render::RoundedRect>(&cmd)) widths.push_back(box->rect.extent.w.raw());
        return widths;
    };
    const auto widths = widths_of_parts(view);
    REQUIRE(widths.size() == blocks_in_all);
    for (int i = 0; i < blocks_in_all; ++i) {
        CAPTURE(i);
        CHECK((widths[i] > widths[0]) == (i >= 64 && i < 128));
    }

    doc.erase({{0, 0}, {50, 0}});   // it begins further down: the boxes are counted from there
    View fresh{doc, {}};
    CHECK(widths_of_parts(view) == widths_of_parts(fresh));
    CHECK(widths_of_parts(view) != widths);
}
