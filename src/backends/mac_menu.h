// The macOS menu bar, for sdl_menu_bar_mac.cpp: plain C, so that GCC can include it (the AppKit
// calls are in mac_menu.m, built with Apple clang). Main thread only.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PRISM_MENU_COMMAND = 1,
    PRISM_MENU_CONTROL = 2,
    PRISM_MENU_SHIFT = 4,
    PRISM_MENU_OPTION = 8,
};

typedef struct prism_menu_row {
    int level;              // 0: a menu of the bar; a row at level n + 1 is in the last one at n
    const char* title;      // UTF-8
    const char* key;        // the key equivalent, UTF-8; "" for none
    unsigned modifiers;     // PRISM_MENU_*
    bool separator, enabled, checked;
} prism_menu_row;

// Puts these menus after the application's own, in place of those of the call before, and calls
// `chosen` with the row the user picks.
void prism_menu_bar_show(const prism_menu_row* rows, size_t count, void (*chosen)(size_t row));

#ifdef __cplusplus
}
#endif
