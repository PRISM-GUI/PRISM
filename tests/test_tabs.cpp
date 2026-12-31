#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/delegate.hpp>
#include <prism/delegates/tabs_delegates.hpp>
#include <prism/core/field.hpp>
#include <prism/input/hit_test.hpp>
#include <prism/app/widget_tree.hpp>
namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}


// File-scope models for tests that use WidgetTree (reflection requires non-local types)

struct TabsTwoPageModel {
    prism::Field<prism::TabBar<>> tabs;
    prism::Field<bool> page_a{false};
    prism::Field<bool> page_b{true};

    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.tabs(tabs, [&] {
            vb.tab("Alpha", [&](prism::WidgetTree::ViewBuilder& tvb) { tvb.widget(page_a); });
            vb.tab("Beta", [&](prism::WidgetTree::ViewBuilder& tvb) { tvb.widget(page_b); });
        });
    }
};

struct TabsSinglePageModel {
    prism::Field<prism::TabBar<>> tabs;
    prism::Field<std::string> page{"hello"};

    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.tabs(tabs, [&] {
            vb.tab("Only", [&](prism::WidgetTree::ViewBuilder& tvb) { tvb.widget(page); });
        });
    }
};

struct TabsOverlayModel {
    prism::Field<prism::TabBar<>> tabs;
    prism::Field<std::string> page_a{"hello"};

    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.tabs(tabs, [&] {
            vb.tab("Alpha", [&](prism::WidgetTree::ViewBuilder& tvb) { tvb.widget(page_a); });
        });
    }
};


TEST_CASE("TabBar default constructs with selected=0") {
    prism::TabBar<> tb;
    CHECK(tb.selected == 0);
}

TEST_CASE("TabBar equality") {
    prism::TabBar<> a{.selected = 0};
    prism::TabBar<> b{.selected = 1};
    CHECK(a == a);
    CHECK(a != b);
}

TEST_CASE("TabBarEditState default constructs") {
    prism::TabBarEditState es;
    CHECK(!es.hovered_tab.has_value());
    CHECK(es.header_x_ranges.empty());
}

TEST_CASE("LayoutKind::Tabs exists") {
    auto kind = prism::LayoutKind::Tabs;
    CHECK(kind != prism::LayoutKind::Default);
}

namespace {
prism::Theme test_theme;
prism::WidgetNode make_node(prism::WidgetVisualState vs = {}) {
    prism::WidgetNode node;
    node.visual_state = vs;
    node.theme = &test_theme;
    return node;
}
}

TEST_CASE("Widget<TabBar> focus policy is tab_and_click") {
    static_assert(prism::Widget<prism::TabBar<>>::focus_policy == prism::FocusPolicy::tab_and_click);
}

TEST_CASE("Widget<TabBar> records header text") {
    prism::Field<prism::TabBar<>> field{{.selected = 0}};
    auto node = make_node();
    auto names = std::make_shared<std::vector<std::string>>(
        std::vector<std::string>{"Alpha", "Beta"});
    node.tab_names = names;
    prism::DrawList dl;
    prism::Widget<prism::TabBar<>>::record(dl, field, node);

    CHECK(!dl.commands.empty());

    auto* es = std::any_cast<prism::TabBarEditState>(&node.edit_state);
    REQUIRE(es);
    CHECK(es->header_x_ranges.size() == 2);
}

namespace {
std::vector<prism::Circle> circles_of(const prism::DrawList& dl) {
    std::vector<prism::Circle> out;
    for (const auto& cmd : dl.commands)
        if (const auto* c = std::get_if<prism::Circle>(&cmd)) out.push_back(*c);
    return out;
}
} // namespace

