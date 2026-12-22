#pragma once

#include <prism/render/scene_snapshot.hpp>   // WidgetId
#include <prism/ui/delegate.hpp>

#include <string>
#include <vector>

namespace prism::app {

// One menu of a window, as the system's menu bar shows it. `id`: the menu widget, named in the
// MenuChoice event a choice comes back as.
struct MenuBarMenu {
    render::WidgetId id = 0;
    std::string title;
    std::vector<ui::MenuItem> items;
    bool enabled = true;
    bool operator==(const MenuBarMenu&) const = default;
};

} // namespace prism::app
