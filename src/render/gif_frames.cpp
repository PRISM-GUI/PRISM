#include <prism/render/gif_frames.hpp>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace prism::render {
namespace {

constexpr long long most_pixels = 50'000'000;
constexpr std::size_t most_frames = 20'000;
constexpr int most_codes = 4096;

// The bits of a frame's compressed pixels, lowest first, across the sub-blocks they are cut in.
class CodeBits {
public:
    CodeBits(std::span<const std::byte> file, std::size_t at) : file_(file), at_(at) {}

    // -1 once there are no more.
    int next(int width) {
        while (held_ < width) {
            const int byte = next_byte();
            if (byte < 0) return -1;
            bits_ |= static_cast<std::uint32_t>(byte) << held_;
            held_ += 8;
        }
        const int code = static_cast<int>(bits_ & ((1u << width) - 1));
        bits_ >>= width;
        held_ -= width;
        return code;
    }

private:
    int next_byte() {
        if (left_ == 0) {
            if (at_ >= file_.size()) return -1;
            left_ = std::to_integer<std::size_t>(file_[at_++]);
            if (left_ == 0) at_ = file_.size();
        }
        if (at_ >= file_.size()) return -1;
        --left_;
        return std::to_integer<int>(file_[at_++]);
    }

    std::span<const std::byte> file_;
    std::size_t at_, left_ = 0;
    std::uint32_t bits_ = 0;
    int held_ = 0;
};

// The row an interlaced frame's `n`th row of pixels belongs to: every 8th, then the 8ths from 4, the 4ths from 2, the rest.
int interlaced_row(int n, int height) {
    constexpr std::array<std::pair<int, int>, 4> passes{{{0, 8}, {4, 8}, {2, 4}, {1, 2}}};
    for (const auto& [first, step] : passes) {
        const int rows = height > first ? (height - first + step - 1) / step : 0;
        if (n < rows) return first + n * step;
        n -= rows;
    }
    return height;
}

// Calls put(color) for each pixel of LZW data, at most `most` times.
template <typename Put>
void each_color(CodeBits bits, int color_bits, long long most, Put&& put) {
    const int clear = 1 << color_bits, end = clear + 1;
    std::array<std::uint16_t, most_codes> before{};
    std::array<std::uint8_t, most_codes> last{}, unrolled{};
    for (int code = 0; code < clear; ++code) last[code] = static_cast<std::uint8_t>(code);
    int codes = end + 1, width = color_bits + 1, previous = -1;
    std::uint8_t first = 0;
    for (long long done = 0; done < most;) {
        const int code = bits.next(width);
        if (code < 0 || code == end) return;
        if (code == clear) {
            codes = end + 1, width = color_bits + 1, previous = -1;
            continue;
        }
        if (code > codes || (code == codes && previous < 0) || (previous < 0 && code > clear)) return;
        std::size_t length = 0;
        int at = code;
        if (code == codes) unrolled[length++] = first, at = previous;   // the sequence being made now
        while (at > clear) unrolled[length++] = last[at], at = before[at];
        first = last[at];
        unrolled[length++] = first;
        while (length > 0 && done < most) put(unrolled[--length]), ++done;
        if (previous >= 0 && codes < most_codes) {
            before[codes] = static_cast<std::uint16_t>(previous);
            last[codes++] = first;
            if (codes == 1 << width && width < 12) ++width;
        }
        previous = code;
    }
}

} // namespace

struct GifFrames::Reading {
    std::span<const std::byte> file;
    std::size_t at = 0;
    bool cut = false;   // it asked for more than there is

    int byte() {
        if (at >= file.size()) return cut = true, 0;
        return std::to_integer<int>(file[at++]);
    }
    int word() {
        const int low = byte();
        return low | byte() << 8;
    }
    void skip(std::size_t bytes) {
        cut = cut || bytes > file.size() - at;
        at = std::min(file.size(), at + bytes);
    }
    std::string_view text(std::size_t bytes) const {
        return {reinterpret_cast<const char*>(file.data()) + at, std::min(bytes, file.size() - at)};
    }
    void skip_blocks() {
        while (const int length = byte()) skip(static_cast<std::size_t>(length));
    }
};

std::expected<GifFrames, std::string> GifFrames::open(std::vector<std::byte> file) {
    GifFrames gif;
    Reading r{.file = file};
    std::string wrong = gif.read_header(r);
    if (wrong.empty()) wrong = gif.read_frames(r);
    if (!wrong.empty()) return std::unexpected(std::move(wrong));
    gif.file_ = std::move(file);
    gif.canvas_.resize(static_cast<std::size_t>(gif.width_) * static_cast<std::size_t>(gif.height_) * 4);
    return gif;
}

