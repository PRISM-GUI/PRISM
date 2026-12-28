#pragma once

#include <SDL3/SDL_surface.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace prism::backends {

// An RGBA32 surface's pixels, packed: four bytes a pixel, one row at a time past the pitch.
inline std::vector<std::uint8_t> rgba_rows(SDL_Surface* rgba)
{
    const auto row = static_cast<std::size_t>(rgba->w) * 4;
    const auto stride = static_cast<std::size_t>(rgba->pitch);
    const auto* source = static_cast<const std::uint8_t*>(rgba->pixels);
    std::vector<std::uint8_t> pixels(row * static_cast<std::size_t>(rgba->h));
    for (int y = 0; y < rgba->h; ++y)
        std::memcpy(&pixels[static_cast<std::size_t>(y) * row], source + static_cast<std::size_t>(y) * stride, row);
    return pixels;
}

} // namespace prism::backends
