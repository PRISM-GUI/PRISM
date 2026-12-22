#pragma once

#include <prism/app/platform_services.hpp>
#include <prism/app/window.hpp>

#include <SDL3/SDL.h>

#include <functional>
#include <vector>

namespace prism::backends {

// How the platform adapts the window an app asked for. The build links exactly one
// implementation: sdl_platform_desktop.cpp (identity) or sdl_platform_web.cpp (emscripten),
// so app code stays the same everywhere.
app::WindowConfig platform_window_config(app::WindowConfig requested);
SDL_WindowFlags platform_window_flags();
// Whether a second window can open: not in a browser, where SDL's would be a canvas over the page.
bool platform_opens_windows();
// The modifiers held as the wheel turned (SDL_KMOD_* bits).
SDL_Keymod platform_wheel_mods();

// Whether the system has a menu bar for the window's menus, once SDL's video is up; and what it
// shows. Linked from sdl_menu_bar_mac.cpp, or sdl_menu_bar_none.cpp. Main thread only.
bool platform_has_menu_bar();
void platform_show_menu_bar(const std::vector<app::MenuBarMenu>& menus,
                            std::function<void(input::MenuChoice)> chosen);

} // namespace prism::backends
