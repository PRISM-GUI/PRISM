#include <prism/widgets/plot_colormap.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>

namespace prism::plot {

namespace {

using core::Color;

std::uint8_t mix(float a, float b, float f) { return std::uint8_t(a + (b - a) * f + 0.5f); }

Color lerp_color(Color a, Color b, float f)
{
    return {mix(a.r, b.r, f), mix(a.g, b.g, f), mix(a.b, b.b, f), 255};
}

Color from_table(std::span<const std::uint8_t, 768> table, float t)
{
    const float pos = t * 255.f;
    const std::size_t i = std::min<std::size_t>(std::size_t(pos), 254);
    const float f = pos - float(i);
    const auto at = [&](std::size_t k) { return Color{table[3 * k], table[3 * k + 1], table[3 * k + 2], 255}; };
    return lerp_color(at(i), at(i + 1), f);
}

Color diverging(float t)
{
    constexpr Color cold{59, 76, 192, 255};
    constexpr Color white{255, 255, 255, 255};
    constexpr Color hot{180, 4, 38, 255};
    return t < 0.5f ? lerp_color(cold, white, t * 2.f) : lerp_color(white, hot, (t - 0.5f) * 2.f);
}

Color grey(float t)
{
    const auto v = std::uint8_t(t * 255.f + 0.5f);
    return {v, v, v, 255};
}

std::uint32_t pack(Color c) { return std::bit_cast<std::uint32_t>(std::array<std::uint8_t, 4>{c.r, c.g, c.b, c.a}); }

float position_in(std::pair<float, float> range, float v)
{
    const auto [lo, hi] = range;
    if (!std::isfinite(hi - lo) || !(hi > lo)) return 0.5f;
    return std::clamp((v - lo) / (hi - lo), 0.f, 1.f);
}

// `v` scaled when it counts for the automatic range: finite, and not on the floor.
std::optional<float> ranged_value(const ValueScale& scale, float v)
{
    const float s = scale_value(scale, v);
    const bool floored = scale.kind == ValueScale::Log && s <= db_floor;
    return std::isfinite(s) && !floored ? std::optional{s} : std::nullopt;
}

std::optional<std::pair<float, float>> extremes(std::span<const float> values, const ValueScale& scale)
{
    float lo = std::numeric_limits<float>::infinity();
    float hi = -lo;
    for (float v : values)
        if (const auto s = ranged_value(scale, v)) {
            lo = std::min(lo, *s);
            hi = std::max(hi, *s);
        }
    return lo <= hi ? std::optional{std::pair{lo, hi}} : std::nullopt;
}

constexpr std::size_t most_samples = 1024;

// The index of sample `i`: all in turn when they are few, else steps of the golden ratio, which
// spread evenly over `n` without following its rows or columns.
std::size_t sample_index(std::size_t i, std::size_t n)
{
    if (n <= most_samples) return i;
    constexpr double golden = 0.6180339887498949;
    const double turns = golden * static_cast<double>(i);
    return std::min(static_cast<std::size_t>((turns - std::floor(turns)) * static_cast<double>(n)), n - 1);
}

// The range of the middle 98 % of the values, {0, 0} when no sample is finite.
std::pair<float, float> bulk_range(std::span<const float> values, const ValueScale& scale)
{
    std::array<float, most_samples> samples;
    std::size_t n = 0;
    for (std::size_t i = 0; i < std::min(values.size(), most_samples); ++i)
        if (const auto s = ranged_value(scale, values[sample_index(i, values.size())])) samples[n++] = *s;
    if (n == 0) return {0.f, 0.f};
    const std::size_t cut = n / 100;
    const auto all = std::span(samples).first(n);
    std::ranges::nth_element(all, all.begin() + std::ptrdiff_t(cut));
    const float lo = all[cut];
    std::ranges::nth_element(all, all.begin() + std::ptrdiff_t(n - 1 - cut));
    return {lo, all[n - 1 - cut]};
}

}  // namespace

core::Color color_at(ColorMap map, float t)
{
    t = std::isnan(t) ? 0.f : std::clamp(t, 0.f, 1.f);
    switch (map) {
    case ColorMap::Viridis: return from_table(colormap_tables::viridis(), t);
    case ColorMap::Magma: return from_table(colormap_tables::magma(), t);
    case ColorMap::Inferno: return from_table(colormap_tables::inferno(), t);
    case ColorMap::Grey: return grey(t);
    case ColorMap::Diverging: return diverging(t);
    }
    return {};
}

std::optional<std::pair<float, float>> ValueScale::fixed_range() const
{
    if (!range) return std::nullopt;
    const auto end = [&](float v) { return kind == Log10 ? scale_value(*this, v) : v; };
    const std::pair<float, float> ends = std::minmax(end(range->first), end(range->second));
    return std::isfinite(ends.first) && std::isfinite(ends.second) ? std::optional{ends} : std::nullopt;
}

float scale_value(const ValueScale& scale, float v)
{
    if (scale.kind == ValueScale::Linear || std::isnan(v)) return v;
    if (scale.kind == ValueScale::Log10) return v > 0.f ? std::log10(v) : std::numeric_limits<float>::quiet_NaN();
    if (scale.already_db) return v == -std::numeric_limits<float>::infinity() ? db_floor : v;
    return v <= 0.f ? db_floor : std::max(db_floor, 10.f * std::log10(v));
}

std::pair<float, float> value_range(std::span<const float> values, const ValueScale& scale)
{
    if (const auto fixed = scale.fixed_range()) return *fixed;
    const auto all = extremes(values, scale);
    if (!all) return {0.f, 1.f};
    if (scale.exact) return *all;
    const auto [lo, hi] = bulk_range(values, scale);
    const float room = 0.5f * (hi - lo);
    if (!(room > 0.f)) return *all;   // one value nearly everywhere: whatever differs is what there is to see
    return {std::max(all->first, lo - room), std::min(all->second, hi + room)};
}

void colorize(std::span<const float> values, const ValueScale& scale, std::pair<float, float> range, ColorMap map,
              std::span<std::uint32_t> rgba)
{
    if (rgba.size() < values.size()) return;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const float s = scale_value(scale, values[i]);
        rgba[i] = std::isfinite(s) ? pack(color_at(map, position_in(range, s))) : 0u;
    }
}

}  // namespace prism::plot
