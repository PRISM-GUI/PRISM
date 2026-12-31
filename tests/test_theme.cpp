#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/context.hpp>
#include <prism/core/field.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/text_metrics.hpp>
#include <prism/input/hit_test.hpp>
namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}


TEST_CASE("default_theme returns consistent values") {
    auto t = prism::classic_dark_theme();
    CHECK(t.surface.r == 45);
    CHECK(t.surface.g == 45);
    CHECK(t.surface.b == 55);
    CHECK(t.primary.r == 40);
    CHECK(t.primary.g == 105);
    CHECK(t.primary.b == 180);
    CHECK(t.focus_ring.r == 80);
    CHECK(t.focus_ring.g == 160);
    CHECK(t.focus_ring.b == 240);
    CHECK(t.accent.r == 0);
    CHECK(t.accent.g == 140);
    CHECK(t.accent.b == 200);
}

TEST_CASE("Theme is copy-constructible and modifiable") {
    auto t = prism::classic_dark_theme();
    t.primary = prism::Color::rgba(255, 0, 0);
    CHECK(t.primary.r == 255);
    auto t2 = prism::classic_dark_theme();
    CHECK(t2.primary.r == 40);
}

struct ThemeTestModel {
    prism::Field<bool> toggle{false};
    prism::Field<std::string> name{"hello"};

    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.vstack(toggle, name);
    }
};

TEST_CASE("WidgetTree propagates theme to all nodes") {
    ThemeTestModel model;
    prism::WidgetTree tree(model);
    auto& root = tree.root();
    CHECK(root.theme != nullptr);
    for (auto& child : root.children) {
        CHECK(child.theme != nullptr);
        CHECK(child.theme == root.theme);
    }
}

TEST_CASE("WidgetTree theme matches default_theme") {
    ThemeTestModel model;
    prism::WidgetTree tree(model);
    CHECK(tree.theme().primary == prism::default_theme().primary);
    CHECK(tree.theme().surface == prism::default_theme().surface);
}

TEST_CASE("Theme has divider colors distinct from scrollbar thumb") {
    prism::Theme t;
    bool has_color = t.divider.r != 0 || t.divider.g != 0 || t.divider.b != 0;
    CHECK(has_color);
    CHECK(t.divider_hover.a > t.divider.a);
}

namespace {
// WCAG 2 contrast ratio (https://www.w3.org/TR/WCAG21/#dfn-contrast-ratio): 4.5 is AA for text.
double luminance(prism::Color c) {
    auto lin = [](double v) { v /= 255.0; return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.r) + 0.7152 * lin(c.g) + 0.0722 * lin(c.b);
}
double contrast(prism::Color a, prism::Color b) {
    double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
void check_readable(const prism::Theme& t) {
    CHECK(contrast(t.text, t.surface) >= 4.5);
    CHECK(contrast(t.text, t.button) >= 4.5);
    CHECK(contrast(t.text, t.button_hover) >= 4.5);
    CHECK(contrast(t.text, t.button_active) >= 4.5);
    CHECK(contrast(t.text, t.canvas_bg) >= 4.5);
    CHECK(contrast(t.syntax_property, t.canvas_bg) >= 4.5);
    CHECK(contrast(t.syntax_variable, t.canvas_bg) >= 4.5);
    CHECK(contrast(t.syntax_operator, t.canvas_bg) >= 4.5);
    CHECK(contrast(t.text, t.popup_bg) >= 4.5);
    CHECK(contrast(t.text_on_primary, t.primary) >= 4.5);
    CHECK(contrast(t.text_on_primary, t.popup_highlight) >= 4.5);
    CHECK(contrast(t.tab_text_active, t.tab_active_bg) >= 4.5);
    CHECK(contrast(t.chrome_text, t.chrome_bg) >= 4.5);
    CHECK(contrast(t.text, t.table_row_even) >= 4.5);
    CHECK(contrast(t.text, t.table_selected) >= 4.5);
    CHECK(contrast(t.text_muted, t.surface) >= 3.0);
}

struct Labelled {
    prism::Field<prism::Label<>> hello{{"hello"}};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.widget(hello); }
};

std::optional<prism::Color> text_color(const prism::SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<prism::TextCmd>(&c); t && t->text == text) return t->color;
    return std::nullopt;
}
}

