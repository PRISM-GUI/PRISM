#pragma once

#include <optional>
#include <utility>

namespace prism::app {

// How the window looks in its picture (PRISM_SCREENSHOT), when it is not as the app asks for:
// PRISM_SCREENSHOT_SIZE=900x600 and PRISM_SCREENSHOT_THEME=light or dark.
struct PictureLook {
    std::optional<std::pair<int, int>> size;   // width, height
    std::optional<bool> dark;

    bool operator==(const PictureLook&) const = default;
};

// The variables' values; nothing without a picture, and nothing of what does not parse.
PictureLook picture_look(const char* file, const char* size, const char* theme);
PictureLook asked_picture_look();   // from the environment

} // namespace prism::app
