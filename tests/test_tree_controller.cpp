#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/tree.hpp>
#include <prism/input/input_event.hpp>

#include <numeric>
#include <vector>

namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}

namespace {
// root(1) -> {child(2), child(3)}; child(2) -> {grandchild(4)}
struct FixtureTree {
    size_t root_count() const { return 1; }
    prism::TreeNodeId root_at(size_t) const { return 1; }
    size_t child_count(prism::TreeNodeId id) const {
        if (id == 1) return 2;
        if (id == 2) return 1;
        return 0;
    }
    prism::TreeNodeId child_at(prism::TreeNodeId id, size_t i) const {
        if (id == 1) return i == 0 ? 2 : 3;
        if (id == 2) return 4;
        return 0;
    }
    std::string label(prism::TreeNodeId id) const { return "n" + std::to_string(id); }
    bool has_children(prism::TreeNodeId id) const { return id == 1 || id == 2; }
    std::vector<std::pair<std::string, std::string>> attributes(prism::TreeNodeId id) const {
        return {{"id", std::to_string(id)}};
    }
};
}

TEST_CASE("TreeController starts with only the root visible, collapsed") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    REQUIRE(ctrl.rows.size() == 1);
    CHECK(ctrl.rows[0].id == 1);
    CHECK(ctrl.rows[0].expanded == false);
    CHECK(ctrl.selected.get() == std::nullopt);
}

TEST_CASE("selecting an opened row fills the detail") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(1);
    ctrl.on_row_clicked(0, ctrl.rows[0]);

    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});
    REQUIRE(ctrl.rows.size() == 3); // root + its two children now visible
    CHECK(ctrl.rows[0].expanded == true);
    REQUIRE(ctrl.detail.get().has_value());
    CHECK(ctrl.detail.get()->label == "n1");
    CHECK(ctrl.detail.get()->attributes == std::vector<std::pair<std::string,std::string>>{{"id", "1"}});
}

TEST_CASE("a click on the arrow of an open row closes it again") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(1);
    ctrl.on_row_click(0, prism::MouseButton{prism::Point{prism::X{10}, prism::Y{5}}, 1, true, 0, 1}, prism::Width{300}, nullptr, true);
    REQUIRE(ctrl.rows.size() == 1);
    CHECK(ctrl.rows[0].expanded == false);
}

TEST_CASE("clicking a leaf row selects it without changing row count") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(1); // rows = [1, 2, 3]
    REQUIRE(ctrl.rows.size() == 3);
    ctrl.on_row_clicked(2, ctrl.rows[2]); // click leaf id 3
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{3});
    CHECK(ctrl.rows.size() == 3);
}

TEST_CASE("Down arrow moves selection to the next visible row and returns its index") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(1); // rows = [1, 2, 3]
    ctrl.selected.set(prism::TreeNodeId{1});

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::down, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 1);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{2});
}

TEST_CASE("Down arrow updates the per-row selected flag, not just ctrl.selected") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(1); // rows = [1, 2, 3]
    ctrl.on_row_clicked(0, ctrl.rows[0]);
    REQUIRE(ctrl.rows.size() == 3);
    CHECK(ctrl.rows[0].selected == true);
    CHECK(ctrl.rows[1].selected == false);
    CHECK(ctrl.rows[2].selected == false);

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::down, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 1);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{2});

    // The row highlight (row.selected) must follow the new selection, not stay stuck on the
    // previously selected row -- this is what Widget<TreeRow>::record actually reads to draw
    // the highlight (see `bool highlight = vs.hovered || row.selected;`).
    CHECK(ctrl.rows[0].selected == false);
    CHECK(ctrl.rows[1].selected == true);
    CHECK(ctrl.rows[2].selected == false);
}

TEST_CASE("Up arrow at the first row does not move selection and returns nullopt") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.selected.set(prism::TreeNodeId{1});

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::up, 0});
    CHECK_FALSE(idx.has_value());
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});
}

