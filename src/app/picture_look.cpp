#include <prism/app/picture_look.hpp>

#include <charconv>
#include <cstdlib>
#include <string_view>

namespace prism::app {

namespace {
constexpr int smallest = 50, largest = 10'000;   // pixels

std::optional<int> side(std::string_view said) {
    int value = 0;
    const char* const end = said.data() + said.size();
    const auto read = std::from_chars(said.data(), end, value);
    if (read.ec != std::errc{} || read.ptr != end || value < smallest || value > largest) return std::nullopt;
    return value;
}

std::optional<std::pair<int, int>> size_of(std::string_view said) {
    const auto cross = said.find('x');
    if (cross == std::string_view::npos) return std::nullopt;
    const auto width = side(said.substr(0, cross)), height = side(said.substr(cross + 1));
    if (!width || !height) return std::nullopt;
    return std::pair{*width, *height};
}
} // namespace

PictureLook picture_look(const char* file, const char* size, const char* theme) {
    if (!file || !*file) return {};
    const std::string_view kind = theme ? theme : "";
    PictureLook look;
    if (size) look.size = size_of(size);
    if (kind == "light" || kind == "dark") look.dark = kind == "dark";
    return look;
}

PictureLook asked_picture_look() {
    return picture_look(std::getenv("PRISM_SCREENSHOT"), std::getenv("PRISM_SCREENSHOT_SIZE"), std::getenv("PRISM_SCREENSHOT_THEME"));
}

} // namespace prism::app
