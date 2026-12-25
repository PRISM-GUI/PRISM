#pragma once
#include <prism/core/field.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/render/moving_picture.hpp>
#include <prism/ui/widget_node.hpp>

#include <memory>
#include <tuple>

// A picture to look at closely: the wheel zooms where the pointer is, a drag moves it, a double click goes from all of
// it to its real size and back. Placed with vb.canvas(view). For a picture that is only shown, see ui::Picture.
namespace prism::widgets {

using ImagePtr = std::shared_ptr<const render::Image>;

struct ImageView {
    core::Field<ImagePtr> image{};
    // How large a pixel of the picture is drawn. `fits`: as large as the room there is, but no larger than 1.
    struct Zoom {
        float scale = 1.f;
        bool fits = true;
        bool operator==(const Zoom&) const = default;
    };
    core::Field<Zoom> zoom{};

    // Another picture of the same size keeps the zoom and the place (the next frame of a plot being worked on).
    void show(ImagePtr picture);
    // The same for one that plays; `first` is what it shows first, or any picture as large.
    void show(ImagePtr first, std::shared_ptr<render::MovingPicture> moving);
    void fit() { zoom.set({}); }
    // Around the middle of what is shown; kept between `smallest` and `largest`.
    void set_scale(float scale);

    // Where the picture is drawn in `bounds`.
    core::Rect placed(core::Rect bounds) const;
    float scale_in(core::Rect bounds) const;

    auto watched_fields() { return std::tie(image, zoom, middle_); }
    std::optional<render::MovingPicture::time_point> moves_at() const { return moving_ ? moving_->next() : std::nullopt; }
    void canvas(render::DrawList& dl, core::Rect bounds, const ui::WidgetNode& node);
    void handle_canvas_input(const input::InputEvent& ev, ui::WidgetNode& node, core::Rect bounds);

    static constexpr float smallest = 0.01f, largest = 64.f;

private:
    // The place in the picture, as a share of its width and height, drawn in the middle of the view.
    struct Middle {
        float x = 0.5f, y = 0.5f;
        bool operator==(const Middle&) const = default;
    };
    core::Size size() const;
    void zoom_at(core::Point at, float scale, core::Rect bounds);
    void move_to(Middle middle, float scale, core::Rect bounds);

    core::Field<Middle> middle_{};
    std::shared_ptr<render::MovingPicture> moving_{};
    struct Drag {
        core::Point from{};
        Middle middle{};
    };
    std::optional<Drag> drag_{};
};

} // namespace prism::widgets
