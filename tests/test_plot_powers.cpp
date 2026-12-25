#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/widgets/plot.hpp>

#include <cmath>
#include <limits>

using namespace prism;
using namespace prism::core;
using namespace prism::plot;
using Labels = std::vector<std::string>;

TEST_CASE("the text of a logarithm is its value") {
    CHECK(power_text(4.0) == "10⁴");
    CHECK(power_text(-12.0) == "10⁻¹²");
    CHECK(power_text(0.0) == "10⁰");
    CHECK(power_text(std::log10(250.0)) == "250");
    CHECK(power_text(std::log10(0.05)) == "0.05");
    CHECK(power_text(std::log10(25000.0)) == "2.5×10⁴");
    CHECK(power_text(std::log10(3e-7)) == "3×10⁻⁷");
    CHECK(power_text(std::nan("")) == "nan");
}

TEST_CASE("one label for each power, and marks between them while they are few") {
    const PowerTicks few = power_ticks(0.8, 4.2, 5);
    CHECK(few.labels == Labels{"10¹", "10²", "10³", "10⁴"});
    CHECK(few.between.size() > 24);
    const PowerTicks many = power_ticks(-20.0, 20.0, 5);
    CHECK(many.at.size() <= 6);
    CHECK(many.labels.size() == many.at.size());
    CHECK(many.between.empty());
}

TEST_CASE("less than two powers: 1, 2 and 5 are named; closer still, round logarithms with their values") {
    CHECK(power_ticks(1.1, 2.2, 5).labels == Labels{"20", "50", "10²"});
    const PowerTicks close = power_ticks(2.301, 2.302, 5);
    CHECK(close.at.size() >= 2);
    CHECK(close.labels.size() == close.at.size());
}

TEST_CASE("a range that is empty or not finite has no ticks") {
    for (const auto& [low, high] : {std::pair{1.0, 1.0}, {2.0, 1.0}, {0.0, std::numeric_limits<double>::infinity()}, {std::nan(""), 1.0}})
        CHECK(power_ticks(low, high, 5).at.empty());
    CHECK(power_ticks(-1e300, 1e300, 5).at.size() <= TickList::capacity);
}

namespace {
bool draws(const render::DrawList& dl, std::string_view text) {
    return std::ranges::any_of(dl.commands, [&](const auto& command) {
        const auto* said = std::get_if<render::TextCmd>(&command);
        return said && said->text == text;
    });
}
} // namespace

TEST_CASE("PlotModel: both axes write the values of the logarithms, and so does the pointer") {
    PlotModel plot;
    plot.x_range.set({0.0, 3.0, false});
    plot.y_range.set({2.0, 5.0, false});
    plot.x_log10 = plot.y_log10 = true;
    ui::Theme theme = ui::classic_dark_theme();
    ui::WidgetNode node;
    node.theme = &theme;
    const Rect bounds{Point{X{0}, Y{0}}, Size{Width{400}, Height{300}}};
    node.canvas_bounds = bounds;
    plot.cursor.set({.data_x = 1.0, .data_y = 4.0, .visible = true});
    render::DrawList dl;
    plot.canvas(dl, bounds, node);
    CHECK(draws(dl, "10⁰"));
    CHECK(draws(dl, "10⁵"));
    CHECK(draws(dl, "(10¹, 10⁴)"));
}
