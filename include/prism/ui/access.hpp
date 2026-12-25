#pragma once

#include <prism/core/types.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace prism::ui {

// What a widget is, for assistive technologies. The values are AccessKit's Role discriminants
// (accesskit 0.25, ARIA-derived), so a bridge converts with a static_cast.
enum class Role : std::uint8_t {
    Cell = 2, Label = 3, Image = 4, Link = 5, Row = 6, TreeItem = 9, GenericContainer = 14, CheckBox = 15,
    TextInput = 17, Button = 18, Pane = 20, ColumnHeader = 22, List = 24, Table = 25,
    MultilineTextInput = 31, PasswordInput = 40, Canvas = 51, ComboBox = 56, Dialog = 66, Group = 78,
    ProgressIndicator = 101, RadioGroup = 102, ScrollBar = 107, ScrollView = 108, Slider = 113,
    SpinButton = 114, Tab = 120, TabList = 121, TabPanel = 122, Tree = 129, Window = 133,
};

// What a widget says about itself: role, a human-readable name, and its value/state.
struct AccessInfo {
    Role role = Role::GenericContainer;
    std::string name{};    // empty: the tree falls back to the field's name
    std::string value{};   // text content or formatted value; never a password
    std::optional<double> numeric_value{}, min_value{}, max_value{}, step{};
    std::optional<bool> checked{}, selected{}, expanded{};
    std::optional<std::size_t> level{};                  // of a tree's item, from 1
    std::optional<std::size_t> row_index{}, row_count{};   // a row's place in the whole table or tree, from 0; how many it has
};

// A part of a widget that is not a widget of its own: a table's row and its cells, a link on a page.
struct AccessPart {
    AccessInfo info;
    core::Rect bounds{};   // in the widget
    std::vector<AccessPart> children{};
};

} // namespace prism::ui
