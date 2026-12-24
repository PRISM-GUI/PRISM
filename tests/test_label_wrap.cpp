// A label that wraps to its width (Label::wrap): as tall as its lines, from the first frame on.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/widget_tree.hpp>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;

namespace {
struct Page {
    Field<Label<>> help{{.value = "This setting decides how often the instrument is sampled; "
                                  "a higher rate gives finer detail but larger files.",
                         .wrap = true}};
    Field<Button> ok{{"OK"}};
    void view(WidgetTree::ViewBuilder& vb) { vb.vstack(help, ok); }
};

Rect rect_of(const SceneSnapshot& s, WidgetId id) {
    for (auto& [gid, r] : s.geometry)
        if (gid == id) return r;
    FAIL("no geometry for widget");
    return {};
}

int text_lines(const SceneSnapshot& s, WidgetId id) {
    for (std::size_t i = 0; i < s.geometry.size(); ++i)
        if (s.geometry[i].first == id) {
            int n = 0;
            for (auto& c : s.draw_lists[i]->commands) n += std::holds_alternative<TextCmd>(c);
            return n;
        }
    return 0;
}
}

TEST_CASE("a wrapped label is as tall as its lines, and what follows starts below it") {
    Page p;
    WidgetTree tree{p};
    auto snap = tree.build_snapshot(200, 400, 1);   // one frame: no lag to converge
    auto ids = tree.leaf_ids();
    Rect help = rect_of(*snap, ids[0]);
    CHECK(text_lines(*snap, ids[0]) >= 3);
    CHECK(help.extent.w.raw() <= 200.f);
    CHECK(rect_of(*snap, ids[1]).origin.y.raw() >= help.origin.y.raw() + help.extent.h.raw() - 0.5f);

    auto wide = tree.build_snapshot(900, 400, 2);   // wider: fewer lines, the button moves up
    CHECK(text_lines(*wide, ids[0]) < text_lines(*snap, ids[0]));
    CHECK(rect_of(*wide, ids[1]).origin.y.raw() < rect_of(*snap, ids[1]).origin.y.raw());
}

TEST_CASE("a label that does not wrap stays on one line") {
    Field<Label<>> plain{{.value = "A rather long label that will not fit in a narrow window at all"}};
    struct One {
        Field<Label<>>& l;
        void view(WidgetTree::ViewBuilder& vb) { vb.widget(l); }
    } m{plain};
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(150, 300, 1);
    CHECK(text_lines(*snap, tree.leaf_ids()[0]) == 1);
}

TEST_CASE("a popup is as tall as its wrapped label: no gap under it, from the first frame on") {
    struct Asking {
        Field<Popup> ask{{.open = true, .min_width = Width{640}}};
        Field<Label<>> help{{.value = "Makes .venv in the project's folder. Tests, runs and terminals use it at once.",
                             .wrap = true}};
        Field<Button> ok{{"OK"}};
        WidgetId help_id{}, ok_id{};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.popup(ask, [&](WidgetTree::ViewBuilder& p) {
                help_id = p.widget(help).node_ref.id;
                ok_id = p.widget(ok).node_ref.id;
            });
        }
    } m;
    const auto placed = [](const SceneSnapshot& s, WidgetId id) {
        for (auto& [gid, r] : s.overlay_placed)
            if (gid == id) return r;
        FAIL("not in the popup");
        return Rect{};
    };
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(900, 600, 1);
    const Rect help = placed(*snap, m.help_id);
    CHECK(help.extent.h.raw() < 40.f);
    CHECK(placed(*snap, m.ok_id).origin.y.raw() < help.origin.y.raw() + 50.f);
    CHECK(snap->overlay_geometry.front().second.extent.h.raw() < 120.f);   // the card

    std::string long_text;
    for (int i = 0; i < 60; ++i) long_text += "a few more words ";
    m.help.set({.value = long_text, .wrap = true});
    auto longer = tree.build_snapshot(900, 600, 2);
    const Rect grown = placed(*longer, m.help_id);
    CHECK(grown.extent.h.raw() > 100.f);
    CHECK(placed(*longer, m.ok_id).origin.y.raw() >= grown.origin.y.raw() + grown.extent.h.raw() - 0.5f);
}

