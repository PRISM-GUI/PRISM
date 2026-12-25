#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/render/gif_frames.hpp>
#include <prism/render/moving_picture.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

using prism::render::GifFrames;
using prism::render::MovingPicture;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;

std::vector<std::byte> as_file(const Bytes& bytes) {
    const auto view = std::as_bytes(std::span{bytes});
    return {view.begin(), view.end()};
}

void add(Bytes& to, std::initializer_list<int> bytes) {
    for (const int b : bytes) to.push_back(static_cast<std::uint8_t>(b));
}

struct Part {
    int x, y, w, h;
    Bytes colors;   // indexes, below 128
    int after = 1, hundredths = 5, transparent = -1;
};

// Uncompressed: with colors of 7 bits a code is a byte, as long as the table is cleared often enough.
void add_frame(Bytes& gif, const Part& p) {
    add(gif, {0x21, 0xF9, 4, p.after << 2 | (p.transparent >= 0), p.hundredths & 255, p.hundredths >> 8, p.transparent & 255, 0});
    add(gif, {0x2C, p.x, 0, p.y, 0, p.w, 0, p.h, 0, 0, 7});
    for (std::size_t at = 0; at < p.colors.size(); at += 100) {
        const auto count = std::min<std::size_t>(100, p.colors.size() - at);
        add(gif, {static_cast<int>(count) + 1, 128});
        gif.insert(gif.end(), p.colors.begin() + static_cast<std::ptrdiff_t>(at), p.colors.begin() + static_cast<std::ptrdiff_t>(at + count));
    }
    add(gif, {1, 129, 0});
}

// Color n is (n, 2n, 1).
Bytes gif_of(int w, int h, std::initializer_list<Part> parts, int again = -1) {
    Bytes gif{'G', 'I', 'F', '8', '9', 'a'};
    add(gif, {w, 0, h, 0, 0x86, 0, 0});
    for (int n = 0; n < 128; ++n) add(gif, {n, 2 * n, 1});
    if (again >= 0) {
        add(gif, {0x21, 0xFF, 11});
        for (const char c : std::string{"NETSCAPE2.0"}) gif.push_back(static_cast<std::uint8_t>(c));
        add(gif, {3, 1, again, 0, 0});
    }
    for (const auto& p : parts) add_frame(gif, p);
    gif.push_back(0x3B);
    return gif;
}

// The canvas as color numbers, "." where nothing is drawn.
std::string seen(const GifFrames& gif) {
    std::string out;
    for (std::size_t at = 0; at < gif.canvas().size(); at += 4)
        out += gif.canvas()[at + 3] == 0 ? "." : std::to_string(gif.canvas()[at]);
    return out;
}

GifFrames opened(const Bytes& bytes) {
    auto gif = GifFrames::open(as_file(bytes));
    REQUIRE(gif.has_value());
    return std::move(*gif);
}

// 24 x 17, four colors, compressed and interlaced, as Pillow writes it: the pixel at x, y has the color x * y / 7 % 4.
const Bytes sample{
    0x47, 0x49, 0x46, 0x38, 0x37, 0x61, 0x18, 0x00, 0x11, 0x00, 0x81, 0x00, 0x00, 0x0a, 0x14, 0x1e, 0x28, 0x32, 0x3c, 0x46, 0x50, 0x5a, 0x64, 0x6e,
    0x78, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x18, 0x00, 0x11, 0x00, 0x40, 0x08, 0x9c, 0x00, 0x01, 0x08, 0x1c, 0x48, 0xb0, 0xa0, 0x41, 0x82, 0x01, 0x04,
    0x0c, 0x00, 0x90, 0x90, 0xa1, 0x42, 0x87, 0x0e, 0x17, 0x36, 0x6c, 0x28, 0x00, 0x80, 0x80, 0x00, 0x03, 0x02, 0x58, 0xb4, 0x88, 0x51, 0x63, 0xc5,
    0x8b, 0x19, 0x37, 0x0a, 0x0c, 0x90, 0xf0, 0x21, 0xc3, 0x92, 0x0b, 0x4f, 0x0a, 0x30, 0xa9, 0xb1, 0xe3, 0x47, 0x86, 0x19, 0x5f, 0xba, 0xdc, 0x88,
    0x11, 0x21, 0xc9, 0x95, 0x2b, 0x07, 0xe8, 0xb4, 0x59, 0xb2, 0x62, 0x44, 0x87, 0x0f, 0x13, 0xa6, 0x14, 0x0a, 0x54, 0x62, 0xc5, 0x9a, 0x0f, 0x15,
    0x4e, 0x3c, 0xba, 0xd0, 0xe4, 0xcb, 0xa7, 0x1b, 0xa1, 0x42, 0x35, 0x48, 0xb2, 0xea, 0x4d, 0x9c, 0x38, 0x75, 0xa6, 0x54, 0xa9, 0x70, 0x27, 0xd7,
    0xae, 0x23, 0x49, 0x8e, 0xcc, 0xa9, 0x72, 0x27, 0xca, 0xb1, 0x5e, 0x89, 0xaa, 0x0d, 0xca, 0xd6, 0xa8, 0x5b, 0xa1, 0x44, 0x93, 0x4a, 0x9c, 0xcb,
    0x10, 0xa6, 0xc5, 0x8c, 0x4d, 0x63, 0xde, 0x9d, 0xa8, 0x17, 0x66, 0x47, 0xbd, 0x4f, 0xf1, 0xfe, 0x8d, 0x4a, 0x58, 0x30, 0x5e, 0xa9, 0x1d, 0x03,
    0x02, 0x00, 0x3b,
};

} // namespace

