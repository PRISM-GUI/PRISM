#include <prism/ui/shortcut.hpp>

namespace prism::ui {

namespace {
bool types_a_character(const input::KeyPress& kp) {
    const bool printable = kp.key >= 32 && kp.key < 0x40000000 && kp.key != input::keys::delete_;
    if (!printable) return false;
    if (kp.mods & input::mods::alt) return shortcut_detail::alt_types(kp.mods);
    return (kp.mods & (input::mods::ctrl | input::mods::gui)) == 0;
}
} // namespace

std::string pressed_text(const input::KeyPress& kp) {
    const std::string key = shortcut_detail::key_name(kp.key);
    const bool named = key != "?" || kp.key == '?';
    if (!named || types_a_character(kp)) return {};
    std::string out;
    if (kp.mods & input::mods::ctrl) out += "Ctrl+";
    if (kp.mods & input::mods::gui) out += "Cmd+";
    if (kp.mods & input::mods::alt) out += "Alt+";
    if (kp.mods & input::mods::shift) out += "Shift+";
    return out + key;
}

} // namespace prism::ui