TEST_CASE("Right arrow expands a collapsed selected node without moving selection") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.selected.set(prism::TreeNodeId{1});

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::right, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 0);
    CHECK(ctrl.rows[0].expanded == true);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1}); // unchanged
}

TEST_CASE("Right arrow on an already-expanded node moves to its first child") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.selected.set(prism::TreeNodeId{1});
    ctrl.on_key(prism::KeyPress{prism::keys::right, 0}); // expand

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::right, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 1);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{2});
}

TEST_CASE("Left arrow collapses an expanded selected node without moving selection") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.selected.set(prism::TreeNodeId{1});
    ctrl.on_key(prism::KeyPress{prism::keys::right, 0}); // expand

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::left, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 0);
    CHECK(ctrl.rows[0].expanded == false);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});
}

TEST_CASE("Left arrow on a collapsed child moves selection to its parent") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.selected.set(prism::TreeNodeId{1});
    ctrl.on_key(prism::KeyPress{prism::keys::right, 0}); // expand root -> rows = [1, 2, 3]
    ctrl.selected.set(prism::TreeNodeId{3});             // select leaf child, no children of its own

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::left, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 0);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});
}

TEST_CASE("Enter activates the selected row instead of expanding it") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.double_click_activates = true;
    ctrl.selected.set(prism::TreeNodeId{1});
    std::vector<prism::TreeNodeId> opened;
    auto conn = ctrl.activated.connect([&](prism::TreeNodeId id) { opened.push_back(id); });

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::enter, 0});
    REQUIRE(idx.has_value());
    CHECK(*idx == 0);
    CHECK(opened == std::vector<prism::TreeNodeId>{1});
    CHECK(ctrl.rows.size() == 1);   // activation is not expansion
    CHECK(ctrl.rows[0].expanded == false);
}

TEST_CASE("Space on the selected row still expands it, and does not activate it") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.selected.set(prism::TreeNodeId{1});
    int opened = 0;
    auto conn = ctrl.activated.connect([&](prism::TreeNodeId) { ++opened; });

    auto idx = ctrl.on_key(prism::KeyPress{prism::keys::space, 0});
    REQUIRE(idx.has_value());
    CHECK(ctrl.rows.size() == 3);
    CHECK(opened == 0);
}

TEST_CASE("a double click activates a row, a single click only selects it") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.double_click_activates = true;
    std::vector<prism::TreeNodeId> opened;
    auto conn = ctrl.activated.connect([&](prism::TreeNodeId id) { opened.push_back(id); });

    ctrl.on_row_click(0, prism::MouseButton{prism::Point{prism::X{50}, prism::Y{5}}, 1, true, 0, 1}, prism::Width{300}, nullptr, true);
    CHECK(opened.empty());
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});

    ctrl.on_row_click(0, prism::MouseButton{prism::Point{prism::X{50}, prism::Y{5}}, 1, true, 0, 2}, prism::Width{300}, nullptr, true);
    CHECK(opened == std::vector<prism::TreeNodeId>{1});
}

TEST_CASE("on_key ignores non-KeyPress events") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    auto idx = ctrl.on_key(prism::MouseMove{});
    CHECK_FALSE(idx.has_value());
}

TEST_CASE("expand from code shows the children, and opens the ancestors too") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(2);
    CHECK(ctrl.is_expanded(1));
    CHECK(ctrl.is_expanded(2));
    REQUIRE(ctrl.rows.size() == 4); // n1, n2, n4, n3
    CHECK(ctrl.rows[2].id == 4);
}

TEST_CASE("expand pulls a lazy node's children once, like a click") {
    FixtureTree data;
    auto src = prism::wrap_tree_storage(data);
    int pulls = 0;
    auto count = src.child_count;
    src.child_count = [&, count](prism::TreeNodeId id) {
        if (id == 2) ++pulls;
        return count(id);
    };
    prism::TreeController ctrl(std::move(src));
    ctrl.expand(1);
    CHECK(pulls == 0);
    ctrl.expand(2);
    CHECK(pulls == 1);
    CHECK(ctrl.rows.size() == 4);
}

