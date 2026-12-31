#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/tree.hpp>
#include <prism/core/field.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/input/input_event.hpp>
#include <prism/app/widget_tree.hpp>

namespace prism::core {} namespace prism::render {} namespace prism::input {}
namespace prism::ui {} namespace prism::app {} namespace prism::plot {}
namespace prism {
using namespace core; using namespace render; using namespace input;
using namespace ui; using namespace app; using namespace plot;
}

namespace {
prism::Theme test_theme;
prism::WidgetNode make_node() {
    prism::WidgetNode node;
    node.theme = &test_theme;
    return node;
}
}

TEST_CASE("Widget<TreeRow> renders the row's label") {
    prism::TreeRow row;
    row.label = "hello";
    prism::Field<prism::TreeRow> field{row};
    prism::DrawList dl;
    auto node = make_node();
    prism::Widget<prism::TreeRow>::record(dl, field, node);

    bool found = false;
    for (auto& cmd : dl.commands)
        if (auto* t = std::get_if<prism::TextCmd>(&cmd))
            if (t->text.find("hello") != std::string_view::npos) found = true;
    CHECK(found);
}

TEST_CASE("Widget<TreeRow> shows an expand marker only when has_children is true") {
    prism::TreeRow leaf;
    leaf.label = "leaf";
    leaf.has_children = false;
    prism::Field<prism::TreeRow> leaf_field{leaf};
    prism::DrawList leaf_dl;
    auto leaf_node = make_node();
    prism::Widget<prism::TreeRow>::record(leaf_dl, leaf_field, leaf_node);

    prism::TreeRow branch;
    branch.label = "branch";
    branch.has_children = true;
    branch.expanded = false;
    prism::Field<prism::TreeRow> branch_field{branch};
    prism::DrawList branch_dl;
    auto branch_node = make_node();
    prism::Widget<prism::TreeRow>::record(branch_dl, branch_field, branch_node);

    auto arrows = [](const prism::DrawList& dl) {
        return std::ranges::count_if(dl.commands, [](auto& cmd) { return std::holds_alternative<prism::Polyline>(cmd); });
    };
    CHECK(arrows(leaf_dl) == 0);
    CHECK(arrows(branch_dl) == 1);
}

TEST_CASE("Widget<std::optional<TreeDetail>> shows 'No selection' when empty") {
    prism::Field<std::optional<prism::TreeDetail>> field{std::nullopt};
    prism::DrawList dl;
    auto node = make_node();
    prism::Widget<std::optional<prism::TreeDetail>>::record(dl, field, node);

    bool found = false;
    for (auto& cmd : dl.commands)
        if (auto* t = std::get_if<prism::TextCmd>(&cmd))
            if (t->text.find("No selection") != std::string_view::npos) found = true;
    CHECK(found);
}

TEST_CASE("Widget<std::optional<TreeDetail>> renders label and attributes when set") {
    prism::TreeDetail detail;
    detail.label = "my-node";
    detail.attributes = {{"size", "42"}, {"kind", "file"}};
    prism::Field<std::optional<prism::TreeDetail>> field{detail};
    prism::DrawList dl;
    auto node = make_node();
    prism::Widget<std::optional<prism::TreeDetail>>::record(dl, field, node);

    auto has_text = [&dl](std::string_view needle) {
        for (auto& cmd : dl.commands)
            if (auto* t = std::get_if<prism::TextCmd>(&cmd))
                if (t->text.find(needle) != std::string_view::npos) return true;
        return false;
    };
    CHECK(has_text("my-node"));
    CHECK(has_text("size: 42"));
    CHECK(has_text("kind: file"));
}

TEST_CASE("Widget<TreeRow> draws the icon and the label separately, the label clear of the icon") {
    // Nerd Font icons ink wider than their advance; drawn in one string with the label, they
    // ran into it once the UI font's space got narrower than the mono font's.
    prism::TreeRow row;
    row.label = "examples";
    row.icon = "\xef\x81\xbb";
    row.has_children = true;
    prism::Field<prism::TreeRow> field{row};
    prism::DrawList dl;
    auto node = make_node();
    prism::Widget<prism::TreeRow>::record(dl, field, node);
    float icon_x = -1.f, label_x = -1.f;
    for (auto& cmd : dl.commands)
        if (auto* t = std::get_if<prism::TextCmd>(&cmd)) {
            if (t->text == row.icon) icon_x = t->origin.x.raw();
            if (t->text == "examples") label_x = t->origin.x.raw();
        }
    REQUIRE(icon_x >= 0.f);
    REQUIRE(label_x >= 0.f);
    CHECK(label_x - icon_x >= 1.5f * 13.f);   // a slot wide enough for the icon's ink
}

