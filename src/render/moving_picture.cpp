#include <prism/render/moving_picture.hpp>

#include <algorithm>

namespace prism::render {

namespace {
constexpr std::chrono::milliseconds out_of_sight{1000};

std::chrono::milliseconds lasts(std::chrono::milliseconds shown) { return shown; }
std::chrono::milliseconds lasts(const GifFrames::Shown& shown) { return shown.lasts; }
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
    return std::visit([&](const auto& frames) {
        return frames.count() > 1 && (!frames.plays() || played_ < frames.count() * static_cast<std::size_t>(*frames.plays()));
    }, frames_);
}

void MovingPicture::advance() {
    const auto stays = std::visit([](auto& frames) { return lasts(frames.next()); }, frames_);
    ++played_;
    if (goes_on()) *next_ += std::max(stays, std::chrono::milliseconds{1});
    else next_.reset();
}

void MovingPicture::draw() {
    const auto pixels = std::visit([](const auto& frames) { return frames.canvas(); }, frames_);
    shown_.reset();
    for (const auto& image : kept_)
        if (Image::rewrite(image, 0, image->height(), [&](std::span<std::uint8_t> to) { std::ranges::copy(pixels, to.begin()); })) {
            shown_ = image;
            return;
        }
    shown_ = std::visit([&](const auto& frames) {
        return Image::from_rgba(frames.width(), frames.height(), {pixels.begin(), pixels.end()}).value_or(nullptr);
    }, frames_);
    kept_.push_back(shown_);
}

} // namespace prism::render
