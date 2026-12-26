#pragma once

#include <prism/core/visibility.hpp>
#include <prism/ui/delegate.hpp>

#include <optional>

// Tools over what they act on, that the user drags out of the way by their grip (ViewBuilder::with_bar).
namespace prism::ui {

struct FloatingBar {
    bool shown = true;
    // Where it lies: 0 against the left (the top), 1 against the right (the bottom). A share of the room it leaves, so that
    // it stays inside whatever the window becomes.
    float across = 0.5f, down = 0.f;
    bool operator==(const FloatingBar&) const = default;
};

// Of the grip: the room the bar can move in, written back after each layout, and a drag under way.
struct PRISM_SHARED_TYPE BarGripState {
    PRISM_SHARED_TYPE_TAG
    struct Press { Point pointer; float across, down; };   // in the window
    Size room{Width{0}, Height{0}};
    std::optional<Press> press;
};

template <>
struct Widget<FloatingBar> {
    static constexpr FocusPolicy focus_policy = FocusPolicy::none;

    static void record(DrawList& dl, const Field<FloatingBar>& field, WidgetNode& node);
    static void handle_input(Field<FloatingBar>& field, const InputEvent& ev, WidgetNode& node);
};

} // namespace prism::ui
