#include "sdl_platform.hpp"

namespace prism::backends {

bool platform_has_menu_bar() { return false; }
void platform_show_menu_bar(const std::vector<app::MenuBarMenu>&, std::function<void(input::MenuChoice)>) {}

} // namespace prism::backends
