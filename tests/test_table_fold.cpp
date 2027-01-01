// An outline in a table (TableSource::row_depth): a row's children fold under it in place, its arrow and
// Left/Right open and close it, and a graph column keeps its lanes. Also the graph's tones and a pulsing dot.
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
// Two steps of an agent, the first with two tool calls under it, on one lane.
struct Steps {
    std::vector<std::string> names{"plan", "read a.cpp", "read b.cpp", "edit"};
    std::vector<int> depth{0, 1, 1, 0};
    std::vector<bool> open{false, true, true, true};
    size_t column_count() const { return 1; }
    size_t row_count() const { return names.size(); }
    std::string cell_text(size_t r, size_t) const { return names[r]; }
    std::string_view header(size_t) const { return "Step"; }
    int row_depth(size_t r) const { return depth[r]; }
    bool row_open(size_t r) const { return open[r]; }
    void set_row_open(size_t r, bool o) { open[r] = o; }
    CellGraph cell_graph(size_t r, size_t) const {
        using enum LaneSpan;
        std::vector<CellLabel> labels;
        if (r == 1) labels.push_back({"failed", 0});
        if (r == 3) labels.push_back({"now", 0});
        return {.dot = 0, .lines = {{0, 0, r == 0 ? below : through, 0}}, .labels = labels};
    }
};

struct Page {
    Steps steps;
    void view(WidgetTree::ViewBuilder& vb) { vb.table(steps); }
};

struct Fixture {
    Page p;
    WidgetTree tree{p};
    std::unique_ptr<SceneSnapshot> snap = tree.build_snapshot(400, 300, 1);
    uint64_t v = 1;
    WidgetNode& table() {
        auto find = [](auto& self, WidgetNode& n) -> WidgetNode* {
            if (n.layout_kind == LayoutKind::Table) return &n;
            for (auto& c : n.children)
                if (auto* t = self(self, c)) return t;
            return nullptr;
        };
        return *find(find, tree.root());
    }
    TableState& ts() { return **std::any_cast<std::shared_ptr<TableState>>(&table().edit_state); }
    float row_y(size_t pos) { return header_height(ts()).raw() + ts().row_height.raw() * (static_cast<float>(pos) + 0.5f); }
    void frame() { snap = tree.build_snapshot(400, 300, ++v); }
    void click(float x, float y) {
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, true, 0, 1});
        route_event(tree, snap.get(), MouseButton{Point{X{x}, Y{y}}, buttons::left, false, 0, 1});
        frame();
    }
    void key(int32_t k) { route_event(tree, snap.get(), KeyPress{k, 0}); frame(); }
    const TextCmd* text(std::string_view s) const {
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<TextCmd>(&c); t && t->text == s) return t;
        return nullptr;
    }
    std::vector<size_t> shown() { return {ts().order.begin(), ts().order.end()}; }
};
} // namespace

TEST_CASE("a closed row's children are left out, and its arrow opens it in place") {
    Fixture f;
    CHECK(f.shown() == std::vector<size_t>{0, 3});
    CHECK(f.text("plan"));
    CHECK(f.text("▸"));
    CHECK(!f.text("read a.cpp"));

    f.click(column_edges(f.ts())[0] + 6.f, f.row_y(0));
    CHECK(f.p.steps.open[0]);
    CHECK(f.shown() == std::vector<size_t>{0, 1, 2, 3});
    CHECK(f.text("▾"));
    REQUIRE(f.text("read a.cpp"));
    CHECK(f.text("read a.cpp")->origin.x > f.text("plan")->origin.x);   // a child's text is indented

    f.click(column_edges(f.ts())[0] + 6.f, f.row_y(0));
    CHECK(f.shown() == std::vector<size_t>{0, 3});
}

TEST_CASE("a click past the arrow selects the row and leaves it as it is") {
    Fixture f;
    f.click(200.f, f.row_y(0));
    CHECK(!f.p.steps.open[0]);
    CHECK(f.ts().selected_row.get() == std::optional<size_t>{0});
}

TEST_CASE("Right opens the current row then goes to its first child; Left goes back up then closes") {
    Fixture f;
    f.click(200.f, f.row_y(0));
    f.key(keys::right);
    CHECK(f.p.steps.open[0]);
    CHECK(f.shown().size() == 4);
    f.key(keys::right);
    CHECK(f.ts().selected_row.get() == std::optional<size_t>{1});
    f.key(keys::left);
    CHECK(f.ts().selected_row.get() == std::optional<size_t>{0});
    f.key(keys::left);
    CHECK(!f.p.steps.open[0]);
    CHECK(f.shown() == std::vector<size_t>{0, 3});
}

TEST_CASE("closing a row whose child is current makes the row current") {
    Fixture f;
    f.p.steps.open[0] = true;
    f.ts().fold_stale = true;
    f.frame();
    f.click(200.f, f.row_y(2));
    CHECK(f.ts().selected_row.get() == std::optional<size_t>{2});
    f.click(column_edges(f.ts())[0] + 6.f, f.row_y(0));
    CHECK(f.shown() == std::vector<size_t>{0, 3});
    CHECK(f.ts().selected_row.get() != std::optional<size_t>{2});
}

