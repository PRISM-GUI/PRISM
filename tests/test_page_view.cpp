#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/ui/clipboard.hpp>
#include <prism/ui/context.hpp>
#include <prism/widgets/page_view.hpp>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using prism::widgets::PageView;

namespace {
const Rect room{Point{X{10}, Y{20}}, Size{Width{220}, Height{300}}};   // 200 for the pages: a scale of 2

auto picture() { return *render::Image::from_rgba(1, 1, std::vector<std::uint8_t>(4)); }

struct Rig {
    PageView view;
    ui::WidgetNode node;
    std::vector<PageView::Wanted> wanted;
    int asked = 0;
    core::Connection told;

    explicit Rig(std::size_t pages, float width = 100.f, float height = 140.f) {
        told = view.wanted.connect([this](const std::vector<PageView::Wanted>& each) { wanted = each, ++asked; });
        view.show(std::vector<Size>(pages, Size{Width{width}, Height{height}}));
        draw();
    }
    render::DrawList draw() {
        render::DrawList dl;
        view.canvas(dl, room, node);
        return dl;
    }
    void send(const InputEvent& ev) { view.handle_canvas_input(ev, node, room); }
    void key(std::int32_t key) { send(KeyPress{key, 0}); }
    std::vector<std::size_t> pages() const {
        std::vector<std::size_t> found;
        for (const auto& each : wanted) found.push_back(each.page);
        return found;
    }
    float top(std::size_t page) const { return view.placed(page, room).origin.y.raw() - room.origin.y.raw(); }
};
using Pages = std::vector<std::size_t>;
}

TEST_CASE("the pages take the width there is, one under another, and those in sight are asked for first") {
    Rig rig(20);
    CHECK(rig.view.scale_in(room) == doctest::Approx(2));
    CHECK(rig.view.placed(0, room).origin.x.raw() == doctest::Approx(20));
    CHECK(rig.top(0) == doctest::Approx(20));
    CHECK(rig.top(1) == doctest::Approx(320));
    CHECK(rig.pages() == Pages{0, 1});
    CHECK(rig.wanted[0].scale == doctest::Approx(2));
    rig.view.go_to(9);
    rig.draw();
    CHECK(rig.pages() == Pages{9, 10, 8});
    CHECK(rig.view.current.get() == 9);
}

namespace {
struct Copied final : ui::Clipboard {
    mutable std::string text;
    void set_text(std::string utf8) const override { text = std::move(utf8); }
};

// Letters of 10 x 10 units, from (10, 10); a line ends with '\n'.
std::vector<widgets::PageLetter> typed(std::string_view text) {
    std::vector<widgets::PageLetter> letters;
    float x = 10, y = 10;
    for (char letter : text) {
        if (letter == '\n') {
            letters.back().text += letter;
            x = 10, y += 20;
            continue;
        }
        letters.push_back({{Point{X{x}, Y{y}}, Size{Width{10}, Height{10}}}, std::string(1, letter)});
        x += 10;
    }
    return letters;
}

struct Text : Rig {
    ui::Theme theme;
    Copied copied;
    Text() : Rig(3) {
        theme.clipboard = &copied;
        node.theme = &theme;
        view.set_text(0, typed("one two\nthree"));
        view.set_text(1, typed("four"));
    }
    // Where a place of a page is, in the view.
    Point at(std::size_t page, float x, float y) const {
        const float scale = view.scale_in(room);
        return view.placed(page, room).origin + Offset{DX{x * scale}, DY{y * scale}};
    }
    void press(Point at, std::uint8_t clicks = 1) { send(MouseButton{at, buttons::left, true, 0, clicks}); }
    void release(Point at) { send(MouseButton{at, buttons::left, false}); }
    void drag(Point from, Point to) {
        press(from);
        send(MouseMove{to});
        release(to);
    }
};
}

TEST_CASE("a drag over the text selects it, over lines and pages, and Ctrl+C copies it") {
    Text rig;
    const float top = rig.top(0);
    rig.drag(rig.at(0, 51, 15), rig.at(0, 29, 35));
    CHECK(rig.view.selected_text() == "two\nth");
    CHECK(rig.top(0) == doctest::Approx(top));   // the pages did not move
    rig.send(KeyPress{'c', mods::ctrl});
    CHECK(rig.copied.text == "two\nth");
    rig.drag(rig.at(1, 29, 15), rig.at(0, 41, 35));   // backwards
    CHECK(rig.view.selected_text() == "ee\nfo");
    rig.draw();
    rig.press(rig.at(0, 50, 100));   // beside the text
    CHECK(rig.view.selected_text().empty());
}

TEST_CASE("two clicks select a word, three a line, and a drag beside the text moves the pages") {
    Text rig;
    rig.press(rig.at(0, 15, 15), 2);
    CHECK(rig.view.selected_text() == "one");
    rig.press(rig.at(0, 15, 15), 3);
    CHECK(rig.view.selected_text() == "one two\n");
    rig.release(rig.at(0, 15, 15));
    const float top = rig.top(0);
    rig.drag(rig.at(0, 50, 100), rig.at(0, 50, 80));
    CHECK(rig.top(0) < top);
}

TEST_CASE("the pointer says where text can be selected") {
    Text rig;
    rig.send(MouseMove{rig.at(0, 15, 15)});
    CHECK(rig.node.visual_state.cursor == ui::CursorShape::Text);
    rig.send(MouseMove{rig.at(0, 50, 100)});
    CHECK(rig.node.visual_state.cursor == ui::CursorShape::Default);
}