TEST_CASE("the dark theme is the default; both themes keep text readable") {
    CHECK(prism::dark_theme().surface == prism::default_theme().surface);
    check_readable(prism::classic_dark_theme());
    auto light = prism::classic_light_theme();
    check_readable(light);
    CHECK(luminance(light.canvas_bg) > luminance(light.text));   // dark text on a light window
}

TEST_CASE("the modern themes keep text readable, on their gradients too") {
    for (const auto& t : {prism::modern_dark_theme(), prism::modern_light_theme()}) {
        check_readable(t);
        CHECK(contrast(t.text_on_primary, t.primary_fill.from) >= 4.5);
        CHECK(contrast(t.text_on_primary, t.primary_fill.to) >= 4.5);
        CHECK(contrast(t.text_on_primary, t.accent_fill.from) >= 4.5);
        CHECK(contrast(t.text_on_primary, t.accent_fill.to) >= 4.5);
    }
}

TEST_CASE("set_theme repaints every widget, and keeps the backend's measurer") {
    Labelled model;
    prism::WidgetTree tree(model);
    struct Fixed final : prism::TextMeasurer {
        float width(std::string_view t, float, prism::render::FontStyle) const override { return 5.f * float(t.size()); }
    } measurer;
    tree.set_text_measurer(&measurer);
    auto snap = tree.build_snapshot(300, 200, 1);
    CHECK(text_color(*snap, "hello") == prism::default_theme().text_muted);   // a label is muted text
    tree.set_theme(prism::classic_light_theme());
    snap = tree.build_snapshot(300, 200, 2);
    CHECK(text_color(*snap, "hello") == prism::classic_light_theme().text_muted);
    CHECK(tree.theme().measurer == &measurer);
}

TEST_CASE("the snapshot carries the window's own colors, for the backend") {
    Labelled model;
    prism::WidgetTree tree(model);
    auto snap = tree.build_snapshot(300, 200, 1);
    CHECK(snap->window.background == prism::default_theme().canvas_bg);
    tree.set_theme(prism::classic_light_theme());
    snap = tree.build_snapshot(300, 200, 2);
    CHECK(snap->window.background == prism::classic_light_theme().canvas_bg);
    CHECK(snap->window.chrome_bg == prism::classic_light_theme().chrome_bg);
    CHECK(snap->window.chrome_text == prism::classic_light_theme().chrome_text);
}

TEST_CASE("mix weights the second colour's every channel") {
    using prism::Color;
    const Color surface = Color::rgba(25, 28, 38);      // a dark card
    const Color source = Color::rgba(63, 208, 201);     // its family
    CHECK(prism::ui::mix(surface, source, 0.f) == surface);
    CHECK(prism::ui::mix(surface, source, 1.f) == source);
    CHECK(prism::ui::mix(surface, source, 0.2f) == Color::rgba(33, 64, 71));      // the header
    CHECK(prism::ui::mix(Color::rgba(220, 220, 220), source, 0.6f) == Color::rgba(126, 213, 209));
    CHECK(prism::ui::mix(Color::rgba(10, 20, 30, 0), Color::rgba(10, 20, 30, 255), 0.5f).a == 128);
}

