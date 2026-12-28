#pragma once

#include <cstddef>
#include <memory>

namespace prism::ui {
struct WidgetNode;
struct TabBarEditState;
}

// Stands in for a client built with hidden symbols, like the Python extension: everything is
// hidden except the functions below.
#if defined(_WIN32)
#  define CROSS_LIBRARY_EXPORT __declspec(dllexport)
#else
#  define CROSS_LIBRARY_EXPORT __attribute__((visibility("default")))
#endif

// -1 when the state built here cannot be seen from there.
CROSS_LIBRARY_EXPORT std::size_t helper_tab_range_count(const prism::ui::WidgetNode& node);
CROSS_LIBRARY_EXPORT void helper_add_tab_range(prism::ui::WidgetNode& node, float x0, float x1);
CROSS_LIBRARY_EXPORT std::size_t helper_shared_tab_range_count(const prism::ui::WidgetNode& node);
CROSS_LIBRARY_EXPORT void helper_add_shared_tab_range(prism::ui::WidgetNode& node, float x0,
                                                      float x1);
CROSS_LIBRARY_EXPORT bool helper_in_transaction();
