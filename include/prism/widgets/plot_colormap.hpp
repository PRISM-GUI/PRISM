#pragma once
#include <prism/core/types.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

// Colour maps and value scales for the grid (spectrogram) graph kind. Pure logic, no window.
namespace prism::plot {

enum class ColorMap { Viridis, Magma, Inferno, Grey, Diverging };

// The colour at t in [0, 1] (clamped; NaN reads as 0), interpolated between the 256 entries of
// the map. Grey runs black to white, Diverging blue to white to red (0.5 is white).
core::Color color_at(ColorMap map, float t);

// What a cell value means before it is coloured. Log shows 10*log10(v) (dB, for power) unless
// the values already are dB (`already_db`); v <= 0 (and -inf, in either mode) reads as db_floor
// rather than -inf, so an empty bin is the bottom of the map, not a hole. +inf and NaN are
// transparent. In Linear, -inf is transparent too: under Mean, a pixel whose cells include -inf
// is transparent (its mean is -inf); under Max the finite value wins. `range` is in the displayed
// unit (dB for Log);
// unset, or with a non-finite end, it follows the data (value_range).
inline constexpr float db_floor = -200.f;

struct ValueScale {
    enum Kind { Linear, Log } kind = Linear;
    bool already_db = false;
    std::optional<std::pair<float, float>> range = std::nullopt;
};

// `v` in the displayed unit. NaN stays NaN.
float scale_value(const ValueScale& scale, float v);

// The range to colour `values` with: `scale.range` when set, else the min and max of the finite
// scaled values, {0, 1} when there are none. Floored dB values are left out, so silence or an
// exact-zero bin does not stretch the range down to -200 dB. What goes in is what the resampler produced for the
// visible pixels, so it is exact for what is on screen.
// simplify: min/max is spoiled by one hot pixel; upgrade to percentiles (say 2% and 98%).
std::pair<float, float> value_range(std::span<const float> values, const ValueScale& scale);

// One packed pixel per value (bytes r, g, b, a in memory order): the scaled value placed in
// `range` and looked up in `map`. NaN and inf are fully transparent; values outside the range
// clamp; a zero-width range gives the middle colour. Does nothing when `rgba` is shorter than
// `values`.
void colorize(std::span<const float> values, const ValueScale& scale, std::pair<float, float> range, ColorMap map,
              std::span<std::uint32_t> rgba);

namespace colormap_tables {
// 256 RGB entries each (src/widgets/plot_colormap_tables.cpp).
std::span<const std::uint8_t, 768> viridis();
std::span<const std::uint8_t, 768> magma();
std::span<const std::uint8_t, 768> inferno();
}  // namespace colormap_tables

}  // namespace prism::plot