namespace {
// The node board's look as the plan's Global Constraints name it: look A is the dark theme, look B
// the light one. The mockups' header tints do not fall out of the mixing rule the plan states, so
// the rule wins: a header is mix(surface, family, 0.2), its family label mix(text, family, 0.6).
struct BoardLook {
    prism::Color board_bg, grid, surface, border, border_selected, probe_bg, probe_text, family_default;
    bool dots;
    std::array<prism::Color, prism::ui::node_wire_slots> wires;   // by wire slot
    std::vector<prism::Theme::NodeFamily> families;
};

prism::Color rgba(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
    return prism::Color::rgba(r, g, b, a);
}

void check_look(const prism::Theme& t, const BoardLook& want) {
    CHECK(t.node_board_bg == want.board_bg);
    CHECK(t.node_grid == want.grid);
    CHECK(t.node_grid_dots == want.dots);
    CHECK(t.node_surface == want.surface);
    CHECK(t.node_border == want.border);
    CHECK(t.node_border_selected == want.border_selected);
    CHECK(t.node_probe_bg == want.probe_bg);
    CHECK(t.node_probe_text == want.probe_text);
    CHECK(t.node_family_default == want.family_default);
    CHECK(t.node_wires == want.wires);
    CHECK(t.node_families == want.families);
    CHECK(t.node_glow == rgba(t.accent.r, t.accent.g, t.accent.b, 89));   // the accent at 35 %
}

const BoardLook look_a{
    .board_bg = rgba(14, 16, 22),        // #0e1016
    .grid = rgba(38, 42, 54),            // #262a36
    .surface = rgba(25, 28, 38),         // #191c26
    .border = rgba(42, 47, 61),          // #2a2f3d
    .border_selected = rgba(58, 66, 88), // #3a4258
    .probe_bg = rgba(31, 36, 51),        // #1f2433
    .probe_text = rgba(207, 227, 255),   // #cfe3ff
    .family_default = rgba(154, 161, 178),
    .dots = true,
    .wires = {rgba(78, 161, 255), rgba(242, 163, 58), rgba(95, 211, 141), rgba(169, 139, 255),
              rgba(238, 241, 247), rgba(154, 161, 178)},
    .families = {{"source", rgba(63, 208, 201)}, {"filter", rgba(169, 139, 255)},
                 {"math", rgba(242, 163, 58)}, {"display", rgba(95, 211, 141)}},
};

const BoardLook look_b{
    .board_bg = rgba(245, 244, 240),        // #f5f4f0
    .grid = rgba(235, 233, 227),            // #ebe9e3
    .surface = rgba(255, 255, 255),         // #ffffff
    .border = rgba(20, 22, 30, 31),         // rgba(20,22,30,0.12)
    .border_selected = rgba(70, 76, 96),
    .probe_bg = rgba(255, 255, 255),
    .probe_text = rgba(36, 38, 43),         // #24262b
    .family_default = rgba(120, 126, 138),
    .dots = false,
    .wires = {rgba(47, 111, 222), rgba(217, 130, 43), rgba(31, 122, 69), rgba(122, 90, 248),
              rgba(36, 38, 43), rgba(94, 99, 110)},
    .families = {{"source", rgba(26, 158, 143)}, {"filter", rgba(122, 90, 248)},
                 {"math", rgba(217, 130, 43)}, {"display", rgba(31, 122, 69)}},
};
}

TEST_CASE("the dark theme is the board's look A") { check_look(prism::classic_dark_theme(), look_a); }

TEST_CASE("the light theme is the board's look B") {
    check_look(prism::classic_light_theme(), look_b);
    CHECK(prism::classic_light_theme().accent == rgba(47, 111, 222));   // #2f6fde, with the waveform wire
}

namespace {
struct OneCheckbox {
    prism::Field<prism::ui::Checkbox> notify{{.checked = true, .label = "Mail notification"}};
    prism::Field<prism::ui::Checkbox> beta{{.checked = false, .label = "Beta"}};
    void view(prism::app::ViewBuilder& vb) {
        vb.hstack([&] {
            vb.widget(notify);
            vb.gap(16.f);
            vb.widget(beta);
        });
    }
};

float checkbox_height(const prism::ui::Theme& theme) {
    OneCheckbox model;
    prism::WidgetTree tree{model};
    tree.set_theme(theme);
    const auto snap = tree.build_snapshot(300, 100, 1);
    REQUIRE(snap != nullptr);
    // The checkbox's own rect: the first leaf named after its member.
    for (const auto& [id, rect] : snap->geometry)
        if (rect.extent.w.raw() > 100.f && rect.extent.w.raw() < 250.f) return rect.extent.h.raw();
    return 0.f;
}
} // namespace

// A rounded theme draws no surface behind a checkbox's row; the row keeps its height anyway.
TEST_CASE("a checkbox is as tall in a rounded theme as in the classic one") {
    CHECK(checkbox_height(prism::ui::classic_dark_theme()) == doctest::Approx(30.f));
    CHECK(checkbox_height(prism::ui::modern_dark_theme()) == doctest::Approx(30.f));
}

// An app sets its theme after the window's first frame (model_app's setup): the layout must
// follow the new theme's drawing, not keep the sizes the old one gave.
TEST_CASE("switching to a rounded theme after a first frame keeps the checkbox's height") {
    OneCheckbox model;
    prism::WidgetTree tree{model};
    REQUIRE(tree.build_snapshot(300, 100, 1) != nullptr);
    tree.set_theme(prism::ui::modern_dark_theme());
    const auto snap = tree.build_snapshot(300, 100, 2);
    REQUIRE(snap != nullptr);
    float h = 0.f;
    for (const auto& [id, rect] : snap->geometry)
        if (rect.extent.w.raw() > 100.f && rect.extent.w.raw() < 250.f) h = rect.extent.h.raw();
    CHECK(h == doctest::Approx(30.f));
}