TEST_CASE("a tree row with an image icon draws it before its label") {
    auto dot = *prism::Image::from_rgba(2, 2, std::vector<std::uint8_t>(16, 255));
    prism::Field<prism::TreeRow> field{{.id = 1, .label = "file.txt", .icon = std::nullopt, .image = dot}};
    auto node = make_node();
    prism::DrawList dl;
    prism::Widget<prism::TreeRow>::record(dl, field, node);
    std::optional<prism::Rect> image;
    float label_x = -1.f;
    for (auto& cmd : dl.commands) {
        if (auto* im = std::get_if<prism::ImageCmd>(&cmd)) image = im->rect;
        if (auto* t = std::get_if<prism::TextCmd>(&cmd); t && t->text == "file.txt") label_x = t->origin.x.raw();
    }
    REQUIRE(image);
    CHECK(label_x >= image->origin.x.raw() + image->extent.w.raw());
}

TEST_CASE("a tree source with image(id) gives its rows images") {
    struct Files {
        std::shared_ptr<const prism::Image> icon = *prism::Image::from_rgba(1, 1, {255, 255, 255, 255});
        std::size_t root_count() const { return 1; }
        prism::TreeNodeId root_at(std::size_t) const { return 7; }
        std::size_t child_count(prism::TreeNodeId) const { return 0; }
        prism::TreeNodeId child_at(prism::TreeNodeId, std::size_t) const { return 0; }
        std::string label(prism::TreeNodeId) const { return "notes.md"; }
        bool has_children(prism::TreeNodeId) const { return false; }
        std::shared_ptr<const prism::Image> image(prism::TreeNodeId) const { return icon; }
    } files;
    prism::TreeController ctrl{prism::wrap_tree_storage(files)};
    REQUIRE(ctrl.rows.size() == 1);
    CHECK(ctrl.rows[0].image == files.icon);
}

namespace {
std::vector<prism::TextCmd> texts_of_row(prism::TreeRow row, float width) {
    prism::Field<prism::TreeRow> field{std::move(row)};
    prism::DrawList dl;
    auto node = make_node();
    node.canvas_bounds = prism::Rect{{}, prism::Size{prism::Width{width}, prism::Height{22.f}}};
    prism::Widget<prism::TreeRow>::record(dl, field, node);
    std::vector<prism::TextCmd> out;
    for (auto& cmd : dl.commands)
        if (auto* t = std::get_if<prism::TextCmd>(&cmd)) out.push_back(*t);
    return out;
}
}

TEST_CASE("a row draws its note dimmed after the label, and its icon in the tone's colour") {
    const auto texts = texts_of_row({.label = "app.py", .icon = "M", .tone = prism::Tone::modified, .note = "src"}, 400.f);
    REQUIRE(texts.size() == 3);
    CHECK(texts[0].color == test_theme.line_modified);
    CHECK(texts[1].text == "app.py");
    CHECK(texts[1].color == test_theme.text);
    CHECK(texts[2].text == "src");
    CHECK(texts[2].color == test_theme.text_muted);
    CHECK(texts[2].origin.x > texts[1].origin.x);
}

TEST_CASE("a label too long for the row ends in an ellipsis, and its note goes first") {
    const auto texts = texts_of_row({.label = "a_rather_long_name.py", .note = "src"}, 140.f);
    REQUIRE(texts.size() == 1);
    CHECK(texts[0].text.ends_with("\u2026"));
    CHECK(texts[0].text.starts_with("a_rather"));
}

TEST_CASE("only a row that cuts its words has them for a tooltip") {
    using Rows = prism::Widget<prism::TreeRow>;
    const prism::TreeRow row{.label = "a_rather_long_name.py", .icon = "M", .note = "src"};
    CHECK(Rows::cut_words(row, prism::Width{600.f}, test_theme).empty());
    CHECK(Rows::cut_words(row, prism::Width{140.f}, test_theme) == "a_rather_long_name.py\nsrc");
}

TEST_CASE("a row's label in its own tone and in bold, from the source") {
    struct Agents {
        std::size_t root_count() const { return 2; }
        prism::TreeNodeId root_at(std::size_t i) const { return i + 1; }
        std::size_t child_count(prism::TreeNodeId) const { return 0; }
        prism::TreeNodeId child_at(prism::TreeNodeId, std::size_t) const { return 0; }
        std::string label(prism::TreeNodeId id) const { return id == 1 ? "manager" : "worker"; }
        bool has_children(prism::TreeNodeId) const { return false; }
        prism::Tone label_tone(prism::TreeNodeId id) const { return id == 1 ? prism::Tone::info : prism::Tone::normal; }
        bool bold(prism::TreeNodeId id) const { return id == 1; }
    } agents;
    prism::TreeController ctrl{prism::wrap_tree_storage(agents)};
    REQUIRE(ctrl.rows.size() == 2);
    const auto manager = texts_of_row(ctrl.rows[0], 400.f);
    REQUIRE(manager.size() == 1);
    CHECK(manager[0].color == test_theme.info);
    CHECK(manager[0].font.bold);
    const auto worker = texts_of_row(ctrl.rows[1], 400.f);
    CHECK(worker[0].color == test_theme.text);
    CHECK_FALSE(worker[0].font.bold);
}