TEST_CASE("the selected letters of a line are lit as one") {
    const widgets::PageText text{typed("one two\nthree")};
    REQUIRE(text.boxes(4, 9).size() == 2);
    CHECK(text.boxes(4, 9)[0].extent.w.raw() == doctest::Approx(30));
    CHECK(text.place_at(Point{X{500}, Y{12}}) == 7);   // past the end of a line, not on the next
    CHECK(widgets::PageText{}.place_at(Point{}) == 0);
}

TEST_CASE("a picture is asked for once, again for another size, and forgotten far away") {
    Rig rig(20);
    rig.draw();
    CHECK(rig.asked == 1);
    rig.view.set_picture(0, picture(), 2.f);
    rig.view.set_picture(1, picture(), 2.f);
    const auto images = [&] {
        const auto dl = rig.draw();
        return std::ranges::count_if(dl.commands, [](const auto& each) { return std::holds_alternative<render::ImageCmd>(each); });
    };
    CHECK(images() == 1);
    CHECK(rig.asked == 1);
    rig.view.set_scale(3.f);
    CHECK(images() == 1);   // the old one, larger, until the new one comes
    CHECK(rig.asked == 2);
    CHECK(rig.wanted[0].scale == doctest::Approx(3));
    rig.view.go_to(10);
    CHECK(images() == 0);
    rig.view.go_to(0);
    CHECK(images() == 0);
}

TEST_CASE("the wheel and the keys go through the pages, no further than they go") {
    Rig rig(3);   // 460 units high, 150 of them in sight
    rig.send(MouseScroll{room.center(), DX{0}, DY{-1}});
    CHECK(rig.top(0) == doctest::Approx(20 - 60));
    rig.key(keys::home);
    CHECK(rig.top(0) == doctest::Approx(20));
    rig.key(keys::page_down);
    CHECK(rig.top(0) == doctest::Approx(20 - 270));
    CHECK(rig.view.current.get() == 1);
    rig.key(keys::end);
    CHECK(rig.top(2) == doctest::Approx(0));
    rig.key(keys::page_down);
    CHECK(rig.top(2) == doctest::Approx(0));
    CHECK(rig.view.current.get() == 2);
}

TEST_CASE("Ctrl and the wheel zoom around what is under the pointer") {
    Rig rig(5);
    rig.view.go_to(2);
    const Point at{X{60}, Y{90}};
    const auto under = [&] {
        const Rect page = rig.view.placed(2, room);
        return std::pair{(at.x - page.origin.x).raw() / rig.view.scale_in(room), (at.y - page.origin.y).raw() / rig.view.scale_in(room)};
    };
    const auto before = under();
    rig.send(MouseScroll{at, DX{0}, DY{2}, mods::ctrl});
    CHECK(rig.view.scale_in(room) == doctest::Approx(2.88));
    CHECK(under().first == doctest::Approx(before.first));
    CHECK(under().second == doctest::Approx(before.second));
    rig.key('0');
    CHECK(rig.view.scale_in(room) == doctest::Approx(2));
}

TEST_CASE("a drag moves the pages, the bar goes far, and a click says where") {
    Rig rig(100);
    std::vector<PageView::Click> clicks;
    const auto told = rig.view.clicked.connect([&](const PageView::Click& click) { clicks.push_back(click); });
    const auto press = [&](float x, float y, bool down) { rig.send(MouseButton{Point{X{x}, Y{y}}, buttons::left, down, mods::ctrl}); };
    press(60, 200, true);
    rig.send(MouseMove{Point{X{60}, Y{150}}});
    press(60, 150, false);
    CHECK(rig.top(0) == doctest::Approx(-30));
    CHECK(clicks.empty());
    press(60, 150, true);
    press(60, 150, false);
    REQUIRE(clicks.size() == 1);
    CHECK(clicks[0].page == 0);
    CHECK(clicks[0].at.x.raw() == doctest::Approx(20));
    CHECK(clicks[0].at.y.raw() == doctest::Approx(80));
    CHECK(clicks[0].mods == mods::ctrl);
    press(225, 25, true);
    rig.send(MouseMove{Point{X{225}, Y{900}}});
    CHECK(rig.view.current.get() == 99);
}

TEST_CASE("a document written again keeps the place, and shows the old pages until the new ones come") {
    Rig rig(5);
    rig.view.go_to(3);
    rig.draw();
    rig.view.set_picture(3, picture(), 2.f);
    rig.view.set_marks(3, {Rect{Point{X{1}, Y{1}}, Size{Width{5}, Height{5}}}});
    const float top = rig.top(3);
    const int asked = rig.asked;
    rig.view.show(std::vector<Size>(6, Size{Width{100}, Height{140}}));
    const auto dl = rig.draw();
    CHECK(rig.top(3) == doctest::Approx(top));
    CHECK(rig.asked == asked + 1);
    CHECK(rig.pages().front() == 3);
    CHECK(std::ranges::any_of(dl.commands, [](const auto& each) { return std::holds_alternative<render::ImageCmd>(each); }));
    rig.view.show({Size{Width{100}, Height{140}}});
    rig.draw();
    CHECK(rig.view.current.get() == 0);
    rig.view.show({});
    CHECK(rig.draw().commands.empty());
    rig.key(keys::end);
}
