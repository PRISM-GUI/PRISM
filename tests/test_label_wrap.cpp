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
        Field<Popup> ask{{.open = true, .min_width = Width{700}}};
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

TEST_CASE("a long wrapped text does not make its popup wider: it wraps at the width asked for") {
    struct Asking {
        Field<Popup> ask{{.open = true, .min_width = Width{400}}};
        Field<Label<>> question{{.value = "Switch to the branch topic/new-parser and put away the changes of these files, which that "
                                          "branch would write over? They come back when you switch to this one again.",
                                 .wrap = true}};
        Field<Label<>> aside{{.value = "The same, beside a button: a text long enough for two lines or three at least.", .wrap = true}};
        Field<Button> yes{{"Put away and switch"}}, no{{"No"}};
        WidgetId question_id{}, aside_id{}, yes_id{}, no_id{};
        void view(WidgetTree::ViewBuilder& vb) {
            vb.popup(ask, [&](WidgetTree::ViewBuilder& p) {
                question_id = p.widget(question).node_ref.id;
                yes_id = p.widget(yes).node_ref.id;
                p.hstack([&] {
                    aside_id = p.widget(aside).node_ref.id;
                    no_id = p.widget(no).node_ref.id;
                });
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
    auto snap = tree.build_snapshot(1600, 900, 1);
    const Rect card = snap->overlay_geometry.front().second, question = placed(*snap, m.question_id);
    CHECK(card.extent.w.raw() == doctest::Approx(400.f));
    CHECK(question.extent.h.raw() > 50.f);
    CHECK(placed(*snap, m.yes_id).origin.y.raw() >= question.origin.y.raw() + question.extent.h.raw() - 0.5f);
    const Rect no = placed(*snap, m.no_id);
    CHECK(no.origin.x.raw() + no.extent.w.raw() <= card.origin.x.raw() + card.extent.w.raw());
    CHECK(placed(*snap, m.aside_id).extent.w.raw() > 200.f);   // it keeps what the button leaves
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

TEST_CASE("in a row too narrow, a button with a long name is cut: the one after it stays in sight") {
    struct Branches {
        Field<Label<>> note{{.value = "A sentence that has room on as many lines as it needs.", .wrap = true}};
        Field<Button> branch{{"a-branch-with-a-very-long-name-indeed"}};
        Field<Button> more{{"..."}};
        void view(WidgetTree::ViewBuilder& vb) { vb.hstack(note, branch, more); }
    } m;
    WidgetTree tree{m};
    const auto width = [&](const SceneSnapshot& s, int i) { return rect_of(s, tree.leaf_ids()[i]).extent.w.raw(); };
    const auto right = [&](const SceneSnapshot& s, int i) { return rect_of(s, tree.leaf_ids()[i]).origin.x.raw() + width(s, i); };
    const auto drawn = [&](const SceneSnapshot& s) {
        for (std::size_t i = 0; i < s.geometry.size(); ++i)
            if (s.geometry[i].first == tree.leaf_ids()[1])
                for (auto& c : s.draw_lists[i]->commands)
                    if (auto* text = std::get_if<TextCmd>(&c)) return std::string{text->text};
        return std::string{};
    };
    auto wide = tree.build_snapshot(1400, 100, 1);
    const float whole = width(*wide, 1);
    CHECK(drawn(*wide) == m.branch.get().text);

    // The text gives way first, for it loses nothing.
    auto less = tree.build_snapshot(whole + 200, 100, 2);
    CHECK(width(*less, 1) == doctest::Approx(whole));
    CHECK(width(*less, 0) < width(*wide, 0));

    auto narrow = tree.build_snapshot(280, 100, 3);
    CHECK(right(*narrow, 2) <= 280.5f);
    CHECK(width(*narrow, 2) == doctest::Approx(width(*wide, 2)));
    CHECK(drawn(*narrow).starts_with("a-branch"));
    CHECK(drawn(*narrow).ends_with("\u2026"));

    auto again = tree.build_snapshot(1400, 100, 4);
    CHECK(drawn(*again) == m.branch.get().text);
}

TEST_CASE("in a row too narrow, a label is cut, tells its whole text on hover, and lets what follows stay in sight") {
    struct Bar {
        Field<Label<>> said{{.value = "failed: one, two, three, four, five, six, seven, eight, nine and ten of the tests"}};
        Field<Button> place{{"Line 12"}};
        void view(WidgetTree::ViewBuilder& vb) { vb.hstack(said, place); }
    } m;
    WidgetTree tree{m};
    const auto ids = tree.leaf_ids();
    const auto drawn = [&](const SceneSnapshot& s) {
        for (std::size_t i = 0; i < s.geometry.size(); ++i)
            if (s.geometry[i].first == ids[0])
                for (auto& c : s.draw_lists[i]->commands)
                    if (auto* text = std::get_if<TextCmd>(&c)) return std::string{text->text};
        return std::string{};
    };
    const auto told = [&] { return tree.tooltip_resolve(ids[0], Point{X{10}, Y{10}}).value_or(WidgetTree::TooltipHit{}).text; };
    auto wide = tree.build_snapshot(1400, 100, 1);
    CHECK(drawn(*wide) == m.said.get().value);
    CHECK(told().empty());

    auto narrow = tree.build_snapshot(300, 100, 2);
    CHECK(rect_of(*narrow, ids[1]).origin.x.raw() + rect_of(*narrow, ids[1]).extent.w.raw() <= 300.5f);
    CHECK(drawn(*narrow).ends_with("\u2026"));
    CHECK(told() == m.said.get().value);

    m.said.set({.value = "done"});
    CHECK(drawn(*tree.build_snapshot(300, 100, 3)) == "done");
    CHECK(told().empty());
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

TEST_CASE("in a row too narrow, the long texts are cut and the short ones stay whole") {
    struct Bar {
        Field<Label<>> said{{.value = "Build: done: 2 warnings, longest catch_commandline.cpp 14 s, catch_clara.cpp 11 s"}};
        Field<Button> line{{"Someone, 7 years ago: Split containers in traits and algorithms and implemented some more"}};
        Field<Label<>> found{{.value = "2 warnings, 3 errors"}};
        Field<Button> place{{"Ln 1, Col 1, 4 selected"}};
        void view(WidgetTree::ViewBuilder& vb) { vb.hstack(said, line, found, place); }
    } m;
    WidgetTree tree{m};
    const auto ids = tree.leaf_ids();
    const auto width = [&](const SceneSnapshot& s, int i) { return rect_of(s, ids[i]).extent.w.raw(); };
    auto wide = tree.build_snapshot(2400, 100, 1);
    auto narrow = tree.build_snapshot(900, 100, 2);
    CHECK(rect_of(*narrow, ids[3]).origin.x.raw() + width(*narrow, 3) == doctest::Approx(900.f));
    CHECK(width(*narrow, 2) == width(*wide, 2));
    CHECK(width(*narrow, 3) == width(*wide, 3));
    CHECK(width(*narrow, 0) == doctest::Approx(width(*narrow, 1)));

    // Once the long ones are as short as they are, all are cut alike, down to the least there is for one.
    auto less = tree.build_snapshot(400, 100, 3);
    CHECK(width(*less, 2) == doctest::Approx(width(*less, 0)));
    CHECK(width(*less, 2) < width(*wide, 2));
    auto least = tree.build_snapshot(100, 100, 4);
    for (int i = 0; i < 4; ++i) CHECK(width(*least, i) == doctest::Approx(64.f));
}
