#pragma once

#include <prism/ui/delegate.hpp>
#include <prism/ui/dock.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// A dock edge's side bar: the auto-hidden panels' tabs, written along the edge (turned on the left
// and right). A press on a tab opens its panel, or closes it if it is the one open.
namespace prism::ui {

struct SideBar {
    std::vector<std::string> titles{};
    std::vector<std::string> icons{};       // a glyph before each title; shorter or empty: none
    DockSide side = DockSide::Left;
    std::optional<std::size_t> open{};      // the tab whose panel is shown
    std::optional<std::size_t> hovered{};   // the tab under the pointer
    std::vector<std::size_t> news{};        // the tabs with a dot: their panel has something unseen
    std::vector<std::size_t> busy{};        // the tabs with a ring that turns, in the dot's place: something is at work there
    std::vector<std::string> says{};        // by tab: what the pointer resting on it reads; shorter or empty: nothing
    bool operator==(const SideBar&) const = default;
};

namespace side_bar_detail {
inline constexpr float font_size = 13.f;
inline constexpr float padding = 12.f;   // before and after a title, along the bar
inline constexpr float icon_size = 15.f;
inline constexpr float icon_slot = 22.f; // along the bar: an icon and the room after it
inline constexpr float gap = 2.f;        // between tabs
inline constexpr float lead = 4.f;       // before the first tab

inline bool runs_down(DockSide side) { return side == DockSide::Left || side == DockSide::Right; }
} // namespace side_bar_detail

// How thick a side bar is, across its edge: a line of its text and some room.
float side_bar_thickness(const Theme& theme);
// Where each tab starts and ends along the bar (down a left or right bar, across a top or bottom one).
std::vector<std::pair<float, float>> side_tab_spans(const SideBar& bar, const Theme& theme);
// The bar's size: its thickness across, its tabs along.
Size side_bar_size(const SideBar& bar, const Theme& theme);
// The tab at `at` (in the bar's coordinates), if any.
std::optional<std::size_t> side_tab_at(const SideBar& bar, const Theme& theme, Point at);
// Where a tab dropped at `at` goes: before the tab whose first half holds it, or after the last.
std::size_t side_tab_slot(const SideBar& bar, const Theme& theme, Point at);
// The line drawn there while a tab is dragged over the bar.
Rect side_tab_marker(const SideBar& bar, const Theme& theme, std::size_t slot);

template <>
struct Widget<SideBar> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;
    static constexpr Role access_role = Role::TabList;
    static void record(DrawList& dl, const Field<SideBar>& field, WidgetNode& node);
    static void handle_input(Field<SideBar>& field, const InputEvent& ev, WidgetNode& node);
};

} // namespace prism::ui
