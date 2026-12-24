// A tree's filter keeps the rows whose label holds every typed word (ignoring case) and the
// folders holding them, opened; a matching folder shows closed and opens as usual.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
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

TEST_CASE("the tree's Fuzzy button flips the fuzzy filter") {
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

namespace {
WidgetNode* find_filter_box(WidgetNode& node) {
    if (node.access && node.access().role == Role::TextInput) return &node;
    for (auto& c : node.children)
        if (auto* f = find_filter_box(c)) return f;
    return nullptr;
}
std::vector<Color> fills(const SceneSnapshot& s) {
    std::vector<Color> out;
    for (auto& dl : s.draw_lists)
        for (auto& c : dl->commands) {
            if (auto* f = std::get_if<FilledRect>(&c)) out.push_back(f->color);
            if (auto* r = std::get_if<RoundedRect>(&c)) out.push_back(r->color);
        }
    return out;
}
} // namespace

TEST_CASE("Alt+Z in the tree's filter box flips the fuzzy filter") {
    Filtered model;
    WidgetTree tree{model};
    static_cast<void>(tree.build_snapshot(400, 300, 1));
    auto* box = find_filter_box(tree.root());
    REQUIRE(box);
    type_filter(model.ctrl, "mcpp");
    CHECK(model.ctrl.rows.size() == 0);
    tree.dispatch(box->id, input::KeyPress{input::keys::z, input::mods::alt});
    CHECK(model.ctrl.filter_fuzzy.get());
    CHECK(labels(model.ctrl) == Labels{"proj", "src", "main.cpp"});
    tree.dispatch(box->id, input::KeyPress{input::keys::z, input::mods::alt});
    CHECK_FALSE(model.ctrl.filter_fuzzy.get());
}

TEST_CASE("the character Option+Z types on a Mac is dropped after the toggle keeps the key") {
    Filtered model;
    WidgetTree tree{model};
    auto snap = tree.build_snapshot(400, 300, 1);
    auto* box = find_filter_box(tree.root());
    REQUIRE(box);
    tree.set_focused(box->id);
    type_filter(model.ctrl, "main");
    app::widget_detail::route_event(tree, snap.get(), input::KeyPress{input::keys::z, input::mods::alt});
    app::widget_detail::route_event(tree, snap.get(), input::TextInput{"\xCE\xA9"});
    CHECK(model.ctrl.filter_fuzzy.get());
    CHECK(model.ctrl.filter.get().value == "main");
}

TEST_CASE("the tree's Fuzzy button is drawn differently while fuzzy is on") {
    Filtered model;
    WidgetTree tree{model};
    type_filter(model.ctrl, "main");
    static_cast<void>(tree.build_snapshot(400, 300, 1));
    tree.clear_dirty();
    const auto off = fills(*tree.build_snapshot(400, 300, 2));
    model.ctrl.filter_fuzzy.set(true);
    const auto on = fills(*tree.build_snapshot(400, 300, 3));
    CHECK(on != off);
}

TEST_CASE("the Fuzzy button shows once the box has text, or while fuzzy is on") {
    Filtered model;
    WidgetTree tree{model};
    CHECK_FALSE(shows(*tree.build_snapshot(400, 300, 1), "Fuzzy"));
    type_filter(model.ctrl, "main");
    CHECK(shows(*tree.build_snapshot(400, 300, 2), "Fuzzy"));
    type_filter(model.ctrl, "");
    CHECK_FALSE(shows(*tree.build_snapshot(400, 300, 3), "Fuzzy"));
    model.ctrl.filter_fuzzy.set(true);
    CHECK(shows(*tree.build_snapshot(400, 300, 4), "Fuzzy"));
}

namespace {
struct Noted : Files {
    std::string note(TreeNodeId id) const { return id == 3 ? "src/app" : ""; }
    Tone tone(TreeNodeId id) const { return id == 3 ? Tone::modified : Tone::normal; }
};
}

TEST_CASE("a row's note is filtered on like its label, and reaches the row with its tone") {
    Noted files;
    TreeController c(wrap_tree_storage(files));
    type_filter(c, "app main");
    CHECK(labels(c) == Labels{"proj", "src", "main.cpp"});
    CHECK(c.rows[2].note == "src/app");
    CHECK(c.rows[2].tone == Tone::modified);
}

TEST_CASE("a filter's words match accented letters in any case") {
    const auto words = ui::filter_match::filter_words("Été");
    CHECK(ui::filter_match::holds_words("Rapport d'ÉTÉ", words));
    CHECK_FALSE(ui::filter_match::holds_words("Rapport d'ETE", words));
}
