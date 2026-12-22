#include <prism/backends/menu_rows.hpp>

#include <prism/ui/mnemonic.hpp>
#include <prism/ui/shortcut.hpp>

#include <utility>

namespace prism::backends {

namespace {

// AppKit's NSF1FunctionKey and its neighbours: private-use characters U+F700 and up.
std::string function_key(std::uint32_t code) {
    return {static_cast<char>(0xE0 | (code >> 12)), static_cast<char>(0x80 | ((code >> 6) & 0x3F)),
            static_cast<char>(0x80 | (code & 0x3F))};
}

constexpr std::pair<std::int32_t, std::uint32_t> special_keys[] = {
    {input::keys::up, 0xF700},       {input::keys::down, 0xF701},    {input::keys::left, 0xF702},
    {input::keys::right, 0xF703},    {input::keys::delete_, 0xF728}, {input::keys::home, 0xF729},
    {input::keys::end, 0xF72B},      {input::keys::page_up, 0xF72C}, {input::keys::page_down, 0xF72D},
};
constexpr std::uint32_t first_function_key = 0xF704;

// Hide, Minimize and Quit: every Mac app's. The app's own item keeps the key with Control, which
// PRISM takes as well as Command.
bool is_system_key(std::int32_t key, std::uint16_t mods) {
    return ui::shortcut_detail::normalized(mods) == input::mods::ctrl
        && (key == input::keys::h || key == input::keys::m || key == input::keys::q);
}

void add_shortcut(MenuRow& row, const ui::Shortcut& s) {
    if (s.then_key != 0) {   // AppKit has no two-key shortcuts: PRISM takes the keys, the title tells them
        row.title += " (" + ui::shortcut_text(s) + ")";
        return;
    }
    row.key = mac_key_equivalent(s.key);
    if (row.key.empty()) return;
    const auto mods = ui::shortcut_detail::normalized(s.mods);
    const bool main = (mods & input::mods::ctrl) != 0;
    row.control = main && is_system_key(s.key, s.mods);
    row.command = main && !row.control;
    row.shift = (mods & input::mods::shift) != 0;
    row.option = (mods & input::mods::alt) != 0;
}

void add_items(std::vector<MenuRow>& rows, const std::vector<ui::MenuItem>& items, int level, bool enabled,
               const input::MenuChoice& parent) {
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        auto choice = parent;
        choice.path.push_back(i);
        MenuRow row{.level = level, .title = ui::menu_text(item), .separator = item.separator,
                    .enabled = enabled && item.enabled, .checked = item.checked.value_or(false), .choice = choice};
        if (!item.separator) add_shortcut(row, item.shortcut);
        rows.push_back(std::move(row));
        if (!item.separator) add_items(rows, item.items, level + 1, enabled && item.enabled, choice);
    }
}

} // namespace

bool is_mac_system_press(const input::KeyPress& press) {
    return (press.mods & input::mods::ctrl) == 0 && is_system_key(press.key, press.mods);
}

std::string mac_key_equivalent(std::int32_t key) {
    if (key >= input::keys::f1 && key <= input::keys::f12)
        return function_key(first_function_key + static_cast<std::uint32_t>(key - input::keys::f1));
    for (auto [ours, code] : special_keys)
        if (ours == key) return function_key(code);
    return key > 0 && key < 0x7F ? std::string(1, static_cast<char>(key)) : std::string{};
}

std::vector<MenuRow> menu_rows(const std::vector<app::MenuBarMenu>& menus) {
    std::vector<MenuRow> rows;
    for (const auto& menu : menus) {
        const input::MenuChoice at{menu.id, {}};
        rows.push_back({.title = menu.title, .enabled = menu.enabled, .choice = at});
        add_items(rows, menu.items, 1, menu.enabled, at);
    }
    return rows;
}

} // namespace prism::backends
