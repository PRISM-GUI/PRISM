#pragma once

#include <prism/core/types.hpp>

#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace prism::ui {
struct WidgetNode;
}

namespace prism::app {

// What the code calls the things that widgets show, by their address: "Lab::rate" for the member `rate` of a Lab.
// For the list beside a window's picture (widget_list), from which an editor goes to the code of what one clicks.
class CodeNames {
public:
    // A model may start where its first field does: they are kept apart.
    enum class Kind : bool { Field, Part };

    // `text`, kept as long as the program runs.
    const std::string* keep(std::string text);
    void name(const void* shown, Kind kind, std::string text);
    // As `name`, but what has a name already keeps it: a reference to what another model holds.
    void name_unnamed(const void* shown, Kind kind, std::string text);
    [[nodiscard]] const std::string* of(const void* shown, Kind kind);   // null: not named

private:
    using Named = std::unordered_map<const void*, const std::string*>;
    Named& named(Kind kind) { return kind == Kind::Field ? fields_ : parts_; }

    std::mutex mutex_;   // Python makes its fields on any thread
    std::unordered_set<std::string> texts_;
    Named fields_, parts_;
};

// Those of the program; null unless PRISM_SCREENSHOT asks for a picture and PRISM_SCREENSHOT_WIDGETS for the list.
// Always null on a board, which has no files: what fills the names is left out of its program.
#if defined(__unix__) || defined(__APPLE__) || defined(_WIN32)
CodeNames* code_names();
#else
constexpr CodeNames* code_names() { return nullptr; }
#endif

// What a widget placed for `shown` is called in the code; null without a list to write or a name.
inline const std::string* code_name(const void* shown, CodeNames::Kind kind) {
    auto* names = code_names();
    return names ? names->of(shown, kind) : nullptr;
}

// The widgets under `root` that have a name in the code, those around others first, as JSON:
// {"width": 800, "height": 600, "widgets": [{"code": "Lab::rate", "x": 12, "y": 40, "width": 200, "height": 28}, ...]}
std::string widget_list(const ui::WidgetNode& root, core::Height title_bar);   // places in the whole window, its title bar with it
void write_asked_widget_list(const ui::WidgetNode& root, core::Height title_bar);   // to PRISM_SCREENSHOT_WIDGETS; nothing when not asked

} // namespace prism::app
