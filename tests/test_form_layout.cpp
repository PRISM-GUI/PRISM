// A form (vb.form) is a column of rows, each a label and a field. The layout widens every label
// cell to the widest label, so the fields start at the same x; a field taller than its label
// pushes only its row down. A plain vstack of hstacks keeps each label its own width.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/widget_tree.hpp>

#include <string>
#include <string_view>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;

namespace {

const Rect* rect_showing(const SceneSnapshot& s, std::string_view text) {
    for (std::size_t i = 0; i < s.draw_lists.size(); ++i)
        for (auto& c : s.draw_lists[i]->commands)
            if (auto* t = std::get_if<TextCmd>(&c); t && t->text == text) return &s.geometry[i].second;
    return nullptr;
}

float origin_x(const SceneSnapshot& s, std::string_view text) {
    const Rect* r = rect_showing(s, text);
    REQUIRE(r != nullptr);
    return r->origin.x.raw();
}

float origin_y(const SceneSnapshot& s, std::string_view text) {
    const Rect* r = rect_showing(s, text);
    REQUIRE(r != nullptr);
    return r->origin.y.raw();
}

float right_of(const SceneSnapshot& s, std::string_view text) {
    const Rect* r = rect_showing(s, text);
    REQUIRE(r != nullptr);
    return r->origin.x.raw() + r->extent.w.raw();
}

float bottom_of(const SceneSnapshot& s, std::string_view text) {
    const Rect* r = rect_showing(s, text);
    REQUIRE(r != nullptr);
    return r->origin.y.raw() + r->extent.h.raw();
}

struct FormModel {
    Field<std::string> f1{"f1"};
    Field<std::string> f2{"f2"};
    Field<std::string> f3{"f3"};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.form([&] {
            vb.form_row("A", f1);
            vb.form_row("Longer label", f2);
            vb.form_row("Mid", f3);
        });
    }
};

struct TallRowModel {
    Field<std::string> top{"top"};
    Field<TextArea<>> body{TextArea<>{.value = "line one"}};
    Field<std::string> bottom{"bottom"};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.form([&] {
            vb.form_row("First", top);
            vb.form_row("Body", body);
            vb.form_row("End", bottom);
        });
    }
};

// The label is a field: it is read at every record, so changing it re-runs the layout with
// the new text.
struct RelabelModel {
    Field<Label<std::string>> label{Label<std::string>{"Longer label"}};
    Field<std::string> f{"f"};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.form([&] { vb.form_row(label, f); });
    }
};

struct PlainRows {
    Field<Label<>> a{Label<>{"A"}};
    Field<Label<>> b{Label<>{"Longer label"}};
    Field<std::string> f1{"f1"};
    Field<std::string> f2{"f2"};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            vb.hstack([&] {
                vb.widget(a);
                vb.widget(f1);
            });
            vb.hstack([&] {
                vb.widget(b);
                vb.widget(f2);
            });
        });
    }
};

template <typename M>
SceneSnapshot snapshot_of(M& model, const Theme& theme) {
    WidgetTree tree{model};
    tree.set_theme(theme);
    // Widgets record at their size: the first pass measures, the second lays out with it.
    static_cast<void>(tree.build_snapshot(400, 300, 1));
    tree.clear_dirty();
    return *tree.build_snapshot(400, 300, 2);
}

} // namespace

TEST_CASE("a form's fields start at the same x, past its longest label") {
    FormModel model;
    const auto snap = snapshot_of(model, classic_dark_theme());

    REQUIRE(rect_showing(snap, "Longer label") != nullptr);
    REQUIRE(rect_showing(snap, "f1") != nullptr);
    REQUIRE(rect_showing(snap, "f2") != nullptr);
    REQUIRE(rect_showing(snap, "f3") != nullptr);
    CHECK(origin_x(snap, "f1") == origin_x(snap, "f2"));
    CHECK(origin_x(snap, "f2") == origin_x(snap, "f3"));
    CHECK(origin_x(snap, "f1") >= right_of(snap, "Longer label"));
}

TEST_CASE("a form field taller than its label pushes only its row down") {
    TallRowModel model;
    const auto snap = snapshot_of(model, classic_dark_theme());

    // The middle row is as tall as its text area: the next row starts below it, well below
    // what a row of labels alone would reach.
    CHECK(origin_y(snap, "bottom") >= bottom_of(snap, "line one"));
    CHECK(origin_y(snap, "bottom") > bottom_of(snap, "First"));
    // The rows stay a form: the fields still line up.
    CHECK(origin_x(snap, "top") == origin_x(snap, "bottom"));
    CHECK(origin_x(snap, "top") >= right_of(snap, "Body"));
}

TEST_CASE("a form's label cells shrink when the longest label gets shorter") {
    RelabelModel model;
    WidgetTree tree{model};
    tree.set_theme(classic_dark_theme());
    static_cast<void>(tree.build_snapshot(400, 300, 1));
    tree.clear_dirty();
    const auto before = *tree.build_snapshot(400, 300, 2);
    const float x_before = origin_x(before, "f");

    model.label.set(Label<std::string>{"B"});
    const auto after = *tree.build_snapshot(400, 300, 3);

    CHECK(origin_x(after, "f") < x_before);
}

TEST_CASE("a plain vstack of hstacks keeps each label its own width") {
    PlainRows model;
    const auto snap = snapshot_of(model, classic_dark_theme());

    REQUIRE(rect_showing(snap, "Longer label") != nullptr);
    // No form: the fields start at different x.
    CHECK(origin_x(snap, "f1") != origin_x(snap, "f2"));
    CHECK(origin_x(snap, "f2") >= right_of(snap, "Longer label"));
}

namespace {
struct LoneFlushColumn {
    Field<Label<std::string>> a{Label<std::string>{.value = "upper"}};
    Field<Label<std::string>> b{Label<std::string>{.value = "lower"}};
    void view(WidgetTree::ViewBuilder& vb) {
        vb.flush_vstack([&] {
            vb.widget(a);
            vb.widget(b);
        });
    }
};
} // namespace

// The view's only container is hoisted into the root; its flags must come along.
TEST_CASE("a lone top-level flush column leaves no gap between its children") {
    LoneFlushColumn model;
    const auto snap = snapshot_of(model, modern_dark_theme());

    CHECK(origin_y(snap, "lower") == bottom_of(snap, "upper"));
}
