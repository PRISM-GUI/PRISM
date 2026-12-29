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
inline std::uint16_t normalized(std::uint16_t m) {
    std::uint16_t out = 0;
    if (m & (input::mods::ctrl | input::mods::gui)) out |= input::mods::ctrl;
    if (m & input::mods::shift) out |= input::mods::shift;
    if (m & input::mods::alt) out |= input::mods::alt;
    return out;
}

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

inline bool same_letters(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

inline std::string key_name(std::int32_t key) {
    if (key >= 'a' && key <= 'z') return std::string(1, static_cast<char>(key - 'a' + 'A'));
    if (key >= '0' && key <= '9') return std::string(1, static_cast<char>(key));
    if (key >= input::keys::f1 && key <= input::keys::f12) return "F" + std::to_string(key - input::keys::f1 + 1);
    for (auto& k : named_keys)
        if (k.key == key) return std::string(k.name);
    return key > 32 && key < 127 ? std::string(1, static_cast<char>(key)) : "?";
}

inline std::optional<std::int32_t> key_from_name(std::string_view name) {
    if (name.size() == 1) {
        auto c = static_cast<unsigned char>(name[0]);
        if (std::isalpha(c)) return static_cast<std::int32_t>(std::tolower(c));
        if (std::isdigit(c)) return static_cast<std::int32_t>(c);
        if (std::ispunct(c)) return static_cast<std::int32_t>(c);   // the key is its character
    }
    if (name.size() >= 2 && (name[0] == 'F' || name[0] == 'f')) {
        int n = 0;
        auto [end, ec] = std::from_chars(name.data() + 1, name.data() + name.size(), n);
        if (ec == std::errc{} && end == name.data() + name.size() && n >= 1 && n <= 12) return input::keys::f1 + n - 1;
    }
    for (auto& k : named_keys)
        if (same_letters(k.name, name)) return k.key;
    // The long spellings too: the names a text field's key hook reports, and the ones people type.
    if (same_letters(name, "PageUp")) return input::keys::page_up;
    if (same_letters(name, "PageDown") || same_letters(name, "PgDn")) return input::keys::page_down;
    if (same_letters(name, "Escape")) return input::keys::escape;
    return std::nullopt;
}

inline std::optional<std::uint16_t> modifier_from_name(std::string_view name) {
    if (same_letters(name, "Ctrl") || same_letters(name, "Cmd")) return input::mods::ctrl;   // Cmd: the Mac's Ctrl
    if (same_letters(name, "Shift")) return input::mods::shift;
    if (same_letters(name, "Alt") || same_letters(name, "Option")) return input::mods::alt;
    return std::nullopt;
}
} // namespace shortcut_detail

// What the keys pressed so far are to a shortcut: nothing, its first of two, or all of it.
enum class ShortcutMatch { None, Started, Whole };

inline ShortcutMatch match(Shortcut s, Shortcut pressed) {
    const auto same = [](std::int32_t key, std::uint16_t mods, std::int32_t other, std::uint16_t other_mods) {
        return key == other && shortcut_detail::normalized(mods) == shortcut_detail::normalized(other_mods);
    };
    if (s.key == 0 || !same(s.key, s.mods, pressed.key, pressed.mods)) return ShortcutMatch::None;
    if (same(s.then_key, s.then_mods, pressed.then_key, pressed.then_mods)) return ShortcutMatch::Whole;
    return pressed.then_key == 0 ? ShortcutMatch::Started : ShortcutMatch::None;
}

inline bool matches(Shortcut s, const input::KeyPress& kp) { return match(s, {kp.key, kp.mods}) == ShortcutMatch::Whole; }

// What a shortcut of one part of the window does (ViewBuilder::shortcuts).
struct KeyAction {
    Shortcut keys;
    std::function<void()> run;
};

// Ctrl, Shift and the like, pressed alone on the way to a key.
inline bool is_modifier_key(std::int32_t key) { return key >= 0x400000E0 && key <= 0x400000E7; }   // SDLK_LCTRL to SDLK_RGUI

namespace shortcut_detail {
inline std::optional<Shortcut> parse_press(std::string_view text) {
    Shortcut out;
    while (true) {
        auto plus = text.find('+');
        auto part = text.substr(0, plus);
        if (plus == std::string_view::npos) {
            auto key = shortcut_detail::key_from_name(part);
            if (!key) return std::nullopt;
            out.key = *key;
            return out;
        }
        auto mod = shortcut_detail::modifier_from_name(part);
        if (!mod) return std::nullopt;
        out.mods |= *mod;
        text.remove_prefix(plus + 1);
    }
}
} // namespace shortcut_detail

// Reads "Ctrl+Shift+S", "Cmd+O" or "F5" (any letter case): modifiers, then one key; or two of
// them with a space between, "Ctrl+K Ctrl+S". Nothing for a name it does not know.
inline std::optional<Shortcut> parse_shortcut(std::string_view text) {
    const auto space = text.find(' ');
    auto first = shortcut_detail::parse_press(text.substr(0, space));
    if (!first || space == std::string_view::npos) return first;
    const auto second = shortcut_detail::parse_press(text.substr(space + 1));
    if (!second) return std::nullopt;
    first->then_key = second->key;
    first->then_mods = second->mods;
    return first;
}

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
inline std::string shortcut_text(Shortcut s, bool mac = mac_keys) {
    if (s.key == 0) return {};
    auto m = shortcut_detail::normalized(s.mods);
    std::string out;
    if (m & input::mods::ctrl) out += mac && !shortcut_detail::is_mac_system_key(s.key, s.mods) ? "Cmd+" : "Ctrl+";
    if (m & input::mods::alt) out += mac ? "Option+" : "Alt+";
    if (m & input::mods::shift) out += "Shift+";
    out += shortcut_detail::key_name(s.key);
    return s.then_key ? out + " " + shortcut_text({s.then_key, s.then_mods}, mac) : out;
}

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
inline bool option_moves_by_word(std::int32_t key) {
    namespace k = input::keys;
    return key == k::left || key == k::right || key == k::backspace || key == k::delete_;
}
} // namespace shortcut_detail

// The keys a focused text widget keeps for itself, even when a menu item has the same
// shortcut: typing (anything without Ctrl or Alt, and AltGr; on a Mac the right Option), and copy, cut, paste, undo, redo,
// select all, moving or deleting by word. Function keys still reach the menus.
inline bool text_widget_keeps(const input::KeyPress& kp, bool mac = shortcut_detail::on_a_mac) {
    namespace k = input::keys;
    if (kp.key >= k::f1 && kp.key <= k::f12) return false;
    if (kp.mods & input::mods::alt) {
        using namespace shortcut_detail;
        return is_alt_gr(kp.mods) || (is_option(kp.mods, mac) && option_moves_by_word(kp.key));
    }
    if (!input::mods::shortcut(kp.mods)) return true;
    switch (kp.key) {
    case k::a: case k::c: case k::v: case k::x: case k::y: case k::z:
    case k::left: case k::right: case k::up: case k::down: case k::home: case k::end:
    case k::backspace: case k::delete_:
        return true;
    default:
        return false;
    }
}

// The keys held, as they are: "Ctrl+D" is the Mac's own Ctrl there, "Cmd+D" its Cmd. Empty when the press types a
// character (that comes as text), for a modifier alone and for a key without a name.
std::string pressed_text(const input::KeyPress& kp);

} // namespace prism::ui
