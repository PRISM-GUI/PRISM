#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/render/frame_canvas.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace prism::render {

// The frames of an animated PNG, like GifFrames. Each is decoded when it is drawn, as a PNG of its own; one that
// cannot be read leaves the canvas as it is. open_animation (image_decoder.hpp) opens one with the registered decoders.
// https://www.w3.org/TR/png-3/#apng-frame-based-animation
class PngFrames {
public:
    // A PNG's pixels in rgba8888; null for what cannot be read.
    using Decode = std::shared_ptr<const Image> (*)(std::span<const std::byte> png);

    // An error for what is no PNG, or one that is not animated or has too many pixels.
    static std::expected<PngFrames, std::string> open(std::vector<std::byte> file, Decode decode);

    int width() const { return canvas_.width(); }
    int height() const { return canvas_.height(); }
    std::size_t count() const { return frames_.size(); }
    // How many times to play them all; none: for ever.
    std::optional<int> plays() const { return plays_; }

    // Draws the next frame and says how long it stays; after the last one, the first.
    std::chrono::milliseconds next();
    std::span<const std::uint8_t> canvas() const { return canvas_.pixels(); }

private:
    struct Part {
        std::size_t at = 0, length = 0;   // in the file
    };
    struct Frame : FrameCanvas::Place {
        std::chrono::milliseconds lasts{100};
        bool over = false;   // blended with what is there, or in its place
        std::vector<Part> data{};
    };

    std::string read(std::span<const std::byte> file);
    bool read_frame(std::span<const std::byte> control);
    std::vector<std::byte> as_png(const Frame& frame) const;
    void draw(const Frame& frame);

    std::vector<std::byte> file_;
    std::vector<Part> shared_;   // whole chunks every frame needs: the palette, the transparent colour
    std::vector<Frame> frames_;
    FrameCanvas canvas_;
    Decode decode_ = nullptr;
    std::size_t next_ = 0;
    std::optional<int> plays_{};
};

} // namespace prism::render
