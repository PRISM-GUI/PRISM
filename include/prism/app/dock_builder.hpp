#pragma once

// What a dock's tabs say, for the tests; the rest of docking is in src/app/dock_builder.cpp.

#include <prism/ui/delegate.hpp>
#include <prism/ui/dock.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace prism::app::dock_builder {
using namespace prism::ui;

// What the layout says of each of `names`: of its news, or the app's text for it.
std::vector<std::string> said_by(const DockLayout& layout, const std::vector<std::string>& names);

TabBar<> group_tabs(const DockLayout& fit, std::size_t active, const std::vector<std::string>& names);

} // namespace prism::app::dock_builder
