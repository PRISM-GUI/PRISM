// A tree's filter keeps the rows whose label holds every typed word (ignoring case) and the
// folders holding them, opened; a matching folder shows closed and opens as usual.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/widget_tree.hpp>

#include <map>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;

namespace {

// proj(1) -> {src(2) -> {main.cpp(3), util.cpp(4)}, docs(5) -> {guide.md(6)}, README.md(7)}
struct Files {
    std::map<TreeNodeId, std::vector<TreeNodeId>> children{{1, {2, 5, 7}}, {2, {3, 4}}, {5, {6}}};
    std::map<TreeNodeId, std::string> names{{1, "proj"}, {2, "src"}, {3, "main.cpp"}, {4, "util.cpp"},
                                            {5, "docs"}, {6, "guide.md"}, {7, "README.md"}};
    size_t root_count() const { return 1; }
    TreeNodeId root_at(size_t) const { return 1; }
    size_t child_count(TreeNodeId id) const { return children.contains(id) ? children.at(id).size() : 0; }
    TreeNodeId child_at(TreeNodeId id, size_t i) const { return children.at(id)[i]; }
    std::string label(TreeNodeId id) const { return names.at(id); }
    bool has_children(TreeNodeId id) const { return children.contains(id); }
};

std::vector<std::string> labels(const TreeController& c) {
    std::vector<std::string> out;
    for (size_t i = 0; i < c.rows.size(); ++i) out.push_back(c.rows[i].label);
    return out;
}

void type_filter(TreeController& c, std::string text) {
    auto box = c.filter.get();
    box.value = std::move(text);
    c.filter.set(box);
}

using Labels = std::vector<std::string>;

} // namespace

TEST_CASE("a filter keeps the matching rows and the folders holding them, opened") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "main");

    CHECK(labels(c) == Labels{"proj", "src", "main.cpp"});
    CHECK(c.rows[0].expanded);
    CHECK(c.rows[1].expanded);
}

TEST_CASE("every word of the filter must be in the label, in any case") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "CPP util");

    CHECK(labels(c) == Labels{"proj", "src", "util.cpp"});
}

TEST_CASE("a matching folder shows closed and opens to all its children") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "docs");

    REQUIRE(labels(c) == Labels{"proj", "docs"});
    CHECK_FALSE(c.rows[1].expanded);

    c.expand(c.rows[1].id);
    CHECK(labels(c) == Labels{"proj", "docs", "guide.md"});
}

TEST_CASE("clearing the filter brings the rows back as they were") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "main");
    type_filter(c, "  ");

    CHECK(labels(c) == Labels{"proj"});
}

TEST_CASE("no match leaves no row") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "nothing");

    CHECK(c.rows.size() == 0);
}

namespace {
struct Filtered {
    Files files;
    TreeController ctrl{wrap_tree_storage(files)};
    void view(WidgetTree::ViewBuilder& vb) { vb.tree(ctrl, false, true); }
};

bool shows(const SceneSnapshot& s, std::string_view text) {
    for (auto& dl : s.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
    return false;
}
} // namespace

TEST_CASE("vb.tree with a filter shows the box above the rows") {
    Filtered model;
    WidgetTree tree{model};
    static_cast<void>(tree.build_snapshot(400, 300, 1));
    tree.clear_dirty();
    auto snap = tree.build_snapshot(400, 300, 2);

    CHECK(shows(*snap, "Filter"));
    CHECK(shows(*snap, "proj"));
}

TEST_CASE("a fuzzy filter keeps the rows holding the letters in order, and their folders") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "mcpp");
    CHECK(c.rows.size() == 0);

    c.filter_fuzzy.set(true);
    CHECK(labels(c) == Labels{"proj", "src", "main.cpp"});
    CHECK(c.rows[1].expanded);

    c.filter_fuzzy.set(false);
    CHECK(c.rows.size() == 0);
}

TEST_CASE("the tree's ~ button flips the fuzzy filter") {
    Files files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "mcpp");
    auto button = c.fuzzy_button.get();
    CHECK(button.checked == std::optional<bool>{false});
    Widget<Button>::press(c.fuzzy_button);
    CHECK(c.filter_fuzzy.get());
    CHECK(labels(c) == Labels{"proj", "src", "main.cpp"});
    c.filter_fuzzy.set(false);
    CHECK(c.fuzzy_button.get().checked == std::optional<bool>{false});
}

TEST_CASE("vb.tree with a filter shows the ~ button") {
    Filtered model;
    WidgetTree tree{model};
    static_cast<void>(tree.build_snapshot(400, 300, 1));
    tree.clear_dirty();
    auto snap = tree.build_snapshot(400, 300, 2);
    CHECK(shows(*snap, "~"));
}
