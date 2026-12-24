// Table cells that hold a checkbox (TableSource::cell_check; a click toggles it through
// set_cell) or an icon before their text (TableSource::cell_image).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

#include <string>
#include <vector>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
// Name and a "done" box; the box column is first.
struct Todo {
    std::vector<std::string> names{"wash", "cook"};
    std::vector<bool> done{false, true};
    std::shared_ptr<const Image> dot = *Image::from_rgba(1, 1, {255, 0, 0, 255});
    size_t column_count() const { return 2; }
    size_t row_count() const { return names.size(); }
    std::string cell_text(size_t r, size_t c) const { return c == 0 ? (done[r] ? "true" : "false") : names[r]; }
    std::string_view header(size_t c) const { return c == 0 ? "Done" : "Task"; }
    std::optional<bool> cell_check(size_t r, size_t c) const { return c == 0 ? std::optional<bool>{done[r]} : std::nullopt; }
    std::shared_ptr<const Image> cell_image(size_t, size_t c) const { return c == 1 ? dot : nullptr; }
    bool set_cell(size_t r, size_t c, std::string_view t) {
        if (c == 0) done[r] = t == "true";
        else names[r] = std::string(t);
        return true;
    }
};

struct Page {
    Todo todo;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(todo); }
};

struct Fixture {
    Page p;
    WidgetTree tree{p};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(400, 300, 1);
    uint64_t v = 1;
    TableState& ts() {
        auto find = [](auto& self, WidgetNode& n) -> WidgetNode* {
            if (n.layout_kind == LayoutKind::Table) return &n;
            for (auto& c : n.children)
                if (auto* t = self(self, c)) return t;
            return nullptr;
        };
        return **std::any_cast<std::shared_ptr<TableState>>(&find(find, tree.root())->edit_state);
    }
    float row_y(size_t r) { return ts().row_height.raw() * (static_cast<float>(r) + 1.5f); }
    float box_x() { return column_edges(ts())[0] + 12.f; }   // the box: 4 to 20 px into the cell
    void frame() { snap = tree.build_snapshot(400, 300, ++v); }
    void click(float x, float y, uint8_t clicks = 1) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true, 0, clicks});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false, 0, clicks});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
    template <typename Cmd>
    std::size_t count() const {
        std::size_t n = 0;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands) n += std::holds_alternative<Cmd>(c);
        return n;
    }
    bool shows(std::string_view text) const {
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return true;
        return false;
    }
};
}

TEST_CASE("a check cell draws a box, not its text; an image cell draws its icon") {
    Fixture f;
    CHECK_FALSE(f.shows("false"));
    CHECK(f.shows("\xe2\x9c\x93"));            // the tick in the checked row's box
    CHECK(f.count<ImageCmd>() == 2);          // one icon per task
    CHECK(f.shows("wash"));
}

TEST_CASE("a click on a box toggles it through set_cell; each click of a double-click counts") {
    Fixture f;
    f.click(f.box_x(), f.row_y(0));
    CHECK(f.p.todo.done[0]);
    f.click(f.box_x(), f.row_y(1), 2);        // the second click of a double-click
    CHECK_FALSE(f.p.todo.done[1]);
    CHECK_FALSE(f.ts().editing);              // never a text editor on a box
}

TEST_CASE("Space flips the box of the current row") {
    Fixture f;
    f.key(keys::space);                       // no current row yet
    CHECK(f.p.todo.done == std::vector<bool>{false, true});
    f.click(300, f.row_y(0));
    f.key(keys::space);
    CHECK(f.p.todo.done == std::vector<bool>{true, true});
    f.key(keys::down);
    f.key(keys::space);
    CHECK(f.p.todo.done == std::vector<bool>{true, false});
    CHECK_FALSE(f.ts().editing);
}

TEST_CASE("F2 and Tab skip check cells: the editor goes to the text") {
    Fixture f;
    f.click(300, f.row_y(0));                 // selects the row, on the Task cell
    CHECK_FALSE(f.p.todo.done[0]);            // not on the box: nothing toggled
    f.key(keys::f2);
    REQUIRE(f.ts().editing);
    CHECK(f.ts().editing->column == 1);
    f.key(keys::escape);
    begin_edit(f.ts(), 0, 0);
    CHECK_FALSE(f.ts().editing);
}