TEST_CASE("a compressed, interlaced GIF is read as it was drawn") {
    auto gif = opened(sample);
    REQUIRE(gif.width() == 24);
    REQUIRE(gif.height() == 17);
    CHECK(gif.count() == 1);
    CHECK(gif.plays() == 1);
    const auto shown = gif.next();
    CHECK(shown.first_row == 0);
    CHECK(shown.last_row == 17);
    int wrong = 0;
    for (int y = 0; y < 17; ++y)
        for (int x = 0; x < 24; ++x) {
            const auto at = static_cast<std::size_t>(y * 24 + x) * 4;
            wrong += gif.canvas()[at] != 10 + 30 * (x * y / 7 % 4) || gif.canvas()[at + 3] != 255;
        }
    CHECK(wrong == 0);
}

TEST_CASE("each frame is drawn over the one before, which stays, is cleared or is taken back") {
    auto gif = opened(gif_of(3, 2, {
        {0, 0, 3, 2, {1, 1, 1, 1, 1, 1}},
        {1, 0, 2, 1, {2, 2}, 3},
        {0, 1, 1, 1, {3}, 2},
        {2, 1, 1, 1, {4}},
    }));
    REQUIRE(gif.count() == 4);
    CHECK(seen(gif) == "......");
    gif.next();
    CHECK(seen(gif) == "111111");
    auto shown = gif.next();
    CHECK(seen(gif) == "122111");
    CHECK(shown.first_row == 0);
    CHECK(shown.last_row == 1);
    shown = gif.next();   // the row given back, and its own
    CHECK(seen(gif) == "111311");
    CHECK(shown.first_row == 0);
    CHECK(shown.last_row == 2);
    shown = gif.next();
    CHECK(seen(gif) == "111.14");
    CHECK(shown.first_row == 1);
    gif.next();
    CHECK(seen(gif) == "111111");   // the first again, on an empty canvas
}

TEST_CASE("a transparent color, and what lies outside the canvas, is not drawn") {
    auto gif = opened(gif_of(2, 2, {{0, 0, 2, 2, {1, 1, 1, 1}}, {1, 0, 2, 3, {9, 2, 3, 2, 2, 2}, 1, 5, 9}}));
    gif.next();
    gif.next();
    CHECK(seen(gif) == "1113");
}

TEST_CASE("how long a frame stays, and how often they all play") {
    auto gif = opened(gif_of(1, 1, {{0, 0, 1, 1, {1}, 1, 25}, {0, 0, 1, 1, {1}, 1, 0}, {0, 0, 1, 1, {1}, 1, 2}}));
    CHECK(gif.next().lasts == 250ms);
    CHECK(gif.next().lasts == 100ms);   // "no pause", as browsers show it
    CHECK(gif.next().lasts == 20ms);
    CHECK(gif.plays() == 1);
    CHECK(opened(gif_of(1, 1, {{0, 0, 1, 1, {1}}}, 0)).plays() == std::nullopt);
    CHECK(opened(gif_of(1, 1, {{0, 0, 1, 1, {1}}}, 2)).plays() == 3);
}

TEST_CASE("a file cut anywhere gives the frames it has, or an error, and reads nothing past its end") {
    const auto whole = gif_of(3, 2, {{0, 0, 3, 2, {1, 1, 1, 1, 1, 1}}, {1, 0, 2, 1, {2, 2}, 3}});
    for (const auto& file : {whole, sample})
        for (std::size_t size = 0; size < file.size(); ++size) {
            auto gif = GifFrames::open(as_file({file.begin(), file.begin() + static_cast<std::ptrdiff_t>(size)}));
            if (!gif) continue;
            for (std::size_t n = 0; n <= gif->count(); ++n) gif->next();
        }
    CHECK(GifFrames::open(as_file({'P', 'N', 'G'})).error() == "it is no GIF");
    CHECK(GifFrames::open(as_file(gif_of(3, 2, {}))).error() == "the GIF has no picture");
}

TEST_CASE("a size that would take gigabytes is refused before any pixel") {
    auto huge = gif_of(1, 1, {{0, 0, 1, 1, {1}}});
    huge[7] = huge[9] = 0xFF;
    CHECK(GifFrames::open(as_file(huge)).error() == "the GIF has too many pixels");
}

TEST_CASE("a moving picture shows each frame at its time, and stops when it was played enough") {
    using namespace std::chrono_literals;
    MovingPicture moving{opened(gif_of(1, 1, {{0, 0, 1, 1, {1}, 1, 5}, {0, 0, 1, 1, {2}, 1, 10}}, 1))};   // twice
    const MovingPicture::time_point start{100s};
    const auto color = [&](std::chrono::milliseconds after) { return static_cast<int>(moving.at(start + after)->pixels()[0]); };
    CHECK_FALSE(moving.next().has_value());
    CHECK(color(0ms) == 1);
    CHECK(moving.next() == start + 50ms);
    CHECK(color(49ms) == 1);
    CHECK(color(50ms) == 2);
    CHECK(color(160ms) == 1);
    CHECK(color(230ms) == 2);
    CHECK_FALSE(moving.next().has_value());
    CHECK(color(10s) == 2);
}

TEST_CASE("a moving picture out of sight for long goes on from where it was, and a picture still held is not drawn over") {
    using namespace std::chrono_literals;
    MovingPicture moving{opened(gif_of(1, 1, {{0, 0, 1, 1, {1}}, {0, 0, 1, 1, {2}}, {0, 0, 1, 1, {3}}}, 0))};
    const MovingPicture::time_point start{100s};
    const auto first = moving.at(start);
    CHECK(moving.at(start + 1h)->pixels()[0] == 2);
    CHECK(moving.next() == start + 1h + 50ms);
    CHECK(moving.at(start + 1h + 50ms)->pixels()[0] == 3);
    CHECK(first->pixels()[0] == 1);
}