TEST_CASE("collapse hides the children; the state survives a refresh") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(2);
    ctrl.refresh();
    CHECK(ctrl.rows.size() == 4);
    ctrl.collapse(2);
    CHECK_FALSE(ctrl.is_expanded(2));
    CHECK(ctrl.rows.size() == 3);
}

TEST_CASE("expand of an unknown id does nothing") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(99);
    ctrl.collapse(99);
    CHECK_FALSE(ctrl.is_expanded(99));
    CHECK_FALSE(ctrl.is_expanded(1));
    CHECK(ctrl.rows.size() == 1);
}

TEST_CASE("expand of a leaf opens its ancestors, not the leaf") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(4);
    CHECK(ctrl.is_expanded(1));
    CHECK(ctrl.is_expanded(2));
    CHECK_FALSE(ctrl.is_expanded(4));
    CHECK(ctrl.rows.size() == 4);
}

TEST_CASE("expand on a source with a cycle ends instead of overflowing the stack") {
    prism::TreeSource src;
    src.root_count = [] { return size_t{1}; };
    src.root_at = [](size_t) { return prism::TreeNodeId{1}; };
    src.child_count = [](prism::TreeNodeId) { return size_t{1}; };
    src.child_at = [](prism::TreeNodeId id, size_t) { return id == 1 ? prism::TreeNodeId{2} : prism::TreeNodeId{1}; };
    src.label = [](prism::TreeNodeId id) { return std::to_string(id); };
    src.has_children = [](prism::TreeNodeId) { return true; };
    prism::TreeController ctrl(std::move(src));
    ctrl.expand(99);
    CHECK_FALSE(ctrl.is_expanded(99));
    CHECK_FALSE(ctrl.is_expanded(1));
}

TEST_CASE("expand of an unknown id stops pulling a huge source at a budget") {
    prism::TreeSource src;
    size_t pulls = 0;
    src.root_count = [] { return size_t{1}; };
    src.root_at = [](size_t) { return prism::TreeNodeId{1}; };
    src.child_count = [](prism::TreeNodeId id) { return id == 1 ? size_t{100000} : size_t{0}; };
    src.child_at = [&pulls](prism::TreeNodeId, size_t i) { ++pulls; return prism::TreeNodeId{i + 2}; };
    src.label = [](prism::TreeNodeId id) { return std::to_string(id); };
    src.has_children = [](prism::TreeNodeId id) { return id == 1; };
    prism::TreeController ctrl(std::move(src));
    pulls = 0;
    ctrl.expand(999999);
    CHECK(pulls <= 5000);
    CHECK_FALSE(ctrl.is_expanded(1));
}

namespace {
prism::MouseButton click_at(float x, uint8_t clicks = 1, uint16_t mods = 0) {
    return prism::MouseButton{prism::Point{prism::X{x}, prism::Y{5}}, 1, true, mods, clicks};
}
constexpr float on_label = 60.f;
constexpr float on_arrow = 10.f;   // root row: marker slot is [8, 22)
constexpr prism::Width row_w{300};
}

TEST_CASE("a plain click selects a row with children and does not open it") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.on_row_click(0, click_at(on_label), row_w, nullptr, true);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});
    CHECK(ctrl.rows.size() == 1);
    REQUIRE(ctrl.detail.get().has_value());
}

TEST_CASE("a click on the arrow opens the row and selects it") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.on_row_click(0, click_at(on_arrow), row_w, nullptr, true);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{1});
    CHECK(ctrl.rows.size() == 3);
    ctrl.on_row_click(0, click_at(on_arrow), row_w, nullptr, true);
    CHECK(ctrl.rows.size() == 1);
}