TEST_CASE("a read-only source shows its boxes but a click leaves them") {
    struct Shown {
        size_t column_count() const { return 1; }
        size_t row_count() const { return 1; }
        std::string cell_text(size_t, size_t) const { return "true"; }
        std::string_view header(size_t) const { return "On"; }
        std::optional<bool> cell_check(size_t, size_t) const { return true; }
    } data;
    TableState ts;
    ts.source = wrap_column_storage(data);
    ts.column_count = 1;
    CHECK(ts.source.cell_check(0, 0) == std::optional<bool>{true});
    CHECK_FALSE(toggle_check(ts, 0, 0));
}

#if __cpp_impl_reflection
namespace {
struct Chore {
    std::string name;
    bool done = false;
};
}

TEST_CASE("a bool member of a List row is a checkbox column") {
    List<Chore> chores;
    chores.push_back({"dust", false});
    TableState ts;
    ts.source = wrap_row_storage(chores);
    ts.column_count = 2;
    REQUIRE(ts.source.cell_check);
    CHECK_FALSE(ts.source.cell_check(0, 0).has_value());
    CHECK(ts.source.cell_check(0, 1) == std::optional<bool>{false});
    CHECK(toggle_check(ts, 0, 1));
    CHECK(chores[0].done);
}
#endif

namespace {
struct Times {
    size_t column_count() const { return 2; }
    size_t row_count() const { return 1; }
    std::string cell_text(size_t, size_t c) const { return c == 0 ? "a file with quite a long name.cpp" : "12"; }
    std::string_view header(size_t c) const { return c == 0 ? "File" : "Seconds"; }
    bool align_right(size_t c) const { return c == 1; }
};

struct TimesPage {
    Times times;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(times); }
};

// The place of a text on screen, from every layer.
std::optional<float> text_x(const SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& cmd : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&cmd); t && t->text == text) return t->origin.x.raw();
    return std::nullopt;
}

bool shows(const SceneSnapshot& snap, std::string_view text) {
    return std::ranges::any_of(snap.overlay.commands, [&](auto& cmd) {
        auto* t = std::get_if<TextCmd>(&cmd);
        return t && t->text == text;
    });
}

// The pointer rests on `at` for a second; whether `text` shows in a tooltip.
bool rests_showing(WidgetTree& tree, Point at, std::string_view text, uint64_t version) {
    auto snap = tree.build_snapshot(300, 200, version);
    route_event(tree, snap.get(), MouseMove{at});
    tree.tick(std::chrono::steady_clock::now() + std::chrono::seconds{1});
    return shows(*tree.build_snapshot(300, 200, version + 1), text);
}
}

TEST_CASE("a column aligned right ends its text and its title at its right edge") {
    TimesPage page;
    WidgetTree tree{page};
    auto snap = tree.build_snapshot(300, 200, 1);
    snap = tree.build_snapshot(300, 200, 2);
    const auto cell = text_x(*snap, "12"), title = text_x(*snap, "Seconds"), first = text_x(*snap, "File");
    REQUIRE(cell);
    REQUIRE(title);
    REQUIRE(first);
    CHECK(*cell > *title);   // the shorter text starts further right
    CHECK(*title > 150.f + 20.f);
    CHECK(*first < 20.f);
}

TEST_CASE("resting on a cell that cuts its text shows the whole of it, and nothing on one that fits") {
    TimesPage page;
    WidgetTree tree{page};
    const float row = 24.f * 1.5f;
    CHECK(rests_showing(tree, Point{X{40.f}, Y{row}}, "a file with quite a long name.cpp", 1));
    CHECK_FALSE(rests_showing(tree, Point{X{280.f}, Y{row}}, "12", 3));
}

