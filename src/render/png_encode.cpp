#include <prism/render/png_encode.hpp>

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>

#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace prism::render {

namespace {
constexpr std::int64_t max_bytes = 1 << 30;   // an image of 16384 x 16384 is already past it
}

std::vector<std::uint8_t> encode_png(int width, int height, std::span<const std::uint8_t> rgba) {
    // stb counts bytes in an int.
    const auto bytes = std::int64_t{width} * 4 * height;
    if (width <= 0 || height <= 0 || bytes + height > max_bytes || std::cmp_less(rgba.size(), bytes)) return {};
    int size = 0;
    // stb allocates with malloc; a lambda, since the standard library's functions are not addressable.
    const auto release = [](unsigned char* p) { std::free(p); };
    const std::unique_ptr<unsigned char, decltype(release)> png{
        stbi_write_png_to_mem(rgba.data(), width * 4, width, height, 4, &size), release};
    if (!png) return {};
    return {png.get(), png.get() + size};
}

} // namespace prism::render
