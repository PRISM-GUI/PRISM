// ViewBuilder::when_empty: what a list, a table, a tree or a text says while it has nothing in it.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/access_tree.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/tree.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;

namespace {
struct Names {
    std::vector<std::string> rows;
    std::size_t column_count() const { return 1; }
    std::size_t row_count() const { return rows.size(); }
    std::string cell_text(std::size_t r, std::size_t) const { return rows[r]; }
    std::string_view header(std::size_t) const { return "Name"; }
};

struct Page {
    core::List<std::string> list;
    Names names;
    Field<int> table_changed{0};
    Field<std::string> filter{""};
    text::Document log;
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.list(list);
            vb.when_empty("no list row");
            vb.table(names).filter(filter).depends_on(table_changed);
            vb.when_empty("no table row");
            vb.log_view(log);
            vb.when_empty("no log line");
        });
    }
};

std::vector<std::string> words_on(WidgetTree& tree, int width = 400) {
    static std::uint64_t version = 0;
    const auto snap = tree.build_snapshot(width, 600, ++version);
    tree.clear_dirty();
    std::vector<std::string> out;
    for (const auto& list : snap->draw_lists)
        for (const auto& c : list->commands)
            if (const auto* t = std::get_if<TextCmd>(&c)) out.push_back(t->text);
    return out;
}
bool says(const std::vector<std::string>& words, std::string_view what) { return std::ranges::contains(words, what); }
} // namespace

TEST_CASE("what has nothing in it says its sentence, until something comes, and again once it left") {
    Page page;
    WidgetTree tree{page};
    auto words = words_on(tree);
    CHECK(says(words, "no list row"));
    CHECK(says(words, "no table row"));
    CHECK(says(words, "no log line"));

    page.list.push_back("one");
    page.names.rows = {"two"};
    page.table_changed.set(1);
    page.log.append(std::vector{text::AnsiLine{.text = "three", .spans = {}}});
    words = words_on(tree);
    CHECK_FALSE(says(words, "no list row"));
    CHECK_FALSE(says(words, "no table row"));
    CHECK_FALSE(says(words, "no log line"));
    CHECK(says(words, "one"));
    CHECK(says(words, "two"));

    page.list.erase(0);
    page.names.rows.clear();
    page.table_changed.set(2);
    words = words_on(tree);
    CHECK(says(words, "no list row"));
    CHECK(says(words, "no table row"));
}

TEST_CASE("a table whose filter hides every row says so, and not that it is empty") {
    Page page;
    page.names.rows = {"apple", "pear"};
    page.filter.set("zzz");
    WidgetTree tree{page};
    const auto words = words_on(tree);
    CHECK(says(words, "Nothing matches"));
    CHECK_FALSE(says(words, "no table row"));
}

TEST_CASE("a long sentence is wrapped") {
    struct Long {
        core::List<std::string> list;
        void view(WidgetTree::ViewBuilder& vb) {
            vb.list(list);
            vb.when_empty("No agent works here yet: the button above starts one in this folder");
        }
    } page;
    WidgetTree tree{page};
    CHECK(words_on(tree, 160).size() > 2);
}

TEST_CASE("a screen reader finds the sentence in the empty list") {
    Page page;
    WidgetTree tree{page};
    words_on(tree);
    const auto root = app::build_access_tree(tree);
    const auto list = std::ranges::find(root.children, Role::List, [](const app::AccessNode& n) { return n.info.role; });
    REQUIRE(list != root.children.end());
    REQUIRE(list->children.size() == 1);
    CHECK(list->children[0].info.name == "no list row");
}

TEST_CASE("the sentence of an empty code editor is beside the number of its line, not over it") {
    struct Code {
        text::Document doc;
        void view(WidgetTree::ViewBuilder& vb) {
            vb.code_editor(doc);
            vb.when_empty("nothing yet");
        }
    } page;
    WidgetTree tree{page};
    const auto snap = tree.build_snapshot(400, 300, 1);
    const TextCmd *number = nullptr, *words = nullptr;
    for (const auto& list : snap->draw_lists)
        for (const auto& c : list->commands)
            if (const auto* t = std::get_if<TextCmd>(&c)) (t->text == "1" ? number : words) = t;
    REQUIRE(number);
    REQUIRE(words);
    CHECK(words->text == "nothing yet");
    CHECK(words->origin.x.raw() > number->origin.x.raw() + 8.f);
}