TEST_CASE("filtered or sorted, an outline's rows are shown flat") {
    Fixture f;
    f.ts().filter.set("read");
    f.frame();
    CHECK(f.shown() == std::vector<size_t>{1, 2});
    CHECK(!f.text("\xe2\x96\xb8"));   // no arrow that would change nothing
    f.ts().filter.set("");
    f.frame();
    CHECK(f.shown() == std::vector<size_t>{0, 3});
    f.ts().sort.set(SortSpec{0, false});
    f.frame();
    CHECK(f.shown().size() == 4);
    CHECK(f.text("plan"));
    CHECK(!f.text("\xe2\x96\xb8"));
    f.ts().sort.set(std::nullopt);
    f.frame();
    CHECK(f.shown() == std::vector<size_t>{0, 3});
}

TEST_CASE("the graph keeps its lanes where they are on child rows; only the text moves") {
    Fixture f;
    f.p.steps.open[0] = true;
    f.ts().fold_stale = true;
    f.frame();
    std::vector<float> dots;
    for (auto& dl : f.snap->draw_lists)
        for (auto& c : dl->commands)
            if (auto* d = std::get_if<Circle>(&c)) dots.push_back(d->center.x.raw());
    REQUIRE(dots.size() == 4);
    for (float x : dots) CHECK(x == doctest::Approx(dots.front()));
}

TEST_CASE("a source without row_depth is a flat table, and a source may say it does not fold") {
    struct Flat {
        size_t column_count() const { return 1; }
        size_t row_count() const { return 2; }
        std::string cell_text(size_t r, size_t) const { return std::to_string(r); }
        std::string_view header(size_t) const { return "n"; }
        bool folds() const { return false; }
        int row_depth(size_t r) const { return static_cast<int>(r); }
    } flat;
    CHECK(!wrap_column_storage(flat).row_depth);
}

TEST_CASE("a graph's dot, lines and labels take a tone's colour instead of a wire colour") {
    const Theme theme;
    const Color error = tone_color(Tone::error, theme), ok = tone_color(Tone::added, theme);
    CellGraph g{.dot = 0, .tone = Tone::error, .lines = {{0, 0, LaneSpan::through, 0, Tone::added}},
                .labels = {{"failed", 0, Tone::error}}};
    DrawList dl;
    draw_cell_graph(dl, g, X{0}, Height{24}, theme);
    bool dot = false, line = false, pill = false;
    for (auto& c : dl.commands) {
        if (auto* d = std::get_if<Circle>(&c)) dot |= d->color == error;
        if (auto* l = std::get_if<Line>(&c)) line |= l->color == ok;
        if (auto* r = std::get_if<RoundedRect>(&c)) pill |= r->color.r == error.r && r->color.g == error.g && r->color.b == error.b;
    }
    CHECK(dot);
    CHECK(line);
    CHECK(pill);
}

TEST_CASE("a pulsing dot draws a halo that grows and fades with the clock, and the table keeps drawing") {
    const Theme theme;
    auto halo = [&](double seconds) {
        DrawList dl;
        draw_cell_graph(dl, CellGraph{.dot = 0, .pulse = true}, X{0}, Height{24}, theme, seconds);
        REQUIRE(dl.commands.size() >= 3);   // clip, halo, dot
        return std::get<Circle>(dl.commands[1]);
    };
    const auto early = halo(0.1), late = halo(1.2);
    CHECK(early.radius < late.radius);
    CHECK(early.color.a > late.color.a);
    DrawList still;
    draw_cell_graph(still, CellGraph{.dot = 0}, X{0}, Height{24}, theme);
    CHECK(still.commands.size() == 3);   // clip, dot, end of clip

    struct Live {
        size_t column_count() const { return 1; }
        size_t row_count() const { return 1; }
        std::string cell_text(size_t, size_t) const { return "now"; }
        std::string_view header(size_t) const { return "Step"; }
        bool pulse = true;
        CellGraph cell_graph(size_t, size_t) const { return {.dot = 0, .pulse = pulse}; }
    };
    struct LivePage {
        Live live;
        void view(WidgetTree::ViewBuilder& vb) { vb.table(live); }
    } page;
    WidgetTree tree{page};
    auto snap = tree.build_snapshot(400, 300, 1);
    CHECK(tree.next_wake().has_value());

    struct StillPage {
        Live live{.pulse = false};
        void view(WidgetTree::ViewBuilder& vb) { vb.table(live); }
    } still_page;
    WidgetTree still_tree{still_page};
    snap = still_tree.build_snapshot(400, 300, 1);
    CHECK(!still_tree.next_wake().has_value());
}

TEST_CASE("shown flat, the first column has no room for the arrows it does not show") {
    Fixture f;
    const auto* folded = f.text("edit");
    REQUIRE(folded);
    const float before = folded->origin.x.raw();
    f.ts().sort.set(SortSpec{0, false});
    f.frame();
    const auto* flat = f.text("edit");
    REQUIRE(flat);
    CHECK(flat->origin.x.raw() == before - fold_arrow_w);
}

TEST_CASE("a deeper row's labels stand with its text") {
    Fixture f;
    f.p.steps.open[0] = true;
    f.ts().fold_stale = true;
    f.frame();
    REQUIRE(f.text("failed"));
    CHECK(f.text("failed")->origin.x > f.text("now")->origin.x);
    CHECK(f.text("read a.cpp")->origin.x > f.text("failed")->origin.x);
}
