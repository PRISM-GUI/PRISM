#include <prism/render/png_encode.hpp>

#include <cstdlib>
#include <memory>

#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace prism::render {

std::vector<std::uint8_t> encode_png(int width, int height, std::span<const std::uint8_t> rgba) {
    int size = 0;
    // stb allocates with malloc; a lambda, since the standard library's functions are not addressable.
    const auto release = [](unsigned char* p) { std::free(p); };
    const std::unique_ptr<unsigned char, decltype(release)> png{
        stbi_write_png_to_mem(rgba.data(), width * 4, width, height, 4, &size), release};
    if (!png) return {};
    return {png.get(), png.get() + size};
}

} // namespace prism::render
