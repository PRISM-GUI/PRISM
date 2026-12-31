// vb.flow(fn): its widgets side by side, onto a new line when the next does not fit, as tall as its
// lines at the width it is given; vb.flow(max_height, fn), up to that, then it scrolls.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/app/widget_tree.hpp>

#include <array>
#include <optional>
#include <string>

using namespace prism;
using namespace prism::core;
using namespace prism::render;
using namespace prism::ui;
using prism::app::WidgetTree;

namespace {
struct Attachments {
    std::array<Field<Chip>, 8> chips{};
    Field<Label<>> below{Label<>{"BELOW"}};
    std::optional<float> most;
    explicit Attachments(std::optional<float> most_ = std::nullopt) : most(most_) {
        for (std::size_t i = 0; i < chips.size(); ++i) chips[i].set(Chip{.text = "file_" + std::to_string(i) + ".py"});
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.vstack([&] {
            auto place = [&] { for (auto& c : chips) vb.widget(c); };
            if (most) vb.flow(Height{*most}, place);
            else vb.flow(place);
            vb.widget(below);
        });
    }
};

struct Laid {
    Attachments m;
    WidgetTree tree;
    explicit Laid(std::optional<float> most = std::nullopt) : m(most), tree(m) { tree.keep_rects(true); }
    void frames(float w) {
        (void)tree.build_snapshot(w, 600, 1);
        (void)tree.build_snapshot(w, 600, 2);
    }
    Rect chip(std::size_t i) const { return *tree.rect_of(&m.chips[i]); }
    Rect below() const { return *tree.rect_of(&m.below); }
};
} // namespace

TEST_CASE("a flow puts its widgets side by side and wraps them onto new lines in the width it is given") {
    Laid wide;
    wide.frames(2000);
    for (std::size_t i = 1; i < 8; ++i) CHECK(wide.chip(i).origin.y == wide.chip(0).origin.y);   // one line
    const float line = wide.chip(0).extent.h.raw();
    CHECK(wide.below().origin.y.raw() < wide.chip(0).origin.y.raw() + 2 * line);

    Laid narrow;
    narrow.frames(300);
    std::size_t lines = 1;
    for (std::size_t i = 1; i < 8; ++i) {
        const Rect r = narrow.chip(i), before = narrow.chip(i - 1);
        CHECK(r.origin.x.raw() + r.extent.w.raw() <= 300.f);
        if (r.origin.y == before.origin.y) continue;
        ++lines;
        CHECK(r.origin.y.raw() > before.origin.y.raw());
        CHECK(r.origin.x == narrow.chip(0).origin.x);   // a new line starts at the left
    }
    CHECK(lines > 1);
    const Rect last = narrow.chip(7);
    CHECK(narrow.below().origin.y.raw() >= last.origin.y.raw() + last.extent.h.raw());   // the flow grew
}

TEST_CASE("a flow follows its width when the window changes") {
    Laid laid;
    laid.frames(2000);
    const float one_line = laid.below().origin.y.raw();
    laid.frames(300);
    const float wrapped = laid.below().origin.y.raw();
    CHECK(wrapped > one_line);
    laid.frames(2000);
    CHECK(laid.below().origin.y.raw() == doctest::Approx(one_line));
}

TEST_CASE("a flow with a maximum height grows up to it, then scrolls") {
    Laid free;
    free.frames(200);
    Laid capped{60.f};
    capped.frames(200);
    const float top = capped.chip(0).origin.y.raw();
    CHECK(free.below().origin.y.raw() > top + 60.f);
    CHECK(capped.below().origin.y.raw() <= top + 60.f + 20.f);   // the maximum, and the gap after it
    CHECK(capped.below().origin.y.raw() >= top + 60.f);

    Laid roomy{1000.f};   // more than it needs: as tall as its lines
    roomy.frames(200);
    CHECK(roomy.below().origin.y.raw() == doctest::Approx(free.below().origin.y.raw()));
}

namespace {
// The chips as vb.each's parts, one for each key: they flow as if placed in the flow itself.
struct EachChips {
    std::array<Field<Chip>, 8> chips{};
    List<std::string> keys;
    EachChips() {
        for (std::size_t i = 0; i < chips.size(); ++i) chips[i].set(Chip{.text = "file_" + std::to_string(i) + ".py"});
        for (std::size_t i = 0; i < 6; ++i) keys.push_back(std::to_string(i));
    }
    void view(WidgetTree::ViewBuilder& vb) {
        vb.flow([&] {
            vb.widget(chips[7]);
            vb.each(keys, [this](WidgetTree::ViewBuilder& part, const std::string& k) { part.widget(chips[std::stoul(k)]); });
        });
    }
};
} // namespace

TEST_CASE("the parts of vb.each in a flow flow like its other widgets, and so do parts added later") {
    EachChips m;
    WidgetTree tree{m};
    tree.keep_rects(true);
    auto frames = [&](float w) {
        static uint64_t v = 0;
        (void)tree.build_snapshot(w, 600, ++v);
        (void)tree.build_snapshot(w, 600, ++v);
    };
    frames(2000);
    const auto at = [&](std::size_t i) { return *tree.rect_of(&m.chips[i]); };
    for (std::size_t i = 0; i < 6; ++i) CHECK(at(i).origin.y == at(7).origin.y);
    CHECK(at(0).origin.x > at(7).origin.x);
    CHECK(at(1).origin.x > at(0).origin.x);

    m.keys.push_back("6");
    frames(2000);
    CHECK(at(6).origin.y == at(7).origin.y);
    CHECK(at(6).origin.x > at(5).origin.x);

    frames(250);   // narrow: they wrap
    float lowest = 0;
    for (std::size_t i = 0; i < 8; ++i) lowest = std::max(lowest, at(i).origin.y.raw());
    CHECK(lowest > at(7).origin.y.raw());
    std::size_t at_left = 0;   // a new line starts at the left
    for (std::size_t i = 0; i < 7; ++i) at_left += at(i).origin.x == at(7).origin.x;
    CHECK(at_left > 0);
}
