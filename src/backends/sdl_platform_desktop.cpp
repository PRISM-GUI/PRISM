#include "sdl_platform.hpp"

namespace prism::backends {

app::WindowConfig platform_window_config(app::WindowConfig requested) {
#ifdef __APPLE__
    // macOS keeps its own title bar: the traffic lights, snapping and full screen users expect,
    // where PRISM's drawn bar has Windows-style buttons (and lost its drawing after the first
    // repaints on Retina + Metal, 2026-11-30, not reproducible elsewhere).
    if (requested.decoration == app::DecorationMode::Custom) requested.decoration = app::DecorationMode::Native;
#endif
    return requested;
}

SDL_WindowFlags platform_window_flags() { return 0; }

bool platform_opens_windows() { return true; }

SDL_Keymod platform_wheel_mods() { return SDL_GetModState(); }

} // namespace prism::backends
