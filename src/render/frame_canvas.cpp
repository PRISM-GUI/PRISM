#include <prism/render/frame_canvas.hpp>

#include <algorithm>

namespace prism::render {

void FrameCanvas::resize(int width, int height) {
    width_ = width;
    height_ = height;
    pixels_.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0);
}

FrameCanvas::Rows FrameCanvas::make_ready(const Place* previous, const Place& now) {
    Rows rows{0, height_};
    if (previous) {
        leave(*previous);
        const bool gone = previous->after != After::stays;
        rows.first = std::clamp(gone ? std::min(previous->y, now.y) : now.y, 0, height_);
        rows.last = std::clamp(gone ? std::max(previous->y + previous->h, now.y + now.h) : now.y + now.h, rows.first, height_);
    } else {
        std::ranges::fill(pixels_, std::uint8_t{0});
    }
    if (now.after == After::taken_back) before_ = pixels_;
    return rows;
}

void FrameCanvas::leave(const Place& place) {
    if (place.after == After::taken_back) {
        pixels_.swap(before_);
        return;
    }
    if (place.after != After::cleared) return;
    const int left = std::min(place.x, width_), right = std::min(place.x + place.w, width_);
    for (int y = place.y; y < std::min(place.y + place.h, height_); ++y) {
        const auto row = pixels_.begin() + (static_cast<std::ptrdiff_t>(y) * width_) * 4;
        std::fill(row + static_cast<std::ptrdiff_t>(left) * 4, row + static_cast<std::ptrdiff_t>(right) * 4, std::uint8_t{0});
    }
}

} // namespace prism::render