// The modern look's shape values: rounded boxes (corner_radius), pill controls, spacing between a
// stack's children, and two gradient fills. The classic themes keep every one of them off, so
// they draw exactly as before.
TEST_CASE("a gradient of one colour draws solid") {
    const auto teal = prism::Color::rgba(44, 160, 178);
    prism::ui::Gradient flat{teal, teal};
    CHECK(flat.solid());
    CHECK(flat.axis == prism::ui::Gradient::Axis::horizontal);
    CHECK_FALSE(prism::ui::Gradient{teal, prism::Color::rgba(59, 130, 246)}.solid());
}

TEST_CASE("the classic themes keep square boxes, no pills and solid fills") {
    for (const auto& t : {prism::ui::classic_dark_theme(), prism::ui::classic_light_theme()}) {
        CHECK(t.corner_radius == 0.f);
        CHECK(t.page_margin == 0.f);
        CHECK(t.idle_boxes);
        CHECK(t.spacing == 0.f);
        CHECK(t.primary_fill.solid());
        CHECK(t.primary_fill.from == t.primary);
        CHECK(t.primary_fill.to == t.primary);
        CHECK(t.accent_fill.from == t.accent);
        CHECK(t.accent_fill.to == t.accent);
    }
    CHECK(prism::ui::classic_dark_theme().surface == prism::Color::rgba(45, 45, 55));
}

TEST_CASE("the modern themes are pills, with spacing and two gradients") {
    for (const auto& t : {prism::ui::modern_dark_theme(), prism::ui::modern_light_theme()}) {
        CHECK(t.corner_radius == 8.f);
        CHECK(t.page_margin > 0.f);
        CHECK_FALSE(t.idle_boxes);
        CHECK(t.spacing == 10.f);
        CHECK_FALSE(t.primary_fill.solid());
        CHECK_FALSE(t.accent_fill.solid());
        // Primary runs teal to blue: the first end green over red, the last blue over green.
        CHECK(t.primary_fill.from.g > t.primary_fill.from.r);
        CHECK(t.primary_fill.from.b > t.primary_fill.from.g);
        CHECK(t.primary_fill.to.b > t.primary_fill.to.g);
        CHECK(t.accent_fill.from.b > t.accent_fill.from.g);
        CHECK(t.accent_fill.to.b > t.accent_fill.to.g);
        // Accent runs lavender to violet: the first end is the lighter of the two.
        CHECK(luminance(t.accent_fill.from) > luminance(t.accent_fill.to));
    }
}

// A widget whose measured size depends on the theme (here its text measurer) must be measured
// again after a switch made once a first frame is cached, as if the theme had been there at the start.
TEST_CASE("a measurer set after a first frame re-measures the cached layout") {
    struct TenPerChar final : prism::TextMeasurer {
        float width(std::string_view s, float, prism::FontStyle) const override { return 10.f * float(s.size()); }
    } fonts;
    OneCheckbox model;
    prism::WidgetTree tree{model};
    REQUIRE(tree.build_snapshot(300, 100, 1) != nullptr);
    tree.set_text_measurer(&fonts);
    const auto switched = tree.build_snapshot(300, 100, 2);

    OneCheckbox fresh_model;
    prism::WidgetTree fresh{fresh_model};
    fresh.set_text_measurer(&fonts);
    const auto fresh_snap = fresh.build_snapshot(300, 100, 1);
    REQUIRE(switched != nullptr);
    REQUIRE(fresh_snap != nullptr);
    REQUIRE(switched->geometry.size() == fresh_snap->geometry.size());
    for (std::size_t i = 0; i < fresh_snap->geometry.size(); ++i)
        CHECK(switched->geometry[i].second.extent.w.raw()
              == doctest::Approx(fresh_snap->geometry[i].second.extent.w.raw()));
}

