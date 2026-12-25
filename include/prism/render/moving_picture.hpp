#pragma once
#include <prism/render/draw_list.hpp>
#include <prism/render/gif_frames.hpp>
#include <prism/render/png_frames.hpp>

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace prism::render {

// A GIF or an animated PNG as it plays (open_animation makes one from a file): which picture to show at a time. What draws it asks at(now), and draws again at next(). One
// shown at several places plays the same everywhere. One nobody drew for a while goes on from where it stopped.
class MovingPicture {
public:
    using time_point = std::chrono::steady_clock::time_point;

    using Frames = std::variant<GifFrames, PngFrames>;

    explicit MovingPicture(Frames frames) : frames_(std::move(frames)) {}

    std::shared_ptr<const Image> at(time_point now);
    // When at() gives another picture; none once it was played as often as the file asks, and before the first at().
    std::optional<time_point> next() const { return next_; }

private:
    bool goes_on() const;
    void advance();
    void draw();

    Frames frames_;
    std::shared_ptr<const Image> shown_{};
    std::vector<std::shared_ptr<const Image>> kept_{};   // drawn on again once no frame holds them
    std::optional<time_point> next_{};
    std::size_t played_ = 0;   // frames, over all the rounds
};

} // namespace prism::render
