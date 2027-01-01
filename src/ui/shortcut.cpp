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

namespace prism::ui::shortcut_detail {

std::uint16_t normalized(std::uint16_t m) {
    std::uint16_t out = 0;
    if (m & (input::mods::ctrl | input::mods::gui)) out |= input::mods::ctrl;
    if (m & input::mods::shift) out |= input::mods::shift;
    if (m & input::mods::alt) out |= input::mods::alt;
    return out;
}

bool same_letters(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

std::string key_name(std::int32_t key) {
    if (key >= 'a' && key <= 'z') return std::string(1, static_cast<char>(key - 'a' + 'A'));
    if (key >= '0' && key <= '9') return std::string(1, static_cast<char>(key));
    if (key >= input::keys::f1 && key <= input::keys::f12) return "F" + std::to_string(key - input::keys::f1 + 1);
    for (auto& k : named_keys)
        if (k.key == key) return std::string(k.name);
    return key > 32 && key < 127 ? std::string(1, static_cast<char>(key)) : "?";
}

std::optional<std::int32_t> key_from_name(std::string_view name) {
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

std::optional<std::uint16_t> modifier_from_name(std::string_view name) {
    if (same_letters(name, "Ctrl") || same_letters(name, "Cmd")) return input::mods::ctrl;   // Cmd: the Mac's Ctrl
    if (same_letters(name, "Shift")) return input::mods::shift;
    if (same_letters(name, "Alt") || same_letters(name, "Option")) return input::mods::alt;
    return std::nullopt;
}

std::optional<Shortcut> parse_press(std::string_view text) {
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

bool option_moves_by_word(std::int32_t key) {
    namespace k = input::keys;
    return key == k::left || key == k::right || key == k::backspace || key == k::delete_;
}

} // namespace prism::ui::shortcut_detail

namespace prism::ui {

ShortcutMatch match(Shortcut s, Shortcut pressed) {
    const auto same = [](std::int32_t key, std::uint16_t mods, std::int32_t other, std::uint16_t other_mods) {
        return key == other && shortcut_detail::normalized(mods) == shortcut_detail::normalized(other_mods);
    };
    if (s.key == 0 || !same(s.key, s.mods, pressed.key, pressed.mods)) return ShortcutMatch::None;
    if (same(s.then_key, s.then_mods, pressed.then_key, pressed.then_mods)) return ShortcutMatch::Whole;
    return pressed.then_key == 0 ? ShortcutMatch::Started : ShortcutMatch::None;
}

std::optional<Shortcut> parse_shortcut(std::string_view text) {
    const auto space = text.find(' ');
    auto first = shortcut_detail::parse_press(text.substr(0, space));
    if (!first || space == std::string_view::npos) return first;
    const auto second = shortcut_detail::parse_press(text.substr(space + 1));
    if (!second) return std::nullopt;
    first->then_key = second->key;
    first->then_mods = second->mods;
    return first;
}

std::string shortcut_text(Shortcut s, bool mac) {
    if (s.key == 0) return {};
    auto m = shortcut_detail::normalized(s.mods);
    std::string out;
    if (m & input::mods::ctrl) out += mac && !shortcut_detail::is_mac_system_key(s.key, s.mods) ? "Cmd+" : "Ctrl+";
    if (m & input::mods::alt) out += mac ? "Option+" : "Alt+";
    if (m & input::mods::shift) out += "Shift+";
    out += shortcut_detail::key_name(s.key);
    return s.then_key ? out + " " + shortcut_text({s.then_key, s.then_mods}, mac) : out;
}

bool text_widget_keeps(const input::KeyPress& kp, bool mac) {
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

} // namespace prism::ui
