#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/render/image_decoder.hpp>
#include <prism/render/moving_picture.hpp>
#include <prism/render/png_encode.hpp>
#include <prism/render/png_frames.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace prism::render;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;
constexpr Color none{0, 0, 0, 0}, red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};

std::vector<std::byte> as_file(const Bytes& bytes) {
    const auto view = std::as_bytes(std::span{bytes});
    return {view.begin(), view.end()};
}

void add(Bytes& to, std::uint32_t number, int bytes = 4) {
    for (int shift = 8 * (bytes - 1); shift >= 0; shift -= 8) to.push_back(static_cast<std::uint8_t>(number >> shift));
}

// Checksums are not read back: zero.
void add_chunk(Bytes& to, std::string_view name, const Bytes& data) {
    add(to, static_cast<std::uint32_t>(data.size()));
    to.insert(to.end(), name.begin(), name.end());
    to.insert(to.end(), data.begin(), data.end());
    add(to, 0);
}

struct Part {
    int x, y, w, h;
    std::vector<Color> pixels;   // one: all of them
    int after = 0, over = 0, parts = 5, of = 100;
};

Bytes png_of(int w, int h, const std::vector<Color>& pixels) {
    Bytes rgba;
    for (std::size_t n = 0; n < static_cast<std::size_t>(w * h); ++n) {
        const Color c = pixels[pixels.size() == 1 ? 0 : n];
        rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
    }
    return encode_png(w, h, rgba);
}

// The compressed pixels of a file encode_png made: a signature, IHDR, one IDAT and IEND.
Bytes pixels_of(const Bytes& png) { return {png.begin() + 8 + 25 + 8, png.end() - 12 - 4}; }

Bytes animation(int w, int h, const std::vector<Part>& frames, std::uint32_t plays = 0, bool apart = false) {
    const Bytes first = png_of(w, h, {blue});
    Bytes png(first.begin(), first.begin() + 8 + 25);
    Bytes control;
    add(control, static_cast<std::uint32_t>(frames.size()));
    add(control, plays);
    add_chunk(png, "acTL", control);
    if (apart) add_chunk(png, "IDAT", pixels_of(first));
    std::uint32_t order = 0;
    for (std::size_t n = 0; n < frames.size(); ++n) {
        const Part& p = frames[n];
        Bytes about;
        for (const auto number : {order++, std::uint32_t(p.w), std::uint32_t(p.h), std::uint32_t(p.x), std::uint32_t(p.y)}) add(about, number);
        add(about, static_cast<std::uint32_t>(p.parts), 2);
        add(about, static_cast<std::uint32_t>(p.of), 2);
        add(about, static_cast<std::uint32_t>(p.after), 1);
        add(about, static_cast<std::uint32_t>(p.over), 1);
        add_chunk(png, "fcTL", about);
        const Bytes data = pixels_of(png_of(p.w, p.h, p.pixels));
        if (n == 0 && !apart) {
            add_chunk(png, "IDAT", data);
            continue;
        }
        const auto half = data.begin() + static_cast<std::ptrdiff_t>(data.size() / 2);   // the pixels may be cut anywhere
        for (const Bytes& piece : {Bytes(data.begin(), half), Bytes(half, data.end())}) {
            Bytes numbered;
            add(numbered, order++);
            numbered.insert(numbered.end(), piece.begin(), piece.end());
            add_chunk(png, "fdAT", numbered);
        }
    }
    add_chunk(png, "IEND", {});
    return png;
}

std::expected<PngFrames, std::string> read(std::vector<std::byte> file) {
    return PngFrames::open(std::move(file), [](std::span<const std::byte> png) { return decode_image(png).value_or(nullptr); });
}

PngFrames opened(const Bytes& png) {
    auto frames = read(as_file(png));
    REQUIRE_MESSAGE(frames.has_value(), (frames ? std::string{} : frames.error()));
    return std::move(*frames);
}

std::vector<Color> shown(const PngFrames& png) {
    std::vector<Color> colors;
    for (auto left = png.canvas(); !left.empty(); left = left.subspan(4)) colors.push_back({left[0], left[1], left[2], left[3]});
    return colors;
}
std::vector<Color> after_next(PngFrames& png) {
    png.next();
    return shown(png);
}

} // namespace

