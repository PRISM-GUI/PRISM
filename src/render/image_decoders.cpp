#include <prism/render/image_decoder.hpp>

#if defined(PRISM_SDL_BACKENDS)
#include "../backends/sdl_registered.hpp"
#endif

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <shared_mutex>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::render {
namespace {

// The live decoders, in registration order. Function-local statics so a decoder registering from
// another static's constructor cannot run before them. Readers (decodes) take it shared, so the
// process can decode on several threads; changing the list takes it alone.
std::shared_mutex& registry_mutex() {
    static std::shared_mutex mutex;
    return mutex;
}

// SDL_image's decoder is there from the start when the software backend is built: named here, not
// registered from a static object, which a static link would drop (backends/sdl_registered.hpp).
std::vector<ImageDecoder*> initial_decoders() {
#if defined(PRISM_SDL_BACKENDS)
    return {&sdl_image_decoder()};
#else
    return {};
#endif
}

std::vector<ImageDecoder*>& registry() {
    static std::vector<ImageDecoder*> registered = initial_decoders();
    return registered;
}

} // namespace

void register_decoder(ImageDecoder& decoder) {
    const std::unique_lock lock{registry_mutex()};
    if (std::ranges::find(registry(), &decoder) == registry().end()) registry().push_back(&decoder);
}

void unregister_decoder(ImageDecoder& decoder) {
    const std::unique_lock lock{registry_mutex()};
    std::erase(registry(), &decoder);
}

std::vector<ImageDecoder*> decoders() {
    const std::unique_lock lock{registry_mutex()};
    return {registry().rbegin(), registry().rend()};
}

// Decodes take the registry shared and unregistering takes it alone: decodes run side by side, and
// unregistering waits for the ones in flight, so a decoder never dies under a caller. A decoder
// must not call back into the registry (decoders(), register_decoder()): that waits on this same
// lock. One that is not safe to run twice at once serialises itself, as it should.
std::expected<std::shared_ptr<const Image>, std::string>
decode_image(std::span<const std::byte> bytes, const DecodeOptions& options) {
    const std::shared_lock lock{registry_mutex()};
    if (registry().empty()) return std::unexpected(std::string{"no image decoder"});
    std::string failure;
    // Newest first: the platform's own decoder is asked before anything a caller added.
    for (auto it = registry().rbegin(); it != registry().rend(); ++it) {
        std::string error;
        try {
            if (auto image = (*it)->decode(bytes, options, error); image) return image;
        } catch (const std::exception& e) {
            error = e.what();
        } catch (...) {
            error = "the image decoder threw";
        }
        failure = error.empty() ? std::string{"the image decoder failed"} : std::move(error);
    }
    return std::unexpected(std::move(failure));
}

std::expected<std::shared_ptr<const Image>, std::string>
decode_image(std::span<const std::byte> bytes, std::optional<core::Size> svg_size) {
    return decode_image(bytes, DecodeOptions{.fit = svg_size, .format = PixelFormat::rgba8888});
}

std::expected<std::shared_ptr<const Image>, std::string>
load_image(const std::filesystem::path& path, const DecodeOptions& options) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::unexpected("cannot read " + path.string());
    std::vector<char> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return decode_image(std::as_bytes(std::span{data}), options);
}

std::expected<std::shared_ptr<const Image>, std::string>
load_image(const std::filesystem::path& path, std::optional<core::Size> svg_size) {
    return load_image(path, DecodeOptions{.fit = svg_size, .format = PixelFormat::rgba8888});
}

namespace {
using Bytes = std::span<const std::byte>;

// Zero past the end: the bytes may be cut anywhere.
std::size_t byte_at(Bytes b, std::size_t at) { return at < b.size() ? std::to_integer<std::size_t>(b[at]) : 0; }
bool says(Bytes b, std::size_t at, std::string_view word) {
    return at + word.size() <= b.size()
        && std::ranges::equal(b.subspan(at, word.size()), word, {}, {}, [](char c) { return std::byte{static_cast<unsigned char>(c)}; });
}

// A GIF's colours, three bytes each, when the flags say that it has some.
std::size_t gif_colours(std::size_t flags) { return flags & 0x80 ? std::size_t{3} << ((flags & 7) + 1) : 0; }
std::size_t after_gif_parts(Bytes b, std::size_t at) {
    while (const std::size_t part = byte_at(b, at)) at += part + 1;
    return at + 1;
}

// https://www.w3.org/Graphics/GIF/spec-gif89a.txt
bool gif_moves(Bytes b) {
    std::size_t pictures = 0;
    std::size_t at = 13 + gif_colours(byte_at(b, 10));
    while (at < b.size() && pictures < 2) {
        const std::size_t kind = byte_at(b, at);
        if (kind == 0x21) at = after_gif_parts(b, at + 2);
        else if (kind == 0x2c) {
            ++pictures;
            at = after_gif_parts(b, at + 11 + gif_colours(byte_at(b, at + 9)));
        } else break;
    }
    return pictures > 1;
}

// https://www.w3.org/TR/png-3/#acTL-chunk: before the first IDAT
bool png_moves(Bytes b) {
    for (std::size_t at = 8; at + 8 <= b.size();) {
        if (says(b, at + 4, "acTL")) return !says(b, at + 8, std::string_view{"\0\0\0\1", 4});
        if (says(b, at + 4, "IDAT")) return false;
        const std::size_t length = byte_at(b, at) << 24 | byte_at(b, at + 1) << 16 | byte_at(b, at + 2) << 8 | byte_at(b, at + 3);
        if (length > b.size()) return false;
        at += 12 + length;
    }
    return false;
}

// https://developers.google.com/speed/webp/docs/riff_container#extended_file_format
bool webp_moves(Bytes b) { return says(b, 12, "VP8X") && byte_at(b, 20) & 0x02; }
} // namespace

bool is_animated(Bytes bytes) {
    if (says(bytes, 0, "GIF8")) return gif_moves(bytes);
    if (says(bytes, 1, "PNG")) return png_moves(bytes);
    return says(bytes, 0, "RIFF") && says(bytes, 8, "WEBP") && webp_moves(bytes);
}

std::expected<MovingPicture, std::string> open_animation(std::vector<std::byte> file) {
    const auto moving = [](auto frames) { return MovingPicture{std::move(frames)}; };
    if (says(file, 0, "GIF8")) return GifFrames::open(std::move(file)).transform(moving);
    return PngFrames::open(std::move(file), [](Bytes png) { return decode_image(png).value_or(nullptr); }).transform(moving);
}

} // namespace prism::render
