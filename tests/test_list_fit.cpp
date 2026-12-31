// vb.list(items).fit_rows(max) and TreeController::fit_rows: a list or tree as tall as its rows, up to a
// maximum, then it scrolls; with no rows it takes no room. Without it, it takes the room there is.
// WidgetTree::rect_of, where a widget was laid out, which a test reads that with.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/widget_tree.hpp>

#include <optional>
#include <string>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;

namespace {
std::optional<float> top_of(const SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return t->origin.y.raw();
    return std::nullopt;
}

struct Welcome {
    List<std::string> recent;
    Field<Label<>> below{Label<>{"BELOW"}};
    std::optional<std::size_t> fit;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            auto list = vb.list(recent);
            if (fit) std::move(list).fit_rows(*fit);
            vb.widget(below);
        });
    }
};

// Where the label under the list is, with `rows` rows in it.
float below_with(int rows, std::optional<std::size_t> fit) {
    Welcome m;
    m.fit = fit;
    for (int i = 0; i < rows; ++i) m.recent.push_back("row " + std::to_string(i));
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 600, 1);
    snap = tree.build_snapshot(400, 600, 2);
    const auto y = top_of(*snap, "BELOW");
    REQUIRE(y);
    return *y;
}

float row_height() {
    Welcome m;
    for (auto r : {"row 0", "row 1"}) m.recent.push_back(r);
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 600, 1);
    snap = tree.build_snapshot(400, 600, 2);
    return *top_of(*snap, "row 1") - *top_of(*snap, "row 0");
}
} // namespace

TEST_CASE("a list fitted to its rows is as tall as they are, up to its maximum, and takes no room without any") {
    const float row = row_height();
    REQUIRE(row > 0.f);
    const float two = below_with(2, 5);
    CHECK(below_with(5, 5) - two == doctest::Approx(3 * row));
    CHECK(below_with(10, 5) == doctest::Approx(below_with(5, 5)));   // then it scrolls
    CHECK(below_with(0, 5) <= two - 2 * row);                         // none: no room, not even the gap after it
    CHECK(below_with(2, std::nullopt) > 400.f);                       // without it: the room there is
}

namespace {
struct Flat {
    std::size_t root_count() const { return count; }
    TreeNodeId root_at(std::size_t i) const { return i + 1; }
    std::size_t child_count(TreeNodeId) const { return 0; }
    TreeNodeId child_at(TreeNodeId, std::size_t) const { return 0; }
    std::string label(TreeNodeId id) const { return "agent " + std::to_string(id); }
    bool has_children(TreeNodeId) const { return false; }
    std::vector<std::pair<std::string, std::string>> attributes(TreeNodeId) const { return {}; }
    std::size_t count = 0;
};

struct Agents {
    Flat data;
    TreeController agents{wrap_tree_storage(data)};
    Field<Label<>> below{Label<>{"BELOW"}};
    explicit Agents(std::size_t n) {
        data.count = n;
        agents.refresh();
        agents.fit_rows = 4;
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.tree(agents, /*detail=*/false);
            vb.widget(below);
        });
    }
};

float below_tree(std::size_t n) {
    Agents m{n};
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(400, 600, 1);
    snap = tree.build_snapshot(400, 600, 2);
    return *top_of(*snap, "BELOW");
}
} // namespace

TEST_CASE("a tree without a detail pane, fitted to its rows, follows its row count up to its maximum") {
    const float one = below_tree(1), two = below_tree(2);
    const float row = two - one;
    CHECK(row > 0.f);
    CHECK(below_tree(4) - one == doctest::Approx(3 * row));
    CHECK(below_tree(9) == doctest::Approx(below_tree(4)));   // its maximum, then it scrolls
    CHECK(below_tree(0) <= one - row);
    CHECK(one < 100.f);
}

TEST_CASE("rect_of says where the widget showing a field or a list was laid out, once rects are kept") {
    Welcome m;
    m.fit = 5;
    for (auto r : {"row 0", "row 1"}) m.recent.push_back(r);
    WidgetTree tree{m};
    CHECK_FALSE(tree.rect_of(&m.recent));   // not asked for: not kept
    tree.keep_rects(true);
    (void)tree.build_snapshot(400, 600, 1);
    (void)tree.build_snapshot(400, 600, 2);
    const auto list = tree.rect_of(&m.recent), below = tree.rect_of(&m.below);
    REQUIRE(list);
    REQUIRE(below);
    CHECK(list->extent.h.raw() == doctest::Approx(2 * row_height()));
    CHECK(below->origin.y.raw() >= list->origin.y.raw() + list->extent.h.raw());
    const float text_top = *top_of(*tree.build_snapshot(400, 600, 3), "BELOW");   // its text, inside it
    CHECK(text_top >= below->origin.y.raw());
    CHECK(text_top < below->origin.y.raw() + below->extent.h.raw());
    int elsewhere = 0;
    CHECK_FALSE(tree.rect_of(&elsewhere));
}
