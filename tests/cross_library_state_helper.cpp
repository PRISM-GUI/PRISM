#include "cross_library_state_helper.hpp"

#include <prism/core/transaction.hpp>
#include <prism/ui/widget_node.hpp>

#include <any>
#include <memory>

namespace {
using prism::ui::TabBarEditState;
using SharedTabState = std::shared_ptr<TabBarEditState>;

constexpr std::size_t missing = static_cast<std::size_t>(-1);
}

std::size_t helper_tab_range_count(const prism::ui::WidgetNode& node) {
    return node.peek<TabBarEditState>().header_x_ranges.size();
}

void helper_add_tab_range(prism::ui::WidgetNode& node, float x0, float x1) {
    node.get_or_create<TabBarEditState>().header_x_ranges.emplace_back(prism::core::X{x0},
                                                                      prism::core::X{x1});
}

std::size_t helper_shared_tab_range_count(const prism::ui::WidgetNode& node) {
    auto* state = std::any_cast<SharedTabState>(&node.edit_state);
    return state && *state ? (*state)->header_x_ranges.size() : missing;
}

void helper_add_shared_tab_range(prism::ui::WidgetNode& node, float x0, float x1) {
    auto& state = node.get_or_create<SharedTabState>();
    if (!state) state = std::make_shared<TabBarEditState>();
    state->header_x_ranges.emplace_back(prism::core::X{x0}, prism::core::X{x1});
}

bool helper_in_transaction() {
    return prism::core::transaction_active();
}