TEST_CASE("a marked tab has a dot of its tone before its title, by title wherever the tab is") {
    prism::Field<prism::TabBar<>> field{{.selected = 0, .marks = {{"Beta", prism::Tone::warning}, {"Gone", prism::Tone::error}}}};
    auto node = make_node();
    node.tab_names = std::make_shared<std::vector<std::string>>(std::vector<std::string>{"Alpha", "Beta"});
    prism::DrawList dl;
    prism::Widget<prism::TabBar<>>::record(dl, field, node);

    const auto dots = circles_of(dl);
    REQUIRE(dots.size() == 1);   // none for Alpha, none for a title no tab has
    const auto& es = node.peek<prism::TabBarEditState>();
    const auto [beta_x0, beta_x1] = es.header_x_ranges[1];
    CHECK(dots[0].color == node.theme->warning);
    CHECK(dots[0].center.x.raw() > beta_x0.raw());
    CHECK(dots[0].center.x.raw() < beta_x0.raw() + prism::tabs_detail::tab_padding.raw());   // before the title, in the padding

    *node.tab_names = {"Beta", "Alpha"};   // moved: the dot goes with it
    prism::DrawList moved;
    prism::Widget<prism::TabBar<>>::record(moved, field, node);
    REQUIRE(circles_of(moved).size() == 1);
    CHECK(circles_of(moved)[0].center.x.raw() < node.peek<prism::TabBarEditState>().header_x_ranges[0].second.raw());
}

TEST_CASE("a tab shows its bar's title instead of the one built, an icon before it, both in its tone") {
    prism::Field<prism::TabBar<>> field{{.selected = 0, .titles = {"", "Beta: done"}, .icons = {"", "*"},
                                         .tones = {prism::Tone::error, prism::Tone::added}}};
    auto node = make_node();
    node.tab_names = std::make_shared<std::vector<std::string>>(std::vector<std::string>{"Alpha", "Beta"});
    prism::DrawList dl;
    prism::Widget<prism::TabBar<>>::record(dl, field, node);
    const auto text = [&](std::string_view s) -> const prism::TextCmd* {
        for (const auto& cmd : dl.commands)
            if (const auto* t = std::get_if<prism::TextCmd>(&cmd); t && t->text == s) return t;
        return nullptr;
    };
    REQUIRE(text("Alpha"));
    CHECK(text("Alpha")->color == node.theme->error);   // no icon: the title takes the tone
    CHECK_FALSE(text("Beta"));
    REQUIRE(text("Beta: done"));
    REQUIRE(text("*"));
    CHECK(text("*")->color == node.theme->line_added);
    CHECK(text("Beta: done")->color != node.theme->line_added);
    CHECK(text("*")->origin.x.raw() < text("Beta: done")->origin.x.raw());
    const auto& es = node.peek<prism::TabBarEditState>();
    CHECK(text("Beta: done")->origin.x.raw() < es.header_x_ranges[1].second.raw());   // the tab is as wide as it shows
}

TEST_CASE("tabs_handle_input: Left/Right switches tabs") {
    prism::Field<prism::TabBar<>> field{{.selected = 0}};
    auto node = make_node({.focused = true});
    auto names = std::make_shared<std::vector<std::string>>(
        std::vector<std::string>{"A", "B", "C"});
    node.tab_names = names;

    prism::DrawList dl;
    prism::Widget<prism::TabBar<>>::record(dl, field, node);

    prism::Widget<prism::TabBar<>>::handle_input(
        field, prism::KeyPress{prism::keys::right, 0}, node);
    CHECK(field.get().selected == 1);

    prism::Widget<prism::TabBar<>>::handle_input(
        field, prism::KeyPress{prism::keys::left, 0}, node);
    CHECK(field.get().selected == 0);

    // Left wraps to last
    prism::Widget<prism::TabBar<>>::handle_input(
        field, prism::KeyPress{prism::keys::left, 0}, node);
    CHECK(field.get().selected == 2);
}

