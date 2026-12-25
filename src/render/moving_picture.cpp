#include <prism/render/moving_picture.hpp>

#include <algorithm>

namespace prism::render {

namespace {
constexpr std::chrono::milliseconds out_of_sight{1000};
}

std::shared_ptr<const Image> MovingPicture::at(time_point now) {
    if (!shown_) next_ = now;
    else if (next_ && *next_ + out_of_sight < now) next_ = now;
    if (!next_ || *next_ > now) return shown_;
    while (next_ && *next_ <= now) advance();
    draw();
    return shown_;
}

bool MovingPicture::goes_on() const {
    if (frames_.count() < 2) return false;
    return !frames_.plays() || played_ < frames_.count() * static_cast<std::size_t>(*frames_.plays());
}

void MovingPicture::advance() {
    const auto frame = frames_.next();
    ++played_;
    if (goes_on()) *next_ += std::max(frame.lasts, std::chrono::milliseconds{1});
    else next_.reset();
}

void MovingPicture::draw() {
    const auto pixels = frames_.canvas();
    shown_.reset();
    for (const auto& image : kept_)
        if (Image::rewrite(image, 0, image->height(), [&](std::span<std::uint8_t> to) { std::ranges::copy(pixels, to.begin()); })) {
            shown_ = image;
            return;
        }
    shown_ = Image::from_rgba(frames_.width(), frames_.height(), {pixels.begin(), pixels.end()}).value_or(nullptr);
    kept_.push_back(shown_);
}

} // namespace prism::render