TEST_CASE("in a row too narrow, a wrapped text gives way: the button after it stays in sight") {
    struct Offer {
        Field<Label<>> text{{.value = "This project uses something that is not installed: a compiler and a debugger.",
                             .wrap = true}};
        Field<Button> yes{{"Set up"}};
        Field<Label<>> below{{.value = "below"}};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.vstack([&] {
                vb.hstack(text, yes);
                vb.widget(below);
            });
        }
    } m;
    WidgetTree tree{m};
    const auto right = [](Rect r) { return r.origin.x.raw() + r.extent.w.raw(); };
    auto wide = tree.build_snapshot(900, 300, 1);
    auto ids = tree.leaf_ids();
    CHECK(text_lines(*wide, ids[0]) == 1);

    auto narrow = tree.build_snapshot(300, 300, 2);
    CHECK(right(rect_of(*narrow, ids[1])) <= 300.f);
    CHECK(right(rect_of(*narrow, ids[0])) <= rect_of(*narrow, ids[1]).origin.x.raw());
    CHECK(text_lines(*narrow, ids[0]) >= 2);
    // The row is as tall as the lines, from this frame on.
    const Rect text = rect_of(*narrow, ids[0]);
    CHECK(rect_of(*narrow, ids[2]).origin.y.raw() >= text.origin.y.raw() + text.extent.h.raw() - 0.5f);

    auto again = tree.build_snapshot(900, 300, 3);
    CHECK(text_lines(*again, ids[0]) == 1);
    CHECK(rect_of(*again, ids[0]).extent.w == rect_of(*wide, ids[0]).extent.w);
}

TEST_CASE("a popup makes room for the page of its tabs, each as tall as it is") {
    struct Settings {
        Field<Popup> open{{.open = true, .min_width = Width{300}}};
        Field<TabBar<>> page;
        Field<Label<>> one{{.value = "one"}}, two{{.value = "two"}}, three{{.value = "three"}};
        Field<Button> ok{{"OK"}};
        WidgetId two_id{}, ok_id{};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.popup(open, [&](WidgetTree::ViewBuilder& p) {
                p.vstack([&] {
                    p.tabs(page, [&] {
                        p.tab("First", [&](WidgetTree::ViewBuilder& page_vb) {
                            page_vb.vstack([&] { page_vb.widget(one); two_id = page_vb.widget(two).node_ref.id; });
                        });
                        p.tab("Second", [&](WidgetTree::ViewBuilder& page_vb) { page_vb.widget(three); });
                    });
                    ok_id = p.widget(ok).node_ref.id;
                });
            });
        }
    } m;
    WidgetTree tree{m};
    auto snap = tree.build_snapshot(800, 600, 1);
    const auto placed = [](const SceneSnapshot& s, WidgetId id) {
        for (auto& [gid, r] : s.overlay_placed)
            if (gid == id) return r;
        FAIL("not drawn in the popup");
        return Rect{};
    };
    const Rect two = placed(*snap, m.two_id), ok = placed(*snap, m.ok_id);
    CHECK(two.extent.h.raw() > 10.f);
    CHECK(ok.origin.y.raw() >= two.origin.y.raw() + two.extent.h.raw() - 0.5f);
    CHECK(snap->overlay_geometry.front().second.extent.h.raw() < 250.f);   // the card: as tall as needed, not the window

    auto low = tree.build_snapshot(800, 200, 2);   // too low a window: it scrolls, nothing is squeezed
    CHECK(placed(*low, m.two_id).extent.h.raw() == doctest::Approx(two.extent.h.raw()));
}
