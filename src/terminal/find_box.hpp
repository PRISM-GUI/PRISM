#pragma once
// The terminal's find bar: a box, the count and three buttons, over the top right corner. It looks as
// the text editors' (text/editor_find_bar.cpp), whose options Ghostty's search does not have.
#include <prism/terminal/emulator.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/text_edit.hpp>

#include <array>
#include <string>
#include <utility>

namespace prism::term {

struct FindBox {
    enum class Part { query, count, older, newer, close, bar, none };

    ui::TextEdit query{};
    bool typing = true;   // the keys are the box's, not the program's

    void draw(render::DrawList& dl, core::Size view, const Emulator::Found& found, const ui::Theme& theme);
    // What the last drawing put at `p`; `bar` between its parts, `none` beside it.
    [[nodiscard]] Part part_at(core::Point p) const;
    void place_caret(core::Point p);

private:
    core::Rect bar_{};
    std::array<std::pair<Part, core::Rect>, 5> parts_{};
    const ui::TextMeasurer* measurer_ = nullptr;
};

// "3 of 12", from the top as an editor counts; "No results", or "" for an empty query.
[[nodiscard]] std::string count_label(std::string_view query, const Emulator::Found& found);

} // namespace prism::term
