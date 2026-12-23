// The rows the macOS menu bar is built from (backends/menu_rows.hpp).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/backends/menu_rows.hpp>

using namespace prism;
using namespace prism::input;
using prism::backends::mac_key_equivalent;
using prism::backends::menu_rows;

TEST_CASE("menus become rows: titles without their &, levels, choices") {
    const auto rows = menu_rows({{.id = 7, .title = "View", .items = {
        {.text = "&Wrap", .checked = true},
        {.separator = true},
        {.text = "More", .items = {{.text = "Deep", .enabled = false}}},
    }}});
    REQUIRE(rows.size() == 5);
    CHECK((rows[0].level == 0 && rows[0].title == "View"));
    CHECK((rows[1].level == 1 && rows[1].title == "Wrap" && rows[1].checked));
    CHECK(rows[2].separator);
    CHECK((rows[4].level == 2 && !rows[4].enabled));
    CHECK(rows[4].choice.menu == 7);
    CHECK(rows[4].choice.path == std::vector<std::size_t>{2, 0});
}

TEST_CASE("a greyed menu greys its items") {
    const auto rows = menu_rows({{.id = 1, .title = "File", .items = {{.text = "Save"}}, .enabled = false}});
    CHECK_FALSE(rows[1].enabled);
}

TEST_CASE("Ctrl shows as Command, except on the system's own keys") {
    const auto rows = menu_rows({{.id = 1, .title = "Edit", .items = {
        {.text = "Save as", .shortcut = {keys::s, mods::ctrl | mods::shift}},
        {.text = "Replace", .shortcut = {keys::h, mods::ctrl}},
        {.text = "Run", .shortcut = {keys::f5, 0}},
        {.text = "Plain"},
    }}});
    CHECK((rows[1].key == "s" && rows[1].command && rows[1].shift && !rows[1].control));
    CHECK((rows[2].key == "h" && rows[2].control && !rows[2].command));
    CHECK((rows[3].key == "\xEF\x9C\x88" && !rows[3].command));   // U+F708, NSF5FunctionKey
    CHECK(rows[4].key.empty());
    const auto two = menu_rows({{.id = 1, .title = "Edit", .items = {{.text = "Keys", .shortcut = {keys::k, mods::ctrl, keys::s, mods::ctrl}}}}});
    CHECK((two[1].key.empty() && two[1].title == "Keys (" + prism::ui::shortcut_text({keys::k, mods::ctrl, keys::s, mods::ctrl}) + ")"));   // the system has no two-key shortcuts
    CHECK(mac_key_equivalent(keys::up) == "\xEF\x9C\x80");
    CHECK(mac_key_equivalent(keys::enter) == "\r");
}

TEST_CASE("Command+H is the system's, Control+H the app's") {
    using prism::backends::is_mac_system_press;
    CHECK(is_mac_system_press({keys::h, 0x0400}));            // left Command
    CHECK_FALSE(is_mac_system_press({keys::h, 0x0040}));      // left Control
    CHECK_FALSE(is_mac_system_press({keys::h, 0x0403}));      // with Shift
    CHECK_FALSE(is_mac_system_press({keys::s, 0x0400}));
}