TEST_CASE("ViewBuilder tabs() creates tree with two tabs") {
    TabsTwoPageModel model;
    prism::WidgetTree tree(model);

    CHECK(!tree.focus_order().empty());

    auto snap = tree.build_snapshot(800, 600, 1);
    CHECK(snap != nullptr);
    CHECK(snap->geometry.size() >= 2);
}

TEST_CASE("Tab switch rematerializes content") {
    TabsTwoPageModel model;
    prism::WidgetTree tree(model);
    auto snap1 = tree.build_snapshot(800, 600, 1);
    CHECK(snap1 != nullptr);

    model.tabs.set(prism::TabBar<>{.selected = 1});
    auto snap2 = tree.build_snapshot(800, 600, 2);
    CHECK(snap2 != nullptr);
    CHECK(!snap2->geometry.empty());
}

TEST_CASE("Inactive tab field changes reflected on switch back") {
    TabsTwoPageModel model;
    prism::WidgetTree tree(model);
    auto snap1 = tree.build_snapshot(800, 600, 1);
    CHECK(snap1 != nullptr);

    model.tabs.set(prism::TabBar<>{.selected = 1});
    auto snap2 = tree.build_snapshot(800, 600, 2);
    CHECK(snap2 != nullptr);

    model.page_a.set(true);

    model.tabs.set(prism::TabBar<>{.selected = 0});
    auto snap3 = tree.build_snapshot(800, 600, 3);
    CHECK(snap3 != nullptr);
}

TEST_CASE("Single tab produces valid snapshot") {
    TabsSinglePageModel model;
    prism::WidgetTree tree(model);
    auto snap = tree.build_snapshot(800, 600, 1);
    CHECK(snap != nullptr);
    CHECK(!snap->geometry.empty());
}

TEST_CASE("Tab bar is in focus order, Tab key moves to content") {
    TabsTwoPageModel model;
    prism::WidgetTree tree(model);
    auto snap = tree.build_snapshot(800, 600, 1);
    CHECK(snap != nullptr);

    CHECK(tree.focus_order().size() >= 2);

    tree.focus_next();
    auto bar_id = tree.focused_id();
    CHECK(bar_id != 0);

    tree.focus_next();
    auto content_id = tree.focused_id();
    CHECK(content_id != bar_id);
}

TEST_CASE("Click on tab header switches tab") {
    TabsTwoPageModel model;
    prism::WidgetTree tree(model);
    auto snap = tree.build_snapshot(800, 600, 1);
    CHECK(snap != nullptr);

    tree.focus_next();
    auto bar_id = tree.focused_id();

    // Second tab starts after "Alpha" (5 chars * 8px + 32px padding = 72px)
    prism::MouseButton click{prism::Point{prism::X{80}, prism::Y{10}}, 1, true};
    tree.dispatch(bar_id, click);

    CHECK(model.tabs.get().selected == 1);
}

TEST_CASE("close_overlays does not destroy tabs state") {
    TabsOverlayModel model;
    prism::WidgetTree tree(model);
    auto snap1 = tree.build_snapshot(800, 600, 1);
    CHECK(snap1 != nullptr);

    tree.close_overlays();

    auto snap2 = tree.build_snapshot(800, 600, 2);
    CHECK(snap2 != nullptr);
    CHECK(!snap2->geometry.empty());
}

#if __cpp_impl_reflection
struct GeneralPage {
    prism::Field<std::string> username{"jean"};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.widget(username); }
};

struct AdvancedPage {
    prism::Field<bool> dark_mode{false};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.widget(dark_mode); }
};

struct Pages {
    GeneralPage general;
    AdvancedPage advanced;
};

struct ReflectiveTabModel {
    prism::Field<prism::TabBar<Pages>> tabs;
    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.tabs(tabs);
    }
};

