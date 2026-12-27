#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/widgets/image_view.hpp>

using namespace prism;
using namespace prism::core;
using namespace prism::input;
using prism::widgets::ImageView;

namespace {
const Rect room{Point{X{10}, Y{20}}, Size{Width{200}, Height{100}}};

auto picture(int width, int height) {
    return *render::Image::from_rgba(width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width * height) * 4));
}

struct Rig {
    ImageView view;
    ui::WidgetNode node;
    void send(const InputEvent& ev) { view.handle_canvas_input(ev, node, room); }
    Rect at() const { return view.placed(room); }
    // The place in the picture, in its pixels, under a point of the view.
    std::pair<float, float> under(Point p) const {
        return {(p.x - at().origin.x).raw() / view.scale_in(room), (p.y - at().origin.y).raw() / view.scale_in(room)};
    }
};
}

TEST_CASE("a large picture is shown whole, a small one at its size, both in the middle") {
    Rig rig;
    rig.view.show(picture(800, 200));
    CHECK(rig.view.scale_in(room) == doctest::Approx(0.25));
    CHECK(rig.at().origin.x.raw() == doctest::Approx(10));
    CHECK(rig.at().origin.y.raw() == doctest::Approx(45));
    rig.view.show(picture(20, 10));
    CHECK(rig.view.scale_in(room) == 1.f);
    CHECK(rig.at().origin.x.raw() == doctest::Approx(100));
}

TEST_CASE("the wheel zooms around what is under the pointer") {
    Rig rig;
    rig.view.show(picture(800, 800));
    const Point at{X{80}, Y{60}};
    rig.view.set_scale(1.f);
    const auto before = rig.under(at);
    rig.send(MouseScroll{at, DX{0}, DY{3}});
    CHECK(rig.view.scale_in(room) > 1.5f);
    CHECK(rig.under(at).first == doctest::Approx(before.first));
    CHECK(rig.under(at).second == doctest::Approx(before.second));
    rig.send(MouseScroll{at, DX{0}, DY{-1000}});
    CHECK(rig.view.scale_in(room) == ImageView::smallest);
}

TEST_CASE("a drag moves the picture, never past its edges") {
    Rig rig;
    rig.view.show(picture(800, 800));
    rig.view.set_scale(1.f);
    const Rect before = rig.at();
    rig.send(MouseButton{Point{X{100}, Y{70}}, buttons::left, true});
    rig.send(MouseMove{Point{X{60}, Y{80}}});
    CHECK((rig.at().origin.x - before.origin.x).raw() == doctest::Approx(-40));
    CHECK((rig.at().origin.y - before.origin.y).raw() == doctest::Approx(10));
    rig.send(MouseMove{Point{X{5000}, Y{5000}}});
    CHECK(rig.at().origin.x.raw() == doctest::Approx(10));
    CHECK(rig.at().origin.y.raw() == doctest::Approx(20));
    rig.send(MouseButton{Point{X{5000}, Y{5000}}, buttons::left, false});
    rig.send(MouseMove{Point{X{0}, Y{0}}});
    CHECK(rig.at().origin.x.raw() == doctest::Approx(10));
}

TEST_CASE("a double click goes from all of it to its real size and back") {
    Rig rig;
    rig.view.show(picture(800, 800));
    rig.send(MouseButton{Point{X{100}, Y{70}}, buttons::left, true, 0, 2});
    CHECK(rig.view.scale_in(room) == 1.f);
    rig.send(MouseButton{Point{X{100}, Y{70}}, buttons::left, true, 0, 2});
    CHECK(rig.view.zoom.get().fits);
}

TEST_CASE("another picture of the same size keeps the zoom; of another size, it is shown whole") {
    Rig rig;
    rig.view.show(picture(800, 800));
    rig.view.set_scale(4.f);
    rig.view.show(picture(800, 800));
    CHECK(rig.view.scale_in(room) == 4.f);
    rig.view.show(picture(400, 800));
    CHECK(rig.view.zoom.get().fits);
    rig.view.show(nullptr);
    rig.send(MouseScroll{Point{}, DX{0}, DY{1}});
    CHECK(rig.view.zoom.get().fits);
}

TEST_CASE("a place in the picture is clicked by a press that does not move, and says what it is") {
    Rig rig;
    std::vector<std::size_t> clicked;
    const auto heard = rig.view.spot_clicked.connect([&](std::size_t spot) { clicked.push_back(spot); });
    rig.view.show(picture(400, 200));   // drawn at half its size, from (10, 20)
    const Rect all{Point{}, Size{Width{400}, Height{200}}};
    const Rect button{Point{X{100}, Y{40}}, Size{Width{80}, Height{40}}};
    rig.view.set_spots({{all, "Lab"}, {button, "Lab::start"}});
    const Point inside{X{65}, Y{45}}, beside{X{150}, Y{100}};
    CHECK(rig.view.tooltip_at(inside, room) == "Lab::start");   // the last of those there
    CHECK(rig.view.tooltip_at(beside, room) == "Lab");
    CHECK(rig.view.tooltip_at(Point{X{5}, Y{5}}, room).empty());

    auto press = [&](Point from, Point to) {
        rig.send(MouseButton{from, buttons::left, true});
        rig.send(MouseMove{to});
        rig.send(MouseButton{to, buttons::left, false});
    };
    press(inside, inside + Offset{DX{2}, DY{1}});
    CHECK(clicked == std::vector<std::size_t>{1});
    press(inside, inside + Offset{DX{20}, DY{0}});   // the picture was dragged
    CHECK(clicked.size() == 1);
    press(beside, beside);
    CHECK(clicked == std::vector<std::size_t>{1, 0});

    rig.send(MouseMove{inside});
    CHECK(rig.node.visual_state.cursor == ui::CursorShape::Pointer);
    render::DrawList with, without;
    const ui::Theme theme = ui::light_theme();
    rig.node.theme = &theme;
    rig.view.canvas(with, room, rig.node);
    rig.send(MouseLeave{});
    CHECK(rig.node.visual_state.cursor == ui::CursorShape::Default);
    rig.view.canvas(without, room, rig.node);
    CHECK(with.size() > without.size());   // its outline

    rig.view.show_spot(1);
    render::DrawList shown;
    rig.view.canvas(shown, room, rig.node);
    CHECK(shown.size() > without.size());   // outlined without the pointer
    CHECK(rig.view.zoom.get().fits);

    rig.view.set_scale(4.f);
    rig.view.show_spot(1);   // at 100, 40 and 80 x 40: its middle comes to the middle of the view
    CHECK(rig.under(room.center()).first == doctest::Approx(140));
    CHECK(rig.under(room.center()).second == doctest::Approx(60));
    rig.view.show_spot(7);   // none has this number
    CHECK(rig.under(room.center()).first == doctest::Approx(140));
    render::DrawList none;
    rig.view.canvas(none, room, rig.node);
    CHECK(none.size() == without.size());

    rig.view.show(picture(400, 200));
    CHECK(rig.view.tooltip_at(inside, room).empty());   // the places were those of the picture before
}
