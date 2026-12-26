#pragma once

#include <prism/render/draw_list.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace prism::render {

// A string rasterized in one colour, coverage in alpha, its pictures (emoji) in theirs: RGBA8, rows tightly packed, top
// row first. The colour is white for nearly all, tinted by each draw: text_ink() (render/picture_letters.hpp) says.
struct TextBitmap {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};

// Rasterizes `text` at `px_size` device pixels in the font for `role`, in `color`; nullopt draws nothing.
// The platform layer supplies it (the SDL backend through SDL_ttf), so a renderer has no font
// code and text is drawn with the same fonts the measurer measures with.
using TextRasterizer = std::function<std::optional<TextBitmap>(std::string_view text, float px_size, FontStyle, core::Color color)>;

} // namespace prism::render
