#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/access_tree.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/core/field.hpp>
#include <prism/text/document.hpp>
#include <prism/ui/tree.hpp>

#include <algorithm>
#include <string>
#include <vector>
namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}

using prism::ui::Role;

// The role table, pinned at compile time. Values mirror AccessKit's Role discriminants.
static_assert(prism::ui::access_role_of<prism::Button>() == Role::Button);
static_assert(prism::ui::access_role_of<prism::Checkbox>() == Role::CheckBox);
static_assert(prism::ui::access_role_of<bool>() == Role::CheckBox);
static_assert(prism::ui::access_role_of<prism::Slider<>>() == Role::Slider);
static_assert(prism::ui::access_role_of<prism::TextField<>>() == Role::TextInput);
static_assert(prism::ui::access_role_of<prism::Password<>>() == Role::PasswordInput);
static_assert(prism::ui::access_role_of<prism::TextArea<>>() == Role::MultilineTextInput);
static_assert(prism::ui::access_role_of<prism::Label<>>() == Role::Label);
static_assert(prism::ui::access_role_of<int>() == Role::SpinButton);            // a plain number edits as a spin box
static_assert(prism::ui::access_role_of<double>() == Role::SpinButton);
static_assert(prism::ui::access_role_of<std::string>() == Role::TextInput);     // a plain string edits as a text field
static_assert(prism::ui::access_role_of<prism::TabBar<>>() == Role::TabList);
static_assert(static_cast<int>(Role::Button) == 18 && static_cast<int>(Role::Slider) == 113);

TEST_CASE("widgets describe their name, value and state") {
    prism::Field<prism::Button> save{{"Save"}};
    CHECK(prism::ui::access_info(save).name == "Save");

    prism::Field<prism::Checkbox> mute{{.checked = true, .label = "Mute"}};
    auto m = prism::ui::access_info(mute);
    CHECK(m.name == "Mute");
    CHECK(m.checked == std::optional<bool>{true});

    prism::Field<prism::Slider<>> vol{{.value = 0.25, .min = 0.0, .max = 1.0, .step = 0.05}};
    auto v = prism::ui::access_info(vol);
    CHECK(v.numeric_value == std::optional<double>{0.25});
    CHECK(v.min_value == std::optional<double>{0.0});
    CHECK(v.max_value == std::optional<double>{1.0});

    prism::Field<prism::TextField<>> text{{.value = "hello"}};
    CHECK(prism::ui::access_info(text).value == "hello");

    prism::Field<int> count{42};
    CHECK(prism::ui::access_info(count).value == "42");
}

TEST_CASE("a password field never exposes its text") {
    prism::Field<prism::Password<>> pw{{.value = "hunter2"}};
    auto info = prism::ui::access_info(pw);
    CHECK(info.role == Role::PasswordInput);
    CHECK(info.value.empty());
}

namespace {
struct Form {
    prism::Field<prism::TextField<>> user{{.value = "ada"}};
    prism::Field<prism::Checkbox> remember{{.checked = false, .label = "Remember me"}};
    prism::Field<prism::Button> login{{"Log in"}};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.vstack(user, remember, login); }
};
}

TEST_CASE("the accessibility tree lists the widgets, without layout-only containers") {
    Form form;
    prism::WidgetTree tree(form);
    tree.set_focused(tree.leaf_ids()[2]);
    auto root = prism::app::build_access_tree(tree);
    REQUIRE(root.children.size() == 3);   // the vstack itself is not a node
    CHECK(root.children[0].info.role == Role::TextInput);
    CHECK(root.children[0].info.value == "ada");
    CHECK(root.children[1].info.name == "Remember me");
    CHECK(root.children[2].info.role == Role::Button);
    CHECK(root.children[2].focused);
    CHECK_FALSE(root.children[0].focused);
#if __cpp_impl_reflection
    CHECK(root.children[0].info.name == "user");   // the reflected member name, in any build
#endif
}

TEST_CASE("a widget that is no container keeps what it holds, right after it") {
    prism::ui::WidgetNode page;
    page.id = 1;
    page.access = [] { return prism::ui::AccessInfo{.role = Role::ScrollView, .name = "Files"}; };
    page.children.emplace_back();
    page.children[0].id = 2;
    page.children[0].access = [] { return prism::ui::AccessInfo{.role = Role::Button, .name = "Save"}; };
    std::vector<prism::AccessNode> found;
    prism::app::access_detail::collect(page, 0, found);
    REQUIRE(found.size() == 2);
    CHECK(found[0].info.name == "Files");
    CHECK(found[1].info.role == Role::Button);
}

TEST_CASE("a picture is an image and a link a link") {
    static_assert(prism::ui::access_role_of<prism::Picture>() == Role::Image);
    static_assert(prism::ui::access_role_of<prism::Link>() == Role::Link);
}

namespace {
struct Pages {
    prism::Field<prism::Button> above{{"Above"}};
    prism::Field<prism::TabBar<>> tabs{};
    prism::Field<prism::Button> on_page{{"On the page"}};
    void view(prism::WidgetTree::ViewBuilder& vb) {
        vb.widget(above);
        vb.tabs(tabs, [&] { vb.tab("One", [&](prism::WidgetTree::ViewBuilder& page) { page.widget(on_page); }); });
    }
};
}

