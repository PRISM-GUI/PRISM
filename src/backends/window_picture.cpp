#include "window_picture.hpp"

#include <prism/render/png_encode.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace prism::backends {

std::unique_ptr<WindowPicture> WindowPicture::asked(const char* file) {
    if (!file || !*file) return nullptr;
    return std::make_unique<WindowPicture>(file, clock::now());
}

std::chrono::milliseconds WindowPicture::left(clock::time_point now) const {
    auto end = started_ + longest;
    if (last_frame_) end = std::min(end, *last_frame_ + still);
    return std::max(std::chrono::milliseconds{0}, std::chrono::ceil<std::chrono::milliseconds>(end - now));
}

namespace {
std::vector<std::uint8_t> read_png(SDL_Renderer* renderer) {
    SDL_Surface* read = renderer ? SDL_RenderReadPixels(renderer, nullptr) : nullptr;
    SDL_Surface* pixels = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_DestroySurface(read);
    if (!pixels) return {};
    const auto row_bytes = static_cast<std::size_t>(pixels->w) * 4;
    std::vector<std::uint8_t> rgba;
    rgba.reserve(row_bytes * static_cast<std::size_t>(pixels->h));
    for (int y = 0; y < pixels->h; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(pixels->pixels) + static_cast<std::size_t>(y) * static_cast<std::size_t>(pixels->pitch);
        rgba.insert(rgba.end(), row, row + row_bytes);
    }
    auto png = render::encode_png(pixels->w, pixels->h, rgba);
    SDL_DestroySurface(pixels);
    return png;
}
} // namespace

bool WindowPicture::save(SDL_Renderer* renderer) const {
    const auto png = read_png(renderer);
    if (!png.empty() && SDL_SaveFile(file_.c_str(), png.data(), png.size())) return true;
    std::fprintf(stderr, "prism: no picture of the window in %s: %s\n", file_.c_str(), SDL_GetError());
    return false;
}

} // namespace prism::backends
