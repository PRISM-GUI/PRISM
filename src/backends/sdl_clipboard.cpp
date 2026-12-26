#include <prism/backends/sdl_clipboard.hpp>

#include <prism/core/utf8.hpp>
#include <prism/render/png_encode.hpp>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_surface.h>

#include <array>
#include <cstdlib>
#include <memory>
#include <string>

namespace prism::backends {

namespace {

using input::PasteImage;

struct SdlFree { void operator()(void* p) const { SDL_free(p); } };
struct SurfaceFree { void operator()(SDL_Surface* s) const { SDL_DestroySurface(s); } };
using Surface = std::unique_ptr<SDL_Surface, SurfaceFree>;

std::vector<std::uint8_t> clipboard_bytes(const char* mime) {
    if (!SDL_HasClipboardData(mime)) return {};
    std::size_t size = 0;
    const std::unique_ptr<void, SdlFree> data{SDL_GetClipboardData(mime, &size)};
    if (!data) return {};
    const auto* bytes = static_cast<const std::uint8_t*>(data.get());
    return {bytes, bytes + size};
}

std::int64_t int32_at(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) value |= std::uint32_t{bytes[at + i]} << (8 * i);
    return static_cast<std::int32_t>(value);
}

// Read before decoding: a few bytes from another app can claim an image of gigabytes.
bool fits(const std::vector<std::uint8_t>& bmp) {
    constexpr std::int64_t most_pixels = 64 << 20;   // twice an 8K screen
    constexpr std::size_t info_header = 40, width_at = 18, height_at = 22;
    if (bmp.size() < 14 + info_header || int32_at(bmp, 14) < static_cast<std::int64_t>(info_header)) return false;
    const auto width = int32_at(bmp, width_at), height = std::abs(int32_at(bmp, height_at));
    return width > 0 && height > 0 && width <= most_pixels / height;
}

std::vector<std::uint8_t> png_of_bmp(const std::vector<std::uint8_t>& bmp) {
    if (!fits(bmp)) return {};
    const Surface read{SDL_LoadBMP_IO(SDL_IOFromConstMem(bmp.data(), bmp.size()), true)};
    if (!read) return {};
    const Surface rgba{SDL_ConvertSurface(read.get(), SDL_PIXELFORMAT_RGBA32)};
    if (!rgba) return {};
    const auto row = static_cast<std::size_t>(rgba->w) * 4;
    std::vector<std::uint8_t> pixels;
    pixels.reserve(row * static_cast<std::size_t>(rgba->h));
    for (int y = 0; y < rgba->h; ++y) {
        const auto* from = static_cast<const std::uint8_t*>(rgba->pixels) + y * rgba->pitch;
        pixels.insert(pixels.end(), from, from + row);
    }
    return render::encode_png(rgba->w, rgba->h, pixels);
}

std::optional<PasteImage> clipboard_image() {
    // Safe to hand on as they are: every reader of images takes them.
    for (const char* mime : std::array{"image/png", "image/jpeg", "image/webp", "image/gif"})
        if (auto data = clipboard_bytes(mime); !data.empty()) return PasteImage{mime, std::move(data)};
    // The only one SDL offers on Windows.
    if (const auto bmp = clipboard_bytes("image/bmp"); !bmp.empty())
        if (auto png = png_of_bmp(bmp); !png.empty()) return PasteImage{"image/png", std::move(png)};
    return std::nullopt;
}

} // namespace

// Clipboard text comes from other apps: it may hold NULs or invalid UTF-8, so it is sanitized.
std::string read_sdl_clipboard_text() {
    const std::unique_ptr<char, SdlFree> text{SDL_GetClipboardText()};
    return text ? core::utf8::sanitize(text.get()) : std::string{};
}

std::optional<input::InputEvent> read_sdl_clipboard() {
    if (auto text = read_sdl_clipboard_text(); !text.empty()) return input::Paste{std::move(text)};
    if (auto image = clipboard_image()) return std::move(*image);
    return std::nullopt;
}

} // namespace prism::backends
