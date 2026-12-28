#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace prism::render {

// What the frames of an animation (GIF, PNG) are drawn on, one after the other.
class FrameCanvas {
public:
    static constexpr long long most_pixels = 50'000'000;
    static constexpr std::size_t most_frames = 20'000;

    // What becomes of a frame before the next one is drawn.
    enum class After : std::uint8_t { stays, cleared, taken_back };
    // A frame's rectangle, which may leave the canvas on the right and below.
    struct Place {
        int x = 0, y = 0, w = 0, h = 0;
        After after = After::stays;
    };
    struct Rows {
        int first = 0, last = 0;   // [first, last)
    };

    void resize(int width, int height);
    int width() const { return width_; }
    int height() const { return height_; }

    // Before `now` is drawn over `previous`, or on an empty canvas without one. Returns the rows the two change.
    Rows make_ready(const Place* previous, const Place& now);

    // The four bytes of a pixel; it must be on the canvas.
    std::span<std::uint8_t, 4> pixel(int x, int y) {
        return std::span{pixels_}.subspan((static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)) * 4).first<4>();
    }
    // rgba8888, row-major, straight alpha.
    std::span<const std::uint8_t> pixels() const { return pixels_; }

private:
    void leave(const Place& place);

    std::vector<std::uint8_t> pixels_, before_;   // before_: under a frame that is taken back
    int width_ = 0, height_ = 0;
};

} // namespace prism::render
