#include <prism/render/png_frames.hpp>

#include <prism/profile/trace_format.hpp>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace prism::render {
namespace {

using Bytes = std::span<const std::byte>;

constexpr std::string_view signature{"\x89PNG\r\n\x1a\n", 8};
constexpr std::size_t most_frames = 20'000;
constexpr std::size_t header_length = 13, around = 12;   // around a chunk's data: its length, its name and its checksum

Bytes bytes_of(std::string_view text) { return std::as_bytes(std::span{text}); }
std::string_view text_of(Bytes bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

// Big-endian; the caller has checked that they are there.
std::uint32_t number(Bytes from, std::size_t at, std::size_t bytes = 4) {
    std::uint32_t n = 0;
    for (const std::byte b : from.subspan(at, bytes)) n = n << 8 | std::to_integer<std::uint32_t>(b);
    return n;
}
std::array<std::byte, 4> as_bytes(std::uint32_t n) {
    return {std::byte(n >> 24), std::byte(n >> 16 & 255), std::byte(n >> 8 & 255), std::byte(n & 255)};
}

void add(std::vector<std::byte>& to, Bytes bytes) { to.insert(to.end(), bytes.begin(), bytes.end()); }

// A chunk is its length, its name, its data, and a checksum of the last two.
template <typename Fill>
void add_chunk(std::vector<std::byte>& to, std::string_view name, Fill&& fill) {
    const std::size_t start = to.size();
    add(to, as_bytes(0));
    add(to, bytes_of(name));
    fill();
    std::ranges::copy(as_bytes(static_cast<std::uint32_t>(to.size() - start - 8)), to.begin() + static_cast<std::ptrdiff_t>(start));
    const std::uint32_t checksum = profile::crc32(Bytes{to}.subspan(start + 4));
    add(to, as_bytes(checksum));
}

// A straight-alpha pixel over another.
void blend(std::span<std::uint8_t, 4> below, std::span<const std::uint8_t, 4> above) {
    const std::uint32_t top = above[3] * 255u, under = below[3] * (255u - above[3]);
    if (top + under == 0) return;
    for (std::size_t i = 0; i < 3; ++i)
        below[i] = static_cast<std::uint8_t>((above[i] * top + below[i] * under + (top + under) / 2) / (top + under));
    below[3] = static_cast<std::uint8_t>((top + under + 127) / 255);
}

} // namespace

std::expected<PngFrames, std::string> PngFrames::open(std::vector<std::byte> file, Decode decode) {
    PngFrames png;
    if (std::string wrong = png.read(file); !wrong.empty()) return std::unexpected(std::move(wrong));
    png.file_ = std::move(file);
    png.decode_ = decode;
    return png;
}

std::string PngFrames::read(Bytes file) {
    if (!text_of(file).starts_with(signature)) return "it is no PNG";
    int width = 0, height = 0;
    bool animated = false;
    for (std::size_t at = signature.size(); file.size() - at >= around;) {
        const std::size_t length = number(file, at);
        if (length > file.size() - at - around) break;
        const std::string_view name = text_of(file.subspan(at + 4, 4));
        const Bytes data = file.subspan(at + 8, length);
        if (name == "IHDR" && length == header_length && width == 0) {
            const std::uint32_t w = number(data, 0), h = number(data, 4);
            if (w == 0 || h == 0) return "the PNG has no pixel";
            if (std::uint64_t{w} * h > static_cast<std::uint64_t>(FrameCanvas::most_pixels)) return "the PNG has too many pixels";
            width = static_cast<int>(w);
            height = static_cast<int>(h);
            canvas_.resize(width, height);
        } else if (width == 0 || name == "IEND") {
            break;
        } else if (name == "acTL" && length == 8) {
            animated = true;
            const std::uint32_t plays = std::min<std::uint32_t>(number(data, 4), 0x7FFFFFFFu);
            plays_ = plays == 0 ? std::nullopt : std::optional{static_cast<int>(plays)};
        } else if (name == "fcTL") {
            if (!read_frame(data)) break;
        } else if (name == "IDAT" && !frames_.empty()) {   // with none, it is a picture that is no frame
            frames_.back().data.push_back({at + 8, length});
        } else if (name == "fdAT" && length > 4 && !frames_.empty()) {
            frames_.back().data.push_back({at + 12, length - 4});
        } else if (name == "PLTE" || name == "tRNS") {
            shared_.push_back({at, length + around});
        }
        at += length + around;
    }
    std::erase_if(frames_, [](const Frame& frame) { return frame.data.empty(); });
    return !animated || frames_.empty() ? "the PNG is not animated" : "";
}

// False for one that is cut, or leaves the canvas: the frames before it are played.
bool PngFrames::read_frame(Bytes control) {
    if (control.size() != 26 || frames_.size() >= most_frames) return false;
    const std::uint32_t w = number(control, 4), h = number(control, 8), x = number(control, 12), y = number(control, 16);
    const std::uint32_t width = static_cast<std::uint32_t>(canvas_.width()), height = static_cast<std::uint32_t>(canvas_.height());
    if (w == 0 || h == 0 || w > width || x > width - w || h > height || y > height - h) return false;
    const std::uint32_t parts = number(control, 20, 2), of = number(control, 22, 2);
    const std::uint32_t lasts = parts * 1000 / (of == 0 ? 100 : of);
    const auto after = std::to_integer<int>(control[24]);
    Frame frame;
    frame.x = static_cast<int>(x), frame.y = static_cast<int>(y), frame.w = static_cast<int>(w), frame.h = static_cast<int>(h);
    frame.after = after == 1 ? FrameCanvas::After::cleared : after == 2 ? FrameCanvas::After::taken_back : FrameCanvas::After::stays;
    frame.lasts = std::chrono::milliseconds{lasts <= 10 ? 100 : lasts};   // as browsers do, and GifFrames
    frame.over = control[25] == std::byte{1};
    frames_.push_back(std::move(frame));
    return true;
}

std::vector<std::byte> PngFrames::as_png(const Frame& frame) const {
    const Bytes file{file_};
    std::vector<std::byte> png;
    std::size_t size = signature.size() + header_length + 3 * around;
    for (const auto* parts : {&shared_, &frame.data})
        for (const Part& part : *parts) size += part.length;
    png.reserve(size);
    add(png, bytes_of(signature));
    add_chunk(png, "IHDR", [&] {
        add(png, as_bytes(static_cast<std::uint32_t>(frame.w)));
        add(png, as_bytes(static_cast<std::uint32_t>(frame.h)));
        add(png, file.subspan(signature.size() + 8 + 8, header_length - 8));   // the depth and the kind of colours
    });
    for (const Part& part : shared_) add(png, file.subspan(part.at, part.length));
    add_chunk(png, "IDAT", [&] { for (const Part& part : frame.data) add(png, file.subspan(part.at, part.length)); });
    add_chunk(png, "IEND", [] {});
    return png;
}

std::chrono::milliseconds PngFrames::next() {
    const Frame& frame = frames_[next_];
    canvas_.make_ready(next_ == 0 ? nullptr : &frames_[next_ - 1], frame);
    draw(frame);
    next_ = (next_ + 1) % frames_.size();
    return frame.lasts;
}

void PngFrames::draw(const Frame& frame) {
    const auto picture = decode_(as_png(frame));
    if (!picture || picture->width() != frame.w || picture->height() != frame.h) return;
    auto from = picture->pixels();
    for (int y = frame.y; y < frame.y + frame.h; ++y)
        for (int x = frame.x; x < frame.x + frame.w; ++x, from = from.subspan(4)) {
            const auto above = from.first<4>();
            if (frame.over) blend(canvas_.pixel(x, y), above);
            else std::ranges::copy(above, canvas_.pixel(x, y).begin());
        }
}

} // namespace prism::render
