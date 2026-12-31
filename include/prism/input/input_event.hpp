#pragma once

#include <prism/core/types.hpp>

#include <cmath>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace prism::input {
using namespace prism::core;


// buttons: held, as a bitmask. mods: the keys held as it moved (a drag that changes with a key).
struct MouseMove   { Point position; uint32_t buttons = 0; uint16_t mods = 0; };
struct MouseButton { Point position; uint8_t button; bool pressed; uint16_t mods = 0; uint8_t clicks = 1; };
// The wheel, with SDL's signs: dy > 0 turned away from the user (up), dx > 0 to the right.
// mods: the keys held as it turned (a browser reports a trackpad pinch as Ctrl+wheel).
struct MouseScroll { Point position; DX dx; DY dy; uint16_t mods = 0; };
// `character`: the letter on the key of the user's keyboard when it is not ASCII (é, ф); `key` is then the one
// a Latin keyboard has there, so Ctrl+C copies on a Russian one.
struct KeyPress    { int32_t key; uint16_t mods; char32_t character = 0; };
struct KeyRelease  { int32_t key; uint16_t mods; };
struct TextInput   { std::string text; };
// Clipboard contents, read by the backend on Ctrl/Cmd+V. `paths`: files copied in a file manager, as a drop gives
// them; `text` is then what the clipboard says of them as text (their names), for the widgets that take no files.
struct Paste       { std::string text; std::vector<std::string> paths{}; };
// A picture on the clipboard (with no text beside it), pasted: the bytes of an image file.
struct PasteImage  { std::string mime; std::vector<std::uint8_t> data; };   // mime: "image/png"...
// Input-method preedit (e.g. pinyin before it becomes 你): shown at the caret, not yet text.
// start/length locate the IME's caret/selection inside it; -1 when the IME gives none.
struct Composition { std::string text; int32_t start = -1; int32_t length = -1; };
// A window's new size, or its new place on the desktop (where the platform tells: not Wayland).
// `maximized`: it fills the screen, and the size or place to come back to is the one before.
struct WindowResize { int width, height; bool maximized = false; };
struct WindowMove { int x, y; bool maximized = false; };
struct WindowClose {};
struct MouseLeave {};   // the pointer left the window's content (or went onto its title bar)
// Dropped from another app: the files of one drop together, or text. Where the pointer was.
struct FileDrop { Point position; std::vector<std::string> paths; };
// Text comes to the widget twice: this, to move its caret there, then a Paste to insert it.
struct TextDrop { Point position; std::string text; };
// The OS's light or dark preference: sent once at start, then whenever the user changes it.
struct SystemTheme { bool dark = true; };
// An item chosen in the system's own menu bar (macOS): which menu widget, and the path to the item.
struct MenuChoice { std::uint64_t menu = 0; std::vector<std::size_t> path; };

using InputEvent = std::variant<
    MouseMove, MouseButton, MouseScroll,
    KeyPress, KeyRelease, TextInput, Paste, Composition,
    WindowResize, WindowMove, WindowClose, MouseLeave, FileDrop, TextDrop, SystemTheme, MenuChoice,
    PasteImage
>;

namespace keys {
    inline constexpr int32_t tab       = 0x09;         // matches SDLK_TAB
    inline constexpr int32_t space     = 0x20;         // matches SDLK_SPACE
    inline constexpr int32_t enter     = 0x0D;         // matches SDLK_RETURN
    inline constexpr int32_t backspace = 0x08;         // matches SDLK_BACKSPACE
    inline constexpr int32_t delete_   = 0x7F;         // matches SDLK_DELETE
    inline constexpr int32_t right     = 0x4000'004F;  // matches SDLK_RIGHT
    inline constexpr int32_t left      = 0x4000'0050;  // matches SDLK_LEFT
    inline constexpr int32_t home      = 0x4000'004A;  // matches SDLK_HOME
    inline constexpr int32_t end       = 0x4000'004D;  // matches SDLK_END
    inline constexpr int32_t up        = 0x4000'0052;  // matches SDLK_UP
    inline constexpr int32_t down      = 0x4000'0051;  // matches SDLK_DOWN
    inline constexpr int32_t escape    = 0x1B;          // matches SDLK_ESCAPE
    inline constexpr int32_t page_up   = 0x4000'004B;  // matches SDLK_PAGEUP
    inline constexpr int32_t page_down = 0x4000'004E;  // matches SDLK_PAGEDOWN
    inline constexpr int32_t f1        = 0x4000'003A;  // matches SDLK_F1; F2..F12 follow
    inline constexpr int32_t f2        = f1 + 1;
    inline constexpr int32_t f3        = f1 + 2;
    inline constexpr int32_t f5        = f1 + 4;
    inline constexpr int32_t f12       = f1 + 11;
    inline constexpr int32_t a         = 0x61;         // matches SDLK_A
    inline constexpr int32_t b         = 0x62;         // matches SDLK_B
    inline constexpr int32_t c         = 0x63;         // matches SDLK_C
    inline constexpr int32_t d         = 0x64;         // matches SDLK_D
    inline constexpr int32_t e         = 0x65;         // matches SDLK_E
    inline constexpr int32_t f         = 0x66;         // matches SDLK_F
    inline constexpr int32_t g         = 0x67;         // matches SDLK_G
    inline constexpr int32_t h         = 0x68;         // matches SDLK_H
    inline constexpr int32_t i         = 0x69;         // matches SDLK_I
    inline constexpr int32_t j         = 0x6A;         // matches SDLK_J
    inline constexpr int32_t k         = 0x6B;         // matches SDLK_K
    inline constexpr int32_t l         = 0x6C;         // matches SDLK_L
    inline constexpr int32_t m         = 0x6D;         // matches SDLK_M
    inline constexpr int32_t n         = 0x6E;         // matches SDLK_N
    inline constexpr int32_t o         = 0x6F;         // matches SDLK_O
    inline constexpr int32_t p         = 0x70;         // matches SDLK_P
    inline constexpr int32_t q         = 0x71;         // matches SDLK_Q
    inline constexpr int32_t r         = 0x72;         // matches SDLK_R
    inline constexpr int32_t s         = 0x73;         // matches SDLK_S
    inline constexpr int32_t t         = 0x74;         // matches SDLK_T
    inline constexpr int32_t u         = 0x75;         // matches SDLK_U
    inline constexpr int32_t v         = 0x76;         // matches SDLK_V
    inline constexpr int32_t w         = 0x77;         // matches SDLK_W
    inline constexpr int32_t x         = 0x78;         // matches SDLK_X
    inline constexpr int32_t y         = 0x79;         // matches SDLK_Y
    inline constexpr int32_t z         = 0x7A;         // matches SDLK_Z
}

