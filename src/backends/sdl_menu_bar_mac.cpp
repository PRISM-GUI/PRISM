#include "mac_menu.h"
#include "sdl_platform.hpp"

#include <prism/backends/menu_rows.hpp>

#include <string_view>
#include <utility>

namespace prism::backends {

namespace {

// What the bar shows now: AppKit keeps the menus, and names a chosen item by its row.
struct Shown {
    std::vector<MenuRow> rows;
    std::function<void(input::MenuChoice)> chosen;
};

Shown& shown() {
    static Shown now;
    return now;
}

void on_chosen(size_t row) {
    auto& now = shown();
    if (row < now.rows.size() && now.chosen) now.chosen(now.rows[row].choice);
}

unsigned modifiers(const MenuRow& row) {
    return (row.command ? unsigned{PRISM_MENU_COMMAND} : 0u) | (row.control ? unsigned{PRISM_MENU_CONTROL} : 0u)
         | (row.shift ? unsigned{PRISM_MENU_SHIFT} : 0u) | (row.option ? unsigned{PRISM_MENU_OPTION} : 0u);
}

} // namespace

// Not under SDL's offscreen and dummy drivers, which make no application.
bool platform_has_menu_bar() {
    const char* driver = SDL_GetCurrentVideoDriver();
    return driver && std::string_view{driver} == "cocoa";
}

void platform_show_menu_bar(const std::vector<app::MenuBarMenu>& menus,
                            std::function<void(input::MenuChoice)> chosen) {
    shown() = {menu_rows(menus), std::move(chosen)};
    std::vector<prism_menu_row> rows;
    for (const auto& row : shown().rows)
        rows.push_back({row.level, row.title.c_str(), row.key.c_str(), modifiers(row), row.separator, row.enabled,
                        row.checked});
    prism_menu_bar_show(rows.data(), rows.size(), on_chosen);
}

} // namespace prism::backends
