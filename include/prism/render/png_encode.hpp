#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// A PNG writer, so an SVG capture can embed images (render/svg_export.hpp). It is stb's
// (src/render/png_encode.cpp): filtered and deflated, so a waterfall capture stays small.
namespace prism::render {

// `rgba`: width x height pixels, 4 bytes each (straight alpha), rows top to bottom. Empty for an
// image with no pixels, more than a GiB of them, or fewer than its size says.
std::vector<std::uint8_t> encode_png(int width, int height, std::span<const std::uint8_t> rgba);

// RFC 4648 base64, for data: URIs.
inline std::string base64(std::span<const std::byte> bytes) {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        std::uint32_t n = std::to_integer<std::uint32_t>(bytes[i]) << 16;
        if (i + 1 < bytes.size()) n |= std::to_integer<std::uint32_t>(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size()) n |= std::to_integer<std::uint32_t>(bytes[i + 2]);
        out += alphabet[(n >> 18) & 63];
        out += alphabet[(n >> 12) & 63];
        out += i + 1 < bytes.size() ? alphabet[(n >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? alphabet[n & 63] : '=';
    }
    return out;
}

} // namespace prism::render