TEST_CASE("TabBar<S> reflective mode: tabs from struct members") {
    ReflectiveTabModel model;
    prism::WidgetTree tree(model);

    auto snap = tree.build_snapshot(800, 600, 1);
    CHECK(snap != nullptr);
    CHECK(!snap->geometry.empty());

    model.tabs.value.selected = 1;
    model.tabs.on_change().emit(model.tabs.value);
    auto snap2 = tree.build_snapshot(800, 600, 2);
    CHECK(snap2 != nullptr);
}
#endif

TEST_CASE("tab headers are as wide as their measured names") {
    struct M final : prism::TextMeasurer {   // 'm' = 10, others 2
        float width(std::string_view s, float, prism::render::FontStyle) const override {
            float w = 0; for (char c : s) w += c == 'm' ? 10.f : 2.f; return w;
        }
    } m;
    prism::Theme theme;
    theme.measurer = &m;
    prism::Field<prism::TabBar<>> field{{.selected = 0}};
    prism::WidgetNode node;
    node.theme = &theme;
    node.tab_names = std::make_shared<std::vector<std::string>>(std::vector<std::string>{"mi", "m"});
    prism::DrawList dl;
    prism::Widget<prism::TabBar<>>::record(dl, field, node);
    auto& es = std::any_cast<prism::TabBarEditState&>(node.edit_state);
    REQUIRE(es.header_x_ranges.size() == 2);
    CHECK((es.header_x_ranges[0].second - es.header_x_ranges[0].first).raw() == doctest::Approx(32.f + 12.f));
    CHECK((es.header_x_ranges[1].second - es.header_x_ranges[1].first).raw() == doctest::Approx(32.f + 10.f));
}

TEST_CASE("a non-ASCII tab name is not sized per byte") {
    prism::Theme theme;   // no measurer: estimate, but per character
    prism::Field<prism::TabBar<>> field{{.selected = 0}};
    prism::WidgetNode node;
    node.theme = &theme;
    node.tab_names = std::make_shared<std::vector<std::string>>(std::vector<std::string>{"\xC3\xA9\xC3\xA9"});
    prism::DrawList dl;
    prism::Widget<prism::TabBar<>>::record(dl, field, node);
    auto& es = std::any_cast<prism::TabBarEditState&>(node.edit_state);
    CHECK((es.header_x_ranges[0].second - es.header_x_ranges[0].first).raw()
          == doctest::Approx(32.f + 2.f * 0.6f * 14.f));
}

// --- pages: tabs without the header, the app picks the page ---

struct PagesModel {
    prism::Field<prism::TabBar<>> page;
    prism::Field<prism::Label<>> first{{"first page"}};
    prism::Field<prism::Label<>> second{{"second page"}};
    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.pages(page, [&] {
            vb.tab("First", [&](prism::WidgetTree::ViewBuilder& p) { p.widget(first); });
            vb.tab("Second", [&](prism::WidgetTree::ViewBuilder& p) { p.widget(second); });
        });
    }
};

namespace {
bool draws_text(const prism::SceneSnapshot& s, std::string_view text) {
    for (auto& dl : s.draw_lists)
        if (dl) for (auto& c : dl->commands)
            if (auto* t = std::get_if<prism::TextCmd>(&c); t && t->text == text) return true;
    return false;
}
}

TEST_CASE("pages show only the selected page, with no tab header") {
    PagesModel model;
    prism::WidgetTree tree(model);
    auto snap = tree.build_snapshot(400, 300, 1);
    CHECK(draws_text(*snap, "first page"));
    CHECK_FALSE(draws_text(*snap, "second page"));
    CHECK_FALSE(draws_text(*snap, "First"));   // no header
    model.page.set({.selected = 1});
    snap = tree.build_snapshot(400, 300, 2);
    CHECK(draws_text(*snap, "second page"));
    CHECK_FALSE(draws_text(*snap, "first page"));
    // the page starts at the top: no room left for a header
    for (auto& [id, r] : snap->geometry) if (id != 0) CHECK(r.origin.y.raw() < 2.f);
}

