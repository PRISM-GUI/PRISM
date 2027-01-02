#pragma once

#include <prism/input/input_event.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

// Keyboard shortcuts: Ctrl+S on a menu item chooses it from anywhere in the window.
namespace prism::ui {

// A key and its modifiers. mods::ctrl means "Ctrl, or Cmd on macOS", as mods::shortcut does.
// No key: no shortcut. With a `then_key`, two presses one after the other: Ctrl+K Ctrl+S.
struct Shortcut {
    std::int32_t key = 0;
    std::uint16_t mods = 0;
    std::int32_t then_key = 0;
    std::uint16_t then_mods = 0;
    bool operator==(const Shortcut&) const = default;
};

namespace shortcut_detail {
// Ctrl, Shift and Alt, each as one bit, whichever side was pressed; Cmd counts as Ctrl.
std::uint16_t normalized(std::uint16_t m);

struct NamedKey {
    std::int32_t key;
    std::string_view name;
};

// Keys known by name, as shown beside menu items and read back by parse_shortcut.
inline constexpr NamedKey named_keys[] = {
    {input::keys::delete_, "Delete"}, {input::keys::backspace, "Backspace"}, {input::keys::enter, "Enter"},
    {input::keys::escape, "Esc"},     {input::keys::tab, "Tab"},             {input::keys::space, "Space"},
    {input::keys::home, "Home"},      {input::keys::end, "End"},             {input::keys::page_up, "PgUp"},
    {input::keys::page_down, "PgDown"}, {input::keys::left, "Left"},        {input::keys::right, "Right"},
    {input::keys::up, "Up"},          {input::keys::down, "Down"},
};

bool same_letters(std::string_view a, std::string_view b);

std::string key_name(std::int32_t key);

std::optional<std::int32_t> key_from_name(std::string_view name);

std::optional<std::uint16_t> modifier_from_name(std::string_view name);
} // namespace shortcut_detail

// What the keys pressed so far are to a shortcut: nothing, its first of two, or all of it.
enum class ShortcutMatch { None, Started, Whole };

ShortcutMatch match(Shortcut s, Shortcut pressed);

inline bool matches(Shortcut s, const input::KeyPress& kp) { return match(s, {kp.key, kp.mods}) == ShortcutMatch::Whole; }

// What a shortcut of one part of the window does (ViewBuilder::shortcuts).
struct KeyAction {
    Shortcut keys;
    std::function<void()> run;
};

// Ctrl, Shift and the like, pressed alone on the way to a key.
inline bool is_modifier_key(std::int32_t key) { return key >= 0x400000E0 && key <= 0x400000E7; }   // SDLK_LCTRL to SDLK_RGUI

namespace shortcut_detail {
std::optional<Shortcut> parse_press(std::string_view text);
} // namespace shortcut_detail

// Reads "Ctrl+Shift+S", "Cmd+O" or "F5" (any letter case): modifiers, then one key; or two of
// them with a space between, "Ctrl+K Ctrl+S". Nothing for a name it does not know.
std::optional<Shortcut> parse_shortcut(std::string_view text);

#ifdef __APPLE__
inline constexpr bool mac_keys = true;
#else
inline constexpr bool mac_keys = false;
#endif

namespace shortcut_detail {
// Hide, Minimize and Quit: with Cmd they are every Mac app's. The app's own shortcut is then pressed with
// Control, which PRISM takes as well as Cmd.
inline bool is_mac_system_key(std::int32_t key, std::uint16_t mods) {
    return normalized(mods) == input::mods::ctrl && (key == input::keys::h || key == input::keys::m || key == input::keys::q);
}
} // namespace shortcut_detail

// "Ctrl+Shift+S", as shown beside a menu item; on a Mac (`mac`) by its names there: "Cmd+Shift+S", "Option+1".
std::string shortcut_text(Shortcut s, bool mac = mac_keys);

namespace shortcut_detail {
// Alt held to type a character: AltGr (the right Alt alone; Windows adds a left Ctrl to it), and
// on macOS Option without Cmd or Ctrl, which also moves by word.
#ifdef __APPLE__
inline constexpr bool on_a_mac = true;
#else
inline constexpr bool on_a_mac = false;
#endif
inline bool is_alt_gr(std::uint16_t m) { return (m & 0x0100) == 0; }   // no SDL_KMOD_LALT
inline bool is_option(std::uint16_t m, bool mac) { return mac && !(m & (input::mods::ctrl | input::mods::gui)); }
inline bool alt_types(std::uint16_t m, bool mac = on_a_mac) { return is_option(m, mac) || is_alt_gr(m); }

// What a shortcut does not take from the text on a Mac, with the left Option: Option+Shift+F is one, and types its
// character only where no shortcut has it. The right Option types, as AltGr does.
bool option_moves_by_word(std::int32_t key);
} // namespace shortcut_detail

// The keys a focused text widget keeps for itself, even when a menu item has the same
// shortcut: typing (anything without Ctrl or Alt, and AltGr; on a Mac the right Option), and copy, cut, paste, undo, redo,
// select all, moving or deleting by word. Function keys still reach the menus.
bool text_widget_keeps(const input::KeyPress& kp, bool mac = shortcut_detail::on_a_mac);

// The keys held, as they are: "Ctrl+D" is the Mac's own Ctrl there, "Cmd+D" its Cmd. Empty when the press types a
// character (that comes as text), for a modifier alone and for a key without a name.
std::string pressed_text(const input::KeyPress& kp);

} // namespace prism::ui