namespace {
// Three commits: a merge, its second parent, and the first one, on two lanes.
struct History {
    size_t column_count() const { return 1; }
    size_t row_count() const { return 3; }
    std::string cell_text(size_t r, size_t) const { return "commit " + std::to_string(r); }
    std::string_view header(size_t) const { return "Commit"; }
    CellGraph cell_graph(size_t r, size_t) const {
        using enum LaneSpan;
        if (r == 0) return {.dot = 0, .lines = {{0, 0, below, 0}, {0, 1, below, 1}}, .labels = {{"main", 0}}};
        if (r == 1) return {.dot = 1, .color = 1, .hollow = true, .lines = {{0, 0, through, 0}, {1, 1, above, 1}, {1, 0, below, 1}}};
        return {};
    }
};

const TextCmd* text_at(const SceneSnapshot& snap, std::string_view text) {
    for (auto& dl : snap.draw_lists)
        for (auto& c : dl->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return t;
    return nullptr;
}
} // namespace

TEST_CASE("a cell's graph is drawn before its text: lanes, a dot and labels") {
    struct HistoryPage {
        History history;
        void view(WidgetTree::ViewBuilder& vb) { vb.table(history); }
    } page;
    WidgetTree tree{page};
    const auto snap = tree.build_snapshot(400, 300, 1);
    std::size_t circles = 0, bends = 0, straight = 0;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands) {
            circles += std::holds_alternative<Circle>(c);
            bends += std::holds_alternative<render::Polyline>(c);
            straight += std::holds_alternative<Line>(c);
        }
    CHECK(circles == 3);   // two dots, one with a hole
    CHECK(bends == 2);
    CHECK(straight == 3);
    const auto *merge = text_at(*snap, "commit 0"), *side = text_at(*snap, "commit 1"), *plain = text_at(*snap, "commit 2");
    REQUIRE((merge && side && plain));
    REQUIRE(text_at(*snap, "main"));
    CHECK(plain->origin.x < side->origin.x);
    CHECK(side->origin.x < text_at(*snap, "main")->origin.x + DX{40});
    CHECK(text_at(*snap, "main")->origin.x < merge->origin.x);
}

TEST_CASE("a graph of many lanes leaves room for the text, and any colour number is one") {
    const Theme theme;
    CellGraph wide{.dot = 0, .color = -7, .lines = {{0, 500, LaneSpan::below, 1000}}};
    CHECK(cell_graph_width(wide, theme) < 200.f);
    CHECK(cell_graph_width({}, theme) == 0.f);
    DrawList dl;
    draw_cell_graph(dl, wide, X{4}, Height{24}, theme);
    CHECK(!dl.commands.empty());
}

TEST_CASE("a cell has a colour behind its text and something to say under the pointer") {
    struct Heat {
        size_t column_count() const { return 2; }
        size_t row_count() const { return 2; }
        std::string cell_text(size_t r, size_t c) const { return r == c ? "x" : ""; }
        std::string_view header(size_t) const { return "h"; }
        std::optional<Color> cell_fill(size_t r, size_t c) const {
            return r == 1 && c == 1 ? std::optional{Color::rgba(200, 10, 20, 90)} : std::nullopt;
        }
        std::string cell_tooltip(size_t r, size_t c) const { return r == 1 && c == 1 ? "b uses b" : ""; }
    } heat;
    struct HeatPage {
        Heat& heat;
        void view(WidgetTree::ViewBuilder& vb) { vb.table(heat); }
    } page{heat};
    WidgetTree tree{page};
    auto snap = tree.build_snapshot(400, 300, 1);
    int filled = 0;
    for (auto& dl : snap->draw_lists)
        for (auto& c : dl->commands)
            if (auto* r = std::get_if<FilledRect>(&c)) filled += r->color == Color::rgba(200, 10, 20, 90);
    CHECK(filled == 1);

    auto find = [](auto& self, WidgetNode& n) -> WidgetNode* {
        if (n.layout_kind == LayoutKind::Table) return &n;
        for (auto& c : n.children)
            if (auto* t = self(self, c)) return t;
        return nullptr;
    };
    auto& table = *find(find, tree.root());
    const auto& ts = **std::any_cast<std::shared_ptr<TableState>>(&table.edit_state);
    const float below = header_height(ts).raw() + ts.row_height.raw() * 1.5f;
    CHECK(table.tooltip_at(table, Point{X{column_edges(ts)[1] + 5.f}, Y{below}}) == "b uses b");
    CHECK(table.tooltip_at(table, Point{X{5.f}, Y{below}}).empty());
}
