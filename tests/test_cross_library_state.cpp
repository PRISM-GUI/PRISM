#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/core/transaction.hpp>
#include <prism/ui/widget_node.hpp>

#include "cross_library_state_helper.hpp"

#include <memory>

// The Python extension is built with hidden symbols, so its copy of a PRISM state type's
// type_info is private; these are the two directions state crosses that boundary in.
namespace {
using prism::ui::TabBarEditState;
using SharedTabState = std::shared_ptr<TabBarEditState>;

constexpr std::size_t missing = static_cast<std::size_t>(-1);

void add_ranges(TabBarEditState& state) {
    state.header_x_ranges = {{prism::core::X{1}, prism::core::X{2}},
                             {prism::core::X{3}, prism::core::X{4}}};
}
}

TEST_CASE("state written here is read by a hidden-visibility client") {
    prism::ui::WidgetNode node;
    add_ranges(node.get_or_create<TabBarEditState>());

    CHECK(helper_tab_range_count(node) == 2);
}

TEST_CASE("state written by a hidden-visibility client is read here") {
    prism::ui::WidgetNode node;
    helper_add_tab_range(node, 1, 2);

    CHECK(node.peek<TabBarEditState>().header_x_ranges.size() == 1);
}

TEST_CASE("shared_ptr state written here is read by a hidden-visibility client") {
    prism::ui::WidgetNode node;
    auto& state = node.get_or_create<SharedTabState>();
    state = std::make_shared<TabBarEditState>();
    add_ranges(*state);

    CHECK(helper_shared_tab_range_count(node) == 2);
}

TEST_CASE("shared_ptr state written by a hidden-visibility client is read here") {
    prism::ui::WidgetNode node;
    helper_add_shared_tab_range(node, 1, 2);

    auto* state = std::any_cast<SharedTabState>(&node.edit_state);
    REQUIRE(state != nullptr);
    REQUIRE(*state != nullptr);
    CHECK((*state)->header_x_ranges.size() == 1);
}

TEST_CASE("neither side invents a state the other did not write") {
    prism::ui::WidgetNode node;

    CHECK(node.edit_state.has_value() == false);
    CHECK(helper_shared_tab_range_count(node) == missing);
}

#ifndef _MSC_VER
TEST_CASE("a transaction opened here is the one a hidden-visibility client sees") {
    prism::TransactionGuard guard;

    CHECK(prism::core::transaction_active());
    CHECK(helper_in_transaction());
}
#endif