TEST_CASE("each picture of an animated PNG is drawn over the one before, which stays, is cleared or is taken back") {
    PngFrames png = opened(animation(3, 1, {{0, 0, 3, 1, {red}}, {1, 0, 1, 1, {green}, 1}, {0, 0, 1, 1, {blue}, 2}, {2, 0, 1, 1, {blue}}}));
    CHECK(png.count() == 4);
    CHECK(after_next(png) == std::vector{red, red, red});
    CHECK(after_next(png) == std::vector{red, green, red});
    CHECK(after_next(png) == std::vector{blue, none, red});
    CHECK(after_next(png) == std::vector{red, none, blue});
    CHECK(after_next(png) == std::vector{red, red, red});   // and again
}

TEST_CASE("a frame is blended with what is below, or put in its place") {
    const Color half{0, 0, 255, 128};
    PngFrames png = opened(animation(2, 1, {{0, 0, 1, 1, {red}}, {0, 0, 2, 1, {half}, 0, 1}, {0, 0, 2, 1, {none}, 0, 1}, {0, 0, 2, 1, {half}}}));
    png.next();
    CHECK(after_next(png) == std::vector{Color{127, 0, 128, 255}, half});
    CHECK(after_next(png) == std::vector{Color{127, 0, 128, 255}, half});
    CHECK(after_next(png) == std::vector{half, half});
}

TEST_CASE("the picture shown by what plays no animation is not a frame when it has no control of its own") {
    PngFrames png = opened(animation(1, 1, {{0, 0, 1, 1, {red}}, {0, 0, 1, 1, {green}}}, 3, true));
    CHECK(png.count() == 2);
    CHECK(png.plays() == 3);
    CHECK(after_next(png) == std::vector{red});
}

TEST_CASE("how long a frame of a PNG stays") {
    PngFrames png = opened(animation(1, 1, {{0, 0, 1, 1, {red}, 0, 0, 1, 4}, {0, 0, 1, 1, {red}, 0, 0, 7, 0}, {0, 0, 1, 1, {red}, 0, 0, 0, 100}}));
    CHECK(png.next() == 250ms);
    CHECK(png.next() == 70ms);    // hundredths, when it does not say
    CHECK(png.next() == 100ms);   // no pause: as browsers do
    CHECK_FALSE(png.plays().has_value());
}

TEST_CASE("what a decoder gets for a frame is a PNG with the right checksums") {
    static std::vector<std::byte> seen;
    auto frames = PngFrames::open(as_file(animation(2, 2, {{0, 0, 2, 2, {red, green, blue, none}}, {0, 0, 1, 1, {red}}})),
                                  [](std::span<const std::byte> png) {
        seen.assign(png.begin(), png.end());
        return std::shared_ptr<const Image>{};
    });
    REQUIRE(frames.has_value());
    CHECK(frames->next() == 50ms);
    CHECK(shown(*frames) == std::vector{none, none, none, none});
    CHECK(seen == as_file(png_of(2, 2, {red, green, blue, none})));
}

TEST_CASE("a PNG cut anywhere, or with a frame off its canvas, gives the frames it has or an error") {
    const Bytes whole = animation(4, 4, {{0, 0, 4, 4, {red}}, {1, 1, 2, 2, {green}, 2, 1}, {0, 0, 4, 4, {blue}}});
    for (std::size_t length = 0; length < whole.size(); ++length)
        if (auto frames = read(as_file({whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length)})))
            for (std::size_t n = 0; n < 2 * frames->count(); ++n) frames->next();
    CHECK(opened(animation(2, 2, {{0, 0, 2, 2, {red}}, {1, 0, 2, 2, {green}}})).count() == 1);
    CHECK_FALSE(read(as_file(png_of(1, 1, {red}))).has_value());
}

TEST_CASE("a size that would take gigabytes is refused before any pixel is") {
    Bytes huge = animation(1, 1, {{0, 0, 1, 1, {red}}, {0, 0, 1, 1, {red}}});
    std::fill_n(huge.begin() + 16, 8, std::uint8_t{0x7F});
    CHECK(read(as_file(huge)).error() == "the PNG has too many pixels");
}

TEST_CASE("an animated PNG plays as a moving picture") {
    const Bytes file = animation(1, 1, {{0, 0, 1, 1, {red}}, {0, 0, 1, 1, {green}}}, 1);
    CHECK(is_animated(as_file(file)));
    auto moving = open_animation(as_file(file));
    REQUIRE(moving.has_value());
    const MovingPicture::time_point start{100s};
    CHECK(moving->at(start)->pixels()[0] == 255);
    CHECK(moving->next() == start + 50ms);
    CHECK(moving->at(start + 50ms)->pixels()[1] == 255);
    CHECK_FALSE(moving->next().has_value());
    CHECK_FALSE(open_animation(as_file({'n', 'o'})).has_value());
}
