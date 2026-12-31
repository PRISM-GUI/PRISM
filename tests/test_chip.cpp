// A small rounded label with a close button: an attached file (ui::Chip).
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/event_routing.hpp>
#include <prism/app/widget_tree.hpp>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;
using prism::app::widget_detail::route_event;

namespace {
struct Attachments {
    Field<Chip> file{{.text = "report.pdf"}};
    Field<Chip> pinned{{.text = "context", .closable = false}};
    void view(WidgetTree::ViewBuilder& vb) { vb.hstack(file, pinned); }
};

struct Fixture {
    Attachments m;
    WidgetTree tree{m};
    std::unique_ptr<SceneSnapshot> snap;
    uint64_t v = 0;
    std::vector<WidgetId> ids;
    Fixture() {
        tree.set_theme(classic_dark_theme());
        frame();
        ids = tree.leaf_ids();
    }
    void frame() { snap = tree.build_snapshot(600, 100, ++v); }
    Rect rect(std::size_t i) const {
        auto r = find_widget_rect(*snap, ids[i]);
        REQUIRE(r);
        return *r;
    }
    void click(Point p) {
        route_event(tree, snap.get(), MouseButton{p, buttons::left, true});
        route_event(tree, snap.get(), MouseButton{p, buttons::left, false});
        frame();
    }
    Point close_of(std::size_t i) const {
        const Rect r = rect(i);
        return Point{r.origin.x + DX{r.extent.w.raw() - Widget<Chip>::pad / 2.f - Widget<Chip>::close_size / 2.f},
                     r.origin.y + DY{r.extent.h.raw() / 2.f}};
    }
    Point text_of(std::size_t i) const {
        const Rect r = rect(i);
        return Point{r.origin.x + DX{Widget<Chip>::pad + 4.f}, r.origin.y + DY{r.extent.h.raw() / 2.f}};
    }
};
}

TEST_CASE("a chip is as wide as its text and its x, and as tall as its height") {
    const Fixture f;
    const Rect file = f.rect(0), pinned = f.rect(1);
    CHECK(file.extent.h.raw() == doctest::Approx(Widget<Chip>::height.raw()));
    CHECK(file.extent.w.raw() < 200.f);
    CHECK(file.extent.w.raw() > Widget<Chip>::close_size + 2 * Widget<Chip>::pad);
    CHECK(pinned.extent.w.raw() < file.extent.w.raw());   // no x, a shorter name
}

TEST_CASE("its x counts a close, the rest of it a click") {
    Fixture f;
    f.click(f.close_of(0));
    CHECK(f.m.file.get().close_count == 1);
    CHECK(f.m.file.get().click_count == 0);
    f.click(f.text_of(0));
    CHECK(f.m.file.get().close_count == 1);
    CHECK(f.m.file.get().click_count == 1);
}

TEST_CASE("a chip without its x is only clicked, even at its right end") {
    Fixture f;
    f.click(f.close_of(1));
    CHECK(f.m.pinned.get().close_count == 0);
    CHECK(f.m.pinned.get().click_count == 1);
}

TEST_CASE("with the focus, Delete or Backspace closes it and Enter clicks it") {
    Fixture f;
    route_event(f.tree, f.snap.get(), KeyPress{keys::tab, 0});
    route_event(f.tree, f.snap.get(), KeyPress{keys::backspace, 0});
    route_event(f.tree, f.snap.get(), KeyPress{keys::enter, 0});
    CHECK(f.m.file.get().close_count == 1);
    CHECK(f.m.file.get().click_count == 1);
}

TEST_CASE("the pointer on its x shades the x") {
    Fixture f;
    const auto shades = [&] {
        std::size_t n = 0;
        for (const auto& c : f.snap->draw_lists.front()->commands) n += std::holds_alternative<RoundedRect>(c);
        return n;
    };
    const std::size_t before = shades();
    route_event(f.tree, f.snap.get(), MouseMove{f.close_of(0)});
    f.frame();
    CHECK(shades() == before + 1);
}

TEST_CASE("a thumbnail goes before the text") {
    Fixture f;
    std::shared_ptr<const Image> img = *Image::from_rgba(8, 8, std::vector<std::uint8_t>(8 * 8 * 4, 200));
    f.m.file.set({.text = "shot.png", .thumbnail = img});
    f.frame();
    bool drawn = false;
    for (const auto& c : f.snap->draw_lists.front()->commands)
        if (const auto* i = std::get_if<ImageCmd>(&c)) drawn = i->rect.extent.w.raw() == doctest::Approx(Widget<Chip>::thumb_size);
    CHECK(drawn);
}