namespace mods {
    inline constexpr uint16_t shift = 0x0003;  // matches SDL_KMOD_SHIFT
    inline constexpr uint16_t ctrl  = 0x00C0;  // matches SDL_KMOD_CTRL
    inline constexpr uint16_t alt   = 0x0300;  // matches SDL_KMOD_ALT
    inline constexpr uint16_t gui   = 0x0C00;  // matches SDL_KMOD_GUI (Cmd on macOS)
    // Shortcut modifier: Ctrl, or Cmd on macOS. Not with Alt: AltGr arrives as Ctrl+Alt, and
    // AltGr+X is a character (e.g. Polish 'ź'), not cut.
    inline constexpr bool shortcut(uint16_t m) { return (m & (ctrl | gui)) != 0 && (m & alt) == 0; }
}

// A key as a text editor reads it, a Mac's keys told in the others' terms: Option moves and deletes by word as Ctrl
// does; Cmd+Left and Right are Home and End, Cmd+Up and Down the text's start and end (Ctrl+Home, Ctrl+End).
constexpr KeyPress editing_key(KeyPress k) {
    const auto with = [&](std::int32_t key, std::uint16_t extra) {
        k.key = key;
        k.mods = static_cast<std::uint16_t>((k.mods & mods::shift) | extra);
        return k;
    };
    constexpr std::uint16_t control = mods::ctrl & 0x40;   // the left Ctrl key
    if ((k.mods & mods::gui) != 0 && (k.mods & (mods::ctrl | mods::alt)) == 0) {
        switch (k.key) {
        case keys::left: return with(keys::home, 0);
        case keys::right: return with(keys::end, 0);
        case keys::up: return with(keys::home, control);
        case keys::down: return with(keys::end, control);
        default: return k;
        }
    }
    if ((k.mods & mods::alt) != 0 && (k.mods & (mods::ctrl | mods::gui)) == 0
        && (k.key == keys::left || k.key == keys::right || k.key == keys::backspace || k.key == keys::delete_))
        return with(k.key, control);
    return k;
}

// A Ctrl+wheel notch zooms by this factor (nodes::zoom_per_notch).
inline constexpr float zoom_per_notch = 1.1f;

// A desktop pinch that zooms by `scale` (> 1 in), as the Ctrl+wheel turn worth that zoom: how a
// browser reports a trackpad pinch, so every widget that zooms on Ctrl+wheel follows a pinch.
inline MouseScroll pinch_scroll(Point at, float scale) {
    const float notches = scale > 0.f ? std::log(scale) / std::log(zoom_per_notch) : 0.f;
    return MouseScroll{at, DX{0.f}, DY{notches}, mods::ctrl};
}

namespace buttons {
    inline constexpr uint8_t left   = 1;  // matches SDL_BUTTON_LEFT
    inline constexpr uint8_t middle = 2;  // matches SDL_BUTTON_MIDDLE
    inline constexpr uint8_t right  = 3;  // matches SDL_BUTTON_RIGHT
    inline constexpr uint32_t left_mask = 1u << (left - 1);   // matches SDL_BUTTON_LMASK
}

// Where a widget is drawn, and at what zoom (a zoomed board's cards): its own coordinates
// start at rect's origin, scaled by `scale`. Every conversion between the window and a widget's
// own coordinates goes through here.
struct Placed {
    Rect rect;
    float scale = 1.f;

    [[nodiscard]] Point to_local(Point window) const { return Point{} + (window - rect.origin) / scale; }
    [[nodiscard]] Rect to_local(Rect window) const { return {to_local(window.origin), window.extent / scale}; }
    [[nodiscard]] Point to_window(Point local) const { return rect.origin + (local - Point{}) * scale; }
    [[nodiscard]] Rect to_window(Rect local) const { return {to_window(local.origin), local.extent * scale}; }
};

inline InputEvent localize_mouse(const InputEvent& ev, const Placed& at) {
    return std::visit([&](auto e) -> InputEvent {
        if constexpr (requires { e.position; }) e.position = at.to_local(e.position);
        return e;
    }, ev);
}

} // namespace prism::input
