#include <prism/backends/sdl_clipboard.hpp>

#include <prism/core/utf8.hpp>
#include <prism/render/png_encode.hpp>

#include "sdl_surface.hpp"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_video.h>

#if defined(__APPLE__)
#include "mac_clipboard.h"
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <ranges>
#include <string_view>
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
    return render::encode_png(rgba->w, rgba->h, rgba_rows(rgba.get()));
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

// The files the system's own clipboard holds, where SDL reads no list of them: macOS (public.file-url) and Windows
// (CF_HDROP). Only under that system's own video driver: a test's offscreen one has a clipboard of its own.
std::vector<std::string> native_clipboard_files() {
    std::vector<std::string> out;
    const char* driver = SDL_GetCurrentVideoDriver();
    const std::string_view on = driver ? driver : "";
#if defined(__APPLE__)
    if (on == "cocoa")
        prism_clipboard_file_paths([](const char* path, void* user) { static_cast<std::vector<std::string>*>(user)->emplace_back(path); },
                                   &out);
#elif defined(_WIN32)
    if (on == "windows" && IsClipboardFormatAvailable(CF_HDROP) && OpenClipboard(nullptr)) {
        if (const auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP))) {
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                std::wstring wide(DragQueryFileW(drop, i, nullptr, 0), L'\0');
                DragQueryFileW(drop, i, wide.data(), static_cast<UINT>(wide.size() + 1));
                const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
                std::string path(static_cast<std::size_t>(bytes), '\0');
                WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), path.data(), bytes, nullptr, nullptr);
                out.push_back(std::move(path));
            }
        }
        CloseClipboard();
    }
#else
    (void)on;
#endif
    return out;
}

std::vector<std::string> clipboard_files() {
    if (const auto list = clipboard_bytes("text/uri-list"); !list.empty())
        if (auto paths = paths_of_uri_list({reinterpret_cast<const char*>(list.data()), list.size()}); !paths.empty()) return paths;
    return native_clipboard_files();
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// %20 and the like, as their bytes.
std::string percent_decoded(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const int hi = s[i] == '%' && i + 2 < s.size() ? hex_digit(s[i + 1]) : -1;
        const int lo = hi >= 0 ? hex_digit(s[i + 2]) : -1;
        if (lo < 0) { out += s[i]; continue; }
        out += static_cast<char>(hi * 16 + lo);
        i += 2;
    }
    return out;
}

} // namespace

// /C:/x, as Windows writes C:/x in an address; /a:b is a file of another system.
static bool is_drive(std::string_view path) {
    return path.size() > 2 && std::isalpha(static_cast<unsigned char>(path[1])) && path[2] == ':' && (path.size() == 3 || path[3] == '/');
}

std::vector<std::string> paths_of_uri_list(std::string_view list) {
    std::vector<std::string> out;
    for (auto line : list | std::views::split('\n')) {
        std::string_view uri{line.begin(), line.end()};
        if (uri.ends_with('\r')) uri.remove_suffix(1);
        if (uri.empty() || uri.starts_with('#') || !uri.starts_with("file://")) continue;
        uri.remove_prefix(7);
        if (uri.starts_with("localhost/")) uri.remove_prefix(9);
        if (!uri.starts_with('/')) continue;   // a file on another host
        std::string path = percent_decoded(uri);
        if (is_drive(path)) path.erase(0, 1);
        if (std::ranges::find(path, '\0') == path.end()) out.push_back(std::move(path));
    }
    return out;
}

// Clipboard text comes from other apps: it may hold NULs or invalid UTF-8, so it is sanitized.
std::string read_sdl_clipboard_text() {
    const std::unique_ptr<char, SdlFree> text{SDL_GetClipboardText()};
    return text ? core::utf8::sanitize(text.get()) : std::string{};
}

std::optional<input::InputEvent> read_sdl_clipboard() {
    auto paths = clipboard_files();
    if (auto text = read_sdl_clipboard_text(); !text.empty() || !paths.empty())
        return input::Paste{std::move(text), std::move(paths)};
    if (auto image = clipboard_image()) return std::move(*image);
    return std::nullopt;
}

} // namespace prism::backends