// The fields a look is made of: the ones a screenshot would show first.
void same_look(const prism::Theme& a, const prism::Theme& b) {
    CHECK(a.canvas_bg == b.canvas_bg);
    CHECK(a.surface == b.surface);
    CHECK(a.primary == b.primary);
    CHECK(a.corner_radius == b.corner_radius);
    CHECK(a.page_margin == b.page_margin);
    CHECK(a.idle_boxes == b.idle_boxes);
    CHECK(a.spacing == b.spacing);
    CHECK(a.primary_fill == b.primary_fill);
    CHECK(a.accent_fill == b.accent_fill);
}

TEST_CASE("the default theme is the modern dark one") {
    same_look(prism::default_theme(), prism::modern_dark_theme());
    same_look(prism::dark_theme(), prism::modern_dark_theme());
    same_look(prism::light_theme(), prism::modern_light_theme());
}

struct ThemeSwitchModel {
    prism::Field<prism::ui::Button> apply{{.text = "Apply", .primary = true}};
    prism::Field<prism::ui::Checkbox> sync{{.checked = true, .label = "Sync"}};
    prism::Field<prism::ui::Slider<>> level{{.value = 0.5, .min = 0.0, .max = 1.0}};

    void view(prism::WidgetTree::ViewBuilder& vb) { vb.vstack(apply, sync, level); }
};

std::size_t gradient_count(const prism::SceneSnapshot& snap) {
    std::size_t count = 0;
    for (const auto& list : snap.draw_lists)
        for (const auto& cmd : list->commands)
            if (std::holds_alternative<prism::GradientRect>(cmd)) ++count;
    return count;
}

// A snapshot of the theme as it stands: the first pass measures, the second draws at that size.
std::unique_ptr<prism::SceneSnapshot> settled(prism::WidgetTree& tree, std::uint64_t version) {
    static_cast<void>(tree.build_snapshot(320, 400, version));
    tree.clear_dirty();
    return tree.build_snapshot(320, 400, version + 1);
}

float gap_between(const prism::SceneSnapshot& snap, prism::WidgetId above, prism::WidgetId below) {
    const auto top = prism::find_widget_rect(snap, above);
    const auto bottom = prism::find_widget_rect(snap, below);
    if (!top || !bottom) return -1.f;
    return bottom->origin.y.raw() - (top->origin.y.raw() + top->extent.h.raw());
}

TEST_CASE("switching classic, modern and back relayouts and redraws every widget") {
    ThemeSwitchModel model;
    prism::WidgetTree tree{model};
    tree.set_theme(prism::classic_dark_theme());
    const auto classic = settled(tree, 1);
    REQUIRE(classic != nullptr);
    REQUIRE(tree.leaf_ids().size() == 3);
    const auto leaves = tree.leaf_ids();
    CHECK(gradient_count(*classic) == 0);
    CHECK(gap_between(*classic, leaves[0], leaves[1]) == 0.f);

    tree.set_theme(prism::modern_dark_theme());
    const auto modern = settled(tree, 10);
    REQUIRE(modern != nullptr);
    CHECK(gradient_count(*modern) >= 2);   // the primary button, the checked box
    CHECK(gap_between(*modern, leaves[0], leaves[1]) == doctest::Approx(10.f));

    tree.set_theme(prism::classic_dark_theme());
    const auto back = settled(tree, 20);
    REQUIRE(back != nullptr);
    CHECK(gradient_count(*back) == 0);
    CHECK(gap_between(*back, leaves[0], leaves[1]) == 0.f);
}

TEST_CASE("every terminal colour is readable on the text background, in every theme") {
    for (const auto& t : {prism::classic_dark_theme(), prism::classic_light_theme(),
                          prism::modern_dark_theme(), prism::modern_light_theme()})
        for (const auto& c : t.terminal) CHECK(contrast(c, t.surface) >= 3.0);
}

TEST_CASE("compact spacing tightens a look's margins and leaves one without any alone") {
    const auto tight = prism::ui::compact_spacing(prism::ui::modern_dark_theme());
    CHECK(tight.spacing < prism::ui::modern_dark_theme().spacing);
    CHECK(tight.page_margin < prism::ui::modern_dark_theme().page_margin);
    CHECK(tight.text == prism::ui::modern_dark_theme().text);
    CHECK(prism::ui::compact_spacing(prism::ui::classic_dark_theme()).spacing == 0.f);
    CHECK(tight.field_h == tight.button_h);   // a field and a button side by side end level
    CHECK(tight.button_h < prism::ui::modern_dark_theme().button_h);
}