TEST_CASE("each node says where it is, and a tab's page holds its widgets") {
    Pages pages;
    prism::WidgetTree tree(pages);
    (void)tree.build_snapshot(400, 300, 1);
    const auto root = prism::app::build_access_tree(tree);
    CHECK(root.bounds.extent.w.raw() == 400.f);
    REQUIRE(root.children.size() == 2);
    const auto &above = root.children[0], &panel = root.children[1];
    CHECK(above.bounds.extent.h.raw() > 0.f);
    CHECK(panel.info.role == Role::TabPanel);
    CHECK(panel.bounds.origin.y.raw() >= above.bounds.extent.h.raw());
    CHECK(panel.bounds.extent.w.raw() == 400.f);
    REQUIRE(panel.children.size() == 2);   // the bar, the button
    CHECK(panel.children[0].info.role == Role::TabList);
    CHECK(panel.children[1].info.name == "On the page");
    CHECK(panel.children[1].bounds.origin.y.raw() > panel.bounds.origin.y.raw());
}

namespace {
struct Songs {
    std::vector<std::string> name = {"b", "c", "a"};
    size_t column_count() const { return 2; }
    size_t row_count() const { return 200; }
    std::string_view header(size_t c) const { return c == 0 ? "Name" : "Place"; }
    std::string cell_text(size_t r, size_t c) const { return c == 0 ? (r < 3 ? name[r] : "z") : std::to_string(r); }
};
struct Listed {
    Songs songs;
    prism::Field<std::vector<size_t>> picked{{2}};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.table(songs).sort(0).selection(picked); }
};
struct Folders {
    prism::TreeController files{prism::TreeSource{
        .root_count = [] { return size_t{1}; },
        .root_at = [](size_t) { return prism::TreeNodeId{1}; },
        .child_count = [](prism::TreeNodeId id) { return size_t{id == 1 ? 2u : 0u}; },
        .child_at = [](prism::TreeNodeId, size_t i) { return prism::TreeNodeId{i + 2}; },
        .label = [](prism::TreeNodeId id) { return "node " + std::to_string(id); },
        .has_children = [](prism::TreeNodeId id) { return id == 1; }}};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.tree(files); }
};
struct Page {
    prism::text::Document text{std::vector{
        prism::text::Block{.text = "see the manual now", .spans = {{8, 14, prism::text::Style::link, "https://example.org"}}},
        prism::text::Block{.text = "def f():"}, prism::text::Block{.text = "    1"}, prism::text::Block{.text = "    2"},
        prism::text::Block{.text = "end"}}};
    void view(prism::WidgetTree::ViewBuilder& vb) { vb.text_view(text); }
};
const prism::AccessNode* first_of(const prism::AccessNode& n, Role role) {
    if (n.info.role == role) return &n;
    for (const auto& c : n.children)
        if (const auto* found = first_of(c, role)) return found;
    return nullptr;
}
}

TEST_CASE("a table has its titles, and its rows in sight with their cells") {
    Listed model;
    prism::WidgetTree tree(model);
    (void)tree.build_snapshot(400, 300, 1);
    const auto root = prism::app::build_access_tree(tree);
    const auto* table = first_of(root, Role::Table);
    REQUIRE(table);
    CHECK(table->children.size() < 20);
    REQUIRE(table->children.size() > 4);
    CHECK(table->children[0].children[1].info.role == Role::ColumnHeader);
    CHECK(table->children[0].children[1].info.name == "Place");
    const auto& first = table->children[1];   // sorted by name: "a", the third of the source
    CHECK(first.info.role == Role::Row);
    CHECK(first.info.row_index == std::optional<size_t>{0});
    CHECK(first.info.selected == std::optional{true});
    REQUIRE(first.children.size() == 2);
    CHECK(first.children[0].info.name == "a");
    CHECK(first.children[1].info.name == "2");
    CHECK(first.children[1].bounds.origin.x > first.children[0].bounds.origin.x);
    CHECK(first.bounds.origin.y > table->children[0].bounds.origin.y);
}

TEST_CASE("a tree is one, of items with their level and whether they are open") {
    Folders model;
    model.files.expand(1);
    prism::WidgetTree tree(model);
    (void)tree.build_snapshot(400, 300, 1);
    const auto root = prism::app::build_access_tree(tree);
    const auto* files = first_of(root, Role::Tree);
    REQUIRE(files);
    CHECK(files->info.row_count == std::optional<size_t>{3});
    REQUIRE(files->children.size() == 3);
    CHECK(files->children[0].info.expanded == std::optional{true});
    CHECK(files->children[1].info.name == "node 2");
    CHECK(files->children[1].info.level == std::optional<size_t>{2});
    CHECK(files->children[1].info.row_index == std::optional<size_t>{1});
}

TEST_CASE("a page has its links, and a folded line says what it hides") {
    Page model;
    model.text.set_sections({{1, 2, true}});
    prism::WidgetTree tree(model);
    (void)tree.build_snapshot(400, 300, 1);
    const auto root = prism::app::build_access_tree(tree);
    const auto* link = first_of(root, Role::Link);
    REQUIRE(link);
    CHECK(link->info.name == "manual");
    CHECK(link->info.value == "https://example.org");
    CHECK(link->bounds.extent.w.raw() > 10.f);
    CHECK(link->bounds.origin.x.raw() > 20.f);
    const auto* line = first_of(root, Role::Button);
    REQUIRE(line);
    CHECK(line->info.name == "def f():");
    CHECK(line->info.value == "2 lines hidden");
    CHECK(line->info.expanded == std::optional{false});
    CHECK(line->bounds.origin.y > link->bounds.origin.y);
}