TEST_CASE("the second click of a double click on the arrow does not toggle again") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.on_row_click(0, click_at(on_arrow, 1), row_w, nullptr, true);
    ctrl.on_row_click(0, click_at(on_arrow, 2), row_w, nullptr, true);
    CHECK(ctrl.rows.size() == 3);
}

TEST_CASE("the arrow slot of a row without children is a plain click") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.expand(1);
    const float leaf_arrow = 8.f + 16.f + 2.f;
    ctrl.on_row_click(2, click_at(leaf_arrow), row_w, nullptr, true);
    CHECK(ctrl.selected.get() == std::optional<prism::TreeNodeId>{3});
    CHECK(ctrl.rows.size() == 3);
}

TEST_CASE("a double click opens a row with children") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.on_row_click(0, click_at(on_label, 1), row_w, nullptr, true);
    ctrl.on_row_click(0, click_at(on_label, 2), row_w, nullptr, true);
    CHECK(ctrl.rows.size() == 3);
}

TEST_CASE("a double click opens the row and activates it when double_click_activates") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.double_click_activates = true;
    std::vector<prism::TreeNodeId> opened;
    auto conn = ctrl.activated.connect([&](prism::TreeNodeId id) { opened.push_back(id); });
    ctrl.on_row_click(0, click_at(on_label, 1), row_w, nullptr, true);
    ctrl.on_row_click(0, click_at(on_label, 2), row_w, nullptr, true);
    CHECK(ctrl.rows.size() == 3);
    CHECK(opened == std::vector<prism::TreeNodeId>{1});
}

TEST_CASE("a double click on a renamable source renames and does not open") {
    FixtureTree data;
    auto src = prism::wrap_tree_storage(data);
    src.rename = [](prism::TreeNodeId, std::string_view) { return true; };
    prism::TreeController ctrl(src);
    ctrl.on_row_click(0, click_at(on_label, 1), row_w, nullptr, true);
    ctrl.on_row_click(0, click_at(on_label, 2), row_w, nullptr, true);
    CHECK(ctrl.renaming());
    CHECK(ctrl.rows.size() == 1);
}

TEST_CASE("Enter and Space still open and close the current row") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.on_row_click(0, click_at(on_label), row_w, nullptr, true);
    ctrl.on_key(prism::KeyPress{prism::keys::enter, 0});
    CHECK(ctrl.rows.size() == 3);
    ctrl.on_key(prism::KeyPress{prism::keys::space, 0});
    CHECK(ctrl.rows.size() == 1);
}

TEST_CASE("an expand from code right after a plain click stays open") {
    FixtureTree data;
    prism::TreeController ctrl(prism::wrap_tree_storage(data));
    ctrl.on_row_click(0, click_at(on_label), row_w, nullptr, true);
    ctrl.expand(1);
    CHECK(ctrl.rows.size() == 3);
}

TEST_CASE("many nodes open at once, with the rows read again one time") {
    constexpr std::size_t count = 2000;
    std::size_t labels = 0, roots = 0;
    prism::TreeSource source{
        .root_count = [] { return count; },
        .root_at = [&](std::size_t i) { ++roots; return prism::TreeNodeId(i); },
        .child_count = [](prism::TreeNodeId id) { return std::size_t(id < count ? 1 : 0); },
        .child_at = [](prism::TreeNodeId id, std::size_t) { return id + count; },
        .label = [&](prism::TreeNodeId) { ++labels; return std::string{"n"}; },
        .has_children = [](prism::TreeNodeId id) { return id < count; },
    };
    source.parent = [](prism::TreeNodeId id) { return id < count ? std::nullopt : std::optional{id - count}; };
    prism::TreeController ctrl{source};
    std::vector<prism::TreeNodeId> all(count);
    std::iota(all.begin(), all.end(), 0);
    all.push_back(99'999);   // unknown: left out
    labels = roots = 0;
    ctrl.expand_all(all);
    CHECK(ctrl.rows.size() == 2 * count);
    CHECK(labels == 2 * count);
    CHECK(roots <= 2 * count);
}
