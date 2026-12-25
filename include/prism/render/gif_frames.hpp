#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace prism::render {

// The frames of a GIF, one after the other on one canvas: what it holds is the file and that canvas,
// however many frames there are. https://www.w3.org/Graphics/GIF/spec-gif89a.txt
class GifFrames {
public:
    // The rows [first_row, last_row) of the canvas that a frame changed, and how long it stays.
    struct Shown {
        std::chrono::milliseconds lasts;
        int first_row, last_row;
    };

    // An error for what is no GIF, or one with no frame or too many pixels.
    static std::expected<GifFrames, std::string> open(std::vector<std::byte> file);

    int width() const { return width_; }
    int height() const { return height_; }
    std::size_t count() const { return frames_.size(); }
    // How many times to play them all; none: for ever.
    std::optional<int> plays() const { return plays_; }

    // Draws the next frame; after the last one, the first. Before the first call the canvas is empty.
    Shown next();
    // rgba8888, row-major.
    std::span<const std::uint8_t> canvas() const { return canvas_; }

private:
    enum class After : std::uint8_t { stays, cleared, taken_back };
    struct Frame {
        int x = 0, y = 0, w = 0, h = 0;
        std::size_t palette = 0;   // where its colors start in the file
        int colors = 0;
        std::size_t data = 0;      // where its compressed pixels start
        int transparent = -1;
        std::chrono::milliseconds lasts{100};
        After after = After::stays;
        bool interlaced = false;
    };
    struct Reading;

    std::string read_header(Reading& r);
    std::string read_frames(Reading& r);
    void read_extension(Reading& r, Frame& coming);
    bool read_frame(Reading& r, Frame frame);
    void leave(const Frame& frame);
    void draw(const Frame& frame);

    std::vector<std::byte> file_;
    std::vector<Frame> frames_;
    std::vector<std::uint8_t> canvas_, before_;   // before_: under a frame that is taken back
    std::size_t next_ = 0, palette_ = 0;
    int width_ = 0, height_ = 0, colors_ = 0;
    std::optional<int> plays_ = 1;
};

} // namespace prism::render