std::string GifFrames::read_header(Reading& r) {
    if (r.text(6) != "GIF89a" && r.text(6) != "GIF87a") return "it is no GIF";
    r.skip(6);
    width_ = r.word();
    height_ = r.word();
    const int packed = r.byte();
    r.skip(2);
    if (packed & 0x80) {
        colors_ = 2 << (packed & 7);
        palette_ = r.at;
        r.skip(static_cast<std::size_t>(colors_) * 3);
    }
    if (r.cut || width_ == 0 || height_ == 0) return "the GIF is cut short";
    return static_cast<long long>(width_) * height_ > most_pixels ? "the GIF has too many pixels" : "";
}

std::string GifFrames::read_frames(Reading& r) {
    Frame coming;
    while (!r.cut && frames_.size() < most_frames) {
        const int kind = r.byte();
        if (kind == 0x21) {
            read_extension(r, coming);
        } else if (kind == 0x2C) {
            if (!read_frame(r, std::exchange(coming, Frame{}))) break;
        } else {
            break;
        }
    }
    return frames_.empty() ? "the GIF has no picture" : "";
}

void GifFrames::read_extension(Reading& r, Frame& coming) {
    const int label = r.byte();
    if (label == 0xF9 && r.text(1) == "\x04") {
        r.skip(1);
        const int packed = r.byte(), hundredths = r.word(), transparent = r.byte();
        const int after = packed >> 2 & 7;
        coming.after = after == 2 ? After::cleared : after == 3 ? After::taken_back : After::stays;
        coming.transparent = packed & 1 ? transparent : -1;
        // As browsers do: made for viewers that could not go faster, a file that asks for no pause means 100 ms.
        coming.lasts = std::chrono::milliseconds{hundredths <= 1 ? 100 : hundredths * 10};
    } else if (label == 0xFF && r.text(12) == "\x0BNETSCAPE2.0") {
        r.skip(12);
        if (r.text(2) == std::string_view{"\x03\x01", 2}) {
            r.skip(2);
            const int again = r.word();
            plays_ = again == 0 ? std::nullopt : std::optional{again + 1};
        }
    }
    r.skip_blocks();
}

// False for one that is cut before its pixels, or too large: the frames before it are played.
bool GifFrames::read_frame(Reading& r, Frame frame) {
    frame.x = r.word();
    frame.y = r.word();
    frame.w = r.word();
    frame.h = r.word();
    const int packed = r.byte();
    frame.interlaced = (packed & 0x40) != 0;
    frame.palette = palette_;
    frame.colors = colors_;
    if (packed & 0x80) {
        frame.colors = 2 << (packed & 7);
        frame.palette = r.at;
        r.skip(static_cast<std::size_t>(frame.colors) * 3);
    }
    frame.data = r.at;
    const int color_bits = r.byte();
    if (r.cut || color_bits < 1 || color_bits > 8) return false;
    if (static_cast<long long>(frame.w) * frame.h > most_pixels) return false;
    r.skip_blocks();
    frames_.push_back(frame);
    return true;
}

GifFrames::Shown GifFrames::next() {
    int first = 0, last = height_;
    const Frame& frame = frames_[next_];
    if (next_ == 0) {
        std::ranges::fill(canvas_, std::uint8_t{0});
    } else {
        const Frame& previous = frames_[next_ - 1];
        leave(previous);
        const bool gone = previous.after != After::stays;
        first = std::clamp(gone ? std::min(previous.y, frame.y) : frame.y, 0, height_);
        last = std::clamp(gone ? std::max(previous.y + previous.h, frame.y + frame.h) : frame.y + frame.h, first, height_);
    }
    if (frame.after == After::taken_back) before_ = canvas_;
    draw(frame);
    next_ = (next_ + 1) % frames_.size();
    return {frame.lasts, first, last};
}

void GifFrames::leave(const Frame& frame) {
    if (frame.after == After::taken_back) {
        canvas_.swap(before_);
        return;
    }
    if (frame.after != After::cleared) return;
    const int left = std::min(frame.x, width_), right = std::min(frame.x + frame.w, width_);
    for (int y = frame.y; y < std::min(frame.y + frame.h, height_); ++y) {
        const auto row = canvas_.begin() + (static_cast<std::ptrdiff_t>(y) * width_) * 4;
        std::fill(row + left * 4, row + right * 4, std::uint8_t{0});
    }
}

void GifFrames::draw(const Frame& frame) {
    const std::span<const std::byte> file{file_};
    int column = 0, n = 0, y = frame.y;
    each_color(CodeBits{file, frame.data + 1}, std::to_integer<int>(file[frame.data]), static_cast<long long>(frame.w) * frame.h,
               [&](std::uint8_t color) {
        const int x = frame.x + column;
        if (x < width_ && y < height_ && color != frame.transparent && color < frame.colors) {
            const auto rgb = file.subspan(frame.palette + color * 3u, 3);
            auto* pixel = &canvas_[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)) * 4];
            for (std::size_t i = 0; i < 3; ++i) pixel[i] = std::to_integer<std::uint8_t>(rgb[i]);
            pixel[3] = 255;
        }
        if (++column == frame.w) {
            column = 0;
            ++n;
            y = frame.y + (frame.interlaced ? interlaced_row(n, frame.h) : n);
        }
    });
}

} // namespace prism::render