namespace {
// Twelve tabs in a bar with room for about four.
struct CrowdedBar {
    prism::Field<prism::TabBar<>> field{{.selected = 0}};
    prism::WidgetNode node = make_node();
    static constexpr float width = 400.f;

    CrowdedBar() {
        node.tab_names = std::make_shared<std::vector<std::string>>(12, "Some panel");
        node.canvas_bounds.extent = prism::Size{prism::Width{width}, prism::Height{32.f}};
        draw();
    }
    void draw() {
        prism::DrawList dl;
        prism::Widget<prism::TabBar<>>::record(dl, field, node);
    }
    void select(size_t i) {
        field.set({.selected = i});
        draw();
    }
    void send(const prism::InputEvent& ev) {
        prism::Widget<prism::TabBar<>>::handle_input(field, ev, node);
        draw();
    }
    void press(float x) {
        send(prism::MouseButton{.position = prism::Point{prism::X{x}, prism::Y{10.f}}, .button = 1, .pressed = true});
    }
    std::pair<float, float> tab(size_t i) const {
        auto [x0, x1] = node.peek<prism::TabBarEditState>().header_x_ranges[i];
        return {x0.raw(), x1.raw()};
    }
    bool in_sight(size_t i) const { return tab(i).first >= 0.f && tab(i).second <= width; }
};
}

TEST_CASE("in a crowded bar the selected tab is brought in sight") {
    CrowdedBar bar;
    CHECK(bar.in_sight(0));
    CHECK_FALSE(bar.in_sight(11));
    bar.select(11);
    CHECK(bar.in_sight(11));
    bar.select(5);
    CHECK(bar.in_sight(5));
    bar.select(0);
    CHECK(bar.tab(0).first == 0.f);
}

TEST_CASE("the wheel moves a crowded bar's tabs, to its ends and no further") {
    CrowdedBar bar;
    const prism::MouseScroll down{.position = prism::Point{prism::X{10.f}, prism::Y{10.f}}, .dx = prism::DX{0.f}, .dy = prism::DY{-1.f}};
    bar.send(down);
    CHECK(bar.tab(0).first < 0.f);
    CHECK(bar.field.get().selected == 0);   // looked at, not picked
    for (int i = 0; i < 100; ++i) bar.send(down);
    CHECK(bar.in_sight(11));
    CHECK(bar.tab(11).second > CrowdedBar::width / 2.f);
    auto up = down;
    up.dy = prism::DY{1.f};
    for (int i = 0; i < 100; ++i) bar.send(up);
    CHECK(bar.tab(0).first == 0.f);
}

TEST_CASE("the arrows at a crowded bar's end move its tabs, and no tab is picked through them") {
    CrowdedBar bar;
    bar.press(CrowdedBar::width - 12.f);
    CHECK(bar.field.get().selected == 0);
    const float moved = bar.tab(0).first;
    CHECK(moved < 0.f);
    bar.press(CrowdedBar::width - 32.f);
    CHECK(bar.tab(0).first > moved);
    CHECK(bar.field.get().selected == 0);
}

TEST_CASE("a bar with room for its tabs has no arrows and does not move") {
    CrowdedBar bar;
    bar.node.tab_names = std::make_shared<std::vector<std::string>>(2, "Some panel");
    bar.draw();
    bar.press(CrowdedBar::width - 12.f);
    bar.send(prism::MouseScroll{.position = prism::Point{prism::X{10.f}, prism::Y{10.f}}, .dx = prism::DX{0.f}, .dy = prism::DY{-1.f}});
    CHECK(bar.tab(0).first == 0.f);
    CHECK(bar.field.get().selected == 0);
}

TEST_CASE("a crowded bar given more room shows its tabs from the first one") {
    CrowdedBar bar;
    bar.select(11);
    bar.node.canvas_bounds.extent.w = prism::Width{3000.f};
    bar.draw();
    CHECK(bar.tab(0).first == 0.f);
    CHECK(bar.in_sight(0));
}
