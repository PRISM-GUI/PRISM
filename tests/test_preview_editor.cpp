// vb.previewed_editor: a code editor with a preview of its text beside it, a button in the
// editor's corner showing or hiding it, and a text_view in the preview that .follow_editor()
// scrolls to the editor's top source line.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <optional>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::input;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {

std::string numbered(int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += "line " + std::to_string(i) + (i + 1 < n ? "\n" : "");
    return s;
}

// Block i made from source lines 2i and 2i+1.
text::Document halves(int n) {
    std::vector<text::Block> blocks;
    for (int i = 0; i < n; ++i) blocks.push_back(text::Block{.text = "r" + std::to_string(i), .source_line = 2 * i});
    return text::Document{std::move(blocks)};
}

struct Page {
    text::Document source{numbered(400)};
    text::Document rendered = halves(200);
    Field<bool> shown{true};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.previewed_editor(source, "", shown, [&](WidgetTree::ViewBuilder& p) { p.text_view(rendered).follow_editor(); });
    }
};

std::optional<Rect> drawn_at(const SceneSnapshot& s, std::string_view text) {
    for (std::size_t i = 0; i < s.draw_lists.size(); ++i)
        for (auto& c : s.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return s.geometry[i].second;
    return std::nullopt;
}

// The smallest n with `prefix` + n drawn.
std::optional<int> first_drawn(const SceneSnapshot& s, std::string_view prefix) {
    std::optional<int> best;
    for (auto& dl : s.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text.starts_with(prefix)) {
                auto rest = t->text.substr(prefix.size());
                if (rest.empty() || rest.find_first_not_of("0123456789") != std::string::npos) continue;
                int n = std::stoi(rest);
                if (!best || n < *best) best = n;
            }
    return best;
}

std::shared_ptr<SceneSnapshot> frame(WidgetTree& tree, int n) {
    static_cast<void>(tree.build_snapshot(800, 400, n));
    return tree.build_snapshot(800, 400, n);
}

} // namespace

TEST_CASE("the preview's button has the word the program gives; without one the program alone opens it") {
    struct Results {
        text::Document source{numbered(10)};
        text::Document page = halves(3);
        Field<bool> shown{true};
        std::string button;
        void view(WidgetTree::ViewBuilder& vb) {
            vb.previewed_editor(source, "", shown, [&](WidgetTree::ViewBuilder& p) { p.text_view(page); }, button);
        }
    };
    Results named{.button = "PDF"};
    WidgetTree with_word(named);
    auto s = frame(with_word, 1);
    CHECK(drawn_at(*s, "PDF"));
    CHECK_FALSE(drawn_at(*s, "Preview"));
    const auto under_button = drawn_at(*s, "r0");

    Results bare;
    WidgetTree without(bare);
    s = frame(without, 1);
    CHECK_FALSE(drawn_at(*s, "Preview"));
    const auto at_top = drawn_at(*s, "r0");
    REQUIRE(under_button);
    REQUIRE(at_top);
    CHECK(at_top->origin.y < under_button->origin.y);
    bare.shown.set(false);
    CHECK_FALSE(drawn_at(*frame(without, 3), "r0"));
}

TEST_CASE("the preview shows beside the editor; the corner button hides it and shows it again") {
    Page page;
    WidgetTree tree{page};
    auto snap = frame(tree, 1);
    auto editor = drawn_at(*snap, "line 0"), preview = drawn_at(*snap, "r0"), button = drawn_at(*snap, "Preview");
    REQUIRE(editor);
    REQUIRE(preview);
    REQUIRE(button);
    CHECK(preview->origin.x.raw() > editor->origin.x.raw());   // beside it, on the right
    CHECK(preview->origin.y.raw() >= button->origin.y.raw() + button->extent.h.raw());   // the button covers none of it

    route_event(tree, snap.get(), MouseButton{button->center(), buttons::left, true});
    route_event(tree, snap.get(), MouseButton{button->center(), buttons::left, false});
    CHECK_FALSE(page.shown.get());
    snap = frame(tree, 3);
    CHECK_FALSE(drawn_at(*snap, "r0"));
    CHECK(drawn_at(*snap, "Preview"));   // the button stays, to show it again
}

TEST_CASE("the editor kept as the preview comes and goes still says its pointer: what it wired is where it is now") {
    Page page;
    WidgetTree tree{page};
    auto snap = frame(tree, 1);
    const auto pointer_at = [&](Point p) {
        route_event(tree, snap.get(), MouseMove{p});
        return tree.desired_cursor();
    };
    for (int n = 3; n < 9; n += 2) {
        const auto line = drawn_at(*snap, "line 0");
        REQUIRE(line);
        const Point text{line->origin.x + DX{100}, line->origin.y + DY{30}}, margin{line->origin.x + DX{4}, line->origin.y + DY{30}};
        CHECK(pointer_at(text) == CursorShape::Text);
        CHECK(pointer_at(margin) == CursorShape::Default);
        page.shown.set(!page.shown.get());
        snap = frame(tree, n);
    }
}

TEST_CASE("scrolling the editor scrolls the preview to the block made from its top line") {
    Page page;
    WidgetTree tree{page};
    auto snap = frame(tree, 1);
    auto editor = drawn_at(*snap, "line 0");
    REQUIRE(editor);
    for (int i = 0; i < 20; ++i)
        route_event(tree, snap.get(), MouseScroll{editor->center(), DX{0}, DY{-3}});
    snap = frame(tree, 3);
    snap = frame(tree, 5);
    auto top_line = first_drawn(*snap, "line ");
    auto top_block = first_drawn(*snap, "r");
    REQUIRE(top_line);
    REQUIRE(top_block);
    CHECK(*top_line > 20);
    CHECK(*top_block >= *top_line / 2 - 1);
    CHECK(*top_block <= *top_line / 2 + 1);
}
