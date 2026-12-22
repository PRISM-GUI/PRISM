#pragma once

#include <prism/app/platform_services.hpp>

#include <cstdint>
#include <string>
#include <vector>

// A window's menus as the flat list of rows the macOS shim (src/backends/mac_menu.m) builds its
// menu bar from: plain data, so it is tested on every system.
namespace prism::backends {

struct MenuRow {
    int level = 0;            // 0: a menu's title; its items at 1, a submenu's at 2...
    std::string title{};
    std::string key{};        // AppKit's key equivalent, UTF-8 ("s"); empty: none
    bool command = false, control = false, shift = false, option = false;
    bool separator = false, enabled = true, checked = false;
    input::MenuChoice choice{};
};

// The character AppKit names a key by; empty for one it has no name for.
std::string mac_key_equivalent(std::int32_t key);

// Command+H, M and Q, which macOS takes for itself (hide, minimize, quit): SDL delivers the press
// too, and it must not also count as the app's Ctrl+H.
bool is_mac_system_press(const input::KeyPress& press);

std::vector<MenuRow> menu_rows(const std::vector<app::MenuBarMenu>& menus);

} // namespace prism::backends
