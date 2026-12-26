#include <prism/widgets/plot_powers.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace prism::plot {

namespace {
constexpr double whole_enough = 1e-6;
constexpr double most_with_marks = 8.0;   // powers in sight, with the marks between them

std::string raised(double power) {
    static constexpr std::array<std::string_view, 10> digits{"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
    std::string out = "10";
    for (const char c : fmt::format("{:.0f}", power)) out += c == '-' ? std::string_view{"⁻"} : digits[static_cast<std::size_t>(c - '0')];
    return out;
}

// The 1, 2 ... 9 of each power, in sight.
template <typename Take>
void each_between(double min, double max, Take&& take) {
    for (double power = std::floor(min); power <= max; power += 1.0)
        for (int n = 1; n <= 9; ++n)
            if (const double at = power + std::log10(n); at >= min - whole_enough && at <= max + whole_enough) take(at, n);
}

// Without the labels that would touch the one kept before them: 1, 2, 5 and 10 are not evenly spaced.
PowerTicks without_crowd(PowerTicks ticks, const PlotMapping& map, const TextMeasurer* m) {
    PowerTicks kept{.at = {}, .labels = {}, .between = ticks.between};
    const float line = line_height(m, tick_font_size);
    float last = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < ticks.at.size(); ++i) {
        const float y = map.to_pixel(0.0, ticks.at[i]).y.raw();
        if (last - y < line) continue;
        last = y;
        kept.at.push_back(ticks.at[i]);
        kept.labels.push_back(std::move(ticks.labels[i]));
    }
    return kept;
}
} // namespace

std::string power_text(double logarithm) {
    if (!std::isfinite(logarithm)) return fmt::format("{}", logarithm);
    const double power = std::floor(logarithm + whole_enough);
    if (std::abs(logarithm - power) < whole_enough) return raised(power);
    if (power >= -2.0 && power < 4.0) return fmt::format("{:.4g}", std::pow(10.0, logarithm));
    return fmt::format("{:.3g}×{}", std::pow(10.0, logarithm - power), raised(power));
}

PowerTicks power_ticks(double min, double max, int most) {
    PowerTicks out;
    if (!std::isfinite(max - min) || !(max > min)) return out;
    const double first = std::ceil(min - whole_enough), last = std::floor(max + whole_enough);
    if (last - first >= 1.0) {
        const double step = std::max(1.0, std::ceil((last - first) / std::max(most, 1)));
        for (double power = std::ceil(first / step) * step; power <= last; power += step) out.at.push_back(power + 0.0);
        if (max - min <= most_with_marks) each_between(min, max, [&](double at, int n) { if (n > 1) out.between.push_back(at); });
    } else {
        each_between(min, max, [&](double at, int n) { (n == 1 || n == 2 || n == 5 ? out.at : out.between).push_back(at); });
        if (out.at.size() < 2) out = {.at = nice_ticks(min, max, most), .labels = {}, .between = {}};
    }
    for (const double at : out.at) out.labels.push_back(power_text(at));
    return out;
}

Width widest_power_label(const AxisRange& range, const TextMeasurer* m) {
    float widest = 0.f;
    for (const std::string& label : power_ticks(range.min, range.max, most_y_ticks).labels) widest = std::max(widest, text_width(m, label, tick_font_size));
    return Width{widest};
}

void set_power_ticks_y(TickArrays& ticks, const PlotMapping& map, const TextMeasurer* m) {
    PowerTicks powers = without_crowd(power_ticks(map.y_range.min, map.y_range.max, most_y_ticks), map, m);
    ticks.y = powers.at;
    ticks.y_labels = std::move(powers.labels);
    ticks.y_between = powers.between;
}

void set_power_ticks_x(TickArrays& ticks, const PlotMapping& map, const TextMeasurer* m) {
    PowerTicks powers;
    for (int most = 8; most >= 1; --most) {
        powers = power_ticks(map.x_range.min, map.x_range.max, most);
        float widest = 0.f;
        for (const std::string& label : powers.labels) widest = std::max(widest, text_width(m, label, tick_font_size));
        if (static_cast<float>(powers.at.size()) * (widest + 2.f * tick_font_size) <= map.plot_area.extent.w.raw()) break;
    }
    ticks.x = powers.at;
    ticks.x_labels = std::move(powers.labels);
    ticks.x_between = powers.between;
}

} // namespace prism::plot
