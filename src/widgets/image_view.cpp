#include <prism/widgets/image_view.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace prism::widgets {
using namespace prism::core;
using namespace prism::input;

namespace {
constexpr float wheel_step = 1.2f;
constexpr float still = 4.f;   // a press that moves less than that is a click

// The middle that keeps `length` of a picture `whole` long (both on screen) covering the view, or centred when smaller.
float covered_middle(float middle, float whole, float length) {
    if (whole <= length) return 0.5f;
    const float half = length / 2.f / whole;
    return std::clamp(middle, half, 1.f - half);
}
} // namespace

Size ImageView::size() const {
    const auto& picture = image.get();
    return picture ? Size{Width{static_cast<float>(picture->width())}, Height{static_cast<float>(picture->height())}} : Size{};
}

float ImageView::scale_in(Rect bounds) const {
    const Size whole = size();
    if (!zoom.get().fits || whole.w.raw() <= 0.f || whole.h.raw() <= 0.f) return zoom.get().scale;
    return std::max(smallest, std::min({1.f, bounds.extent.w.raw() / whole.w.raw(), bounds.extent.h.raw() / whole.h.raw()}));
}

Rect ImageView::placed(Rect bounds) const {
    const float scale = scale_in(bounds);
    const float w = size().w.raw() * scale, h = size().h.raw() * scale;
    const Point middle = bounds.center();
    const Middle at{covered_middle(middle_.get().x, w, bounds.extent.w.raw()), covered_middle(middle_.get().y, h, bounds.extent.h.raw())};
    return {Point{middle.x - DX{at.x * w}, middle.y - DY{at.y * h}}, Size{Width{w}, Height{h}}};
}

void ImageView::show(ImagePtr picture) { show(std::move(picture), nullptr); }

void ImageView::show(ImagePtr picture, std::shared_ptr<render::MovingPicture> moving) {
    const Size before = size();
    moving_ = std::move(moving);
    set_spots({});
    image.set(std::move(picture));
    if (size() == before) return;
    middle_.set({});
    fit();
}

void ImageView::set_spots(std::vector<Spot> spots) {
    spots_ = std::move(spots);
    under_pointer_.set(std::nullopt);
    shown_.set(std::nullopt);
}

void ImageView::show_spot(std::optional<std::size_t> spot) {
    shown_.set(spot && *spot < spots_.size() ? spot : std::nullopt);
    if (!shown_.get() || !image.get()) return;
    const Point middle = spots_[*shown_.get()].area.center();
    middle_.set({middle.x.raw() / size().w.raw(), middle.y.raw() / size().h.raw()});
}

std::optional<std::size_t> ImageView::spot_at(Point at, Rect bounds) const {
    const float scale = scale_in(bounds);
    const Offset in = at - placed(bounds).origin;
    const Point pixel{X{in.dx.raw() / scale}, Y{in.dy.raw() / scale}};
    for (std::size_t i = spots_.size(); i-- > 0;)
        if (spots_[i].area.contains(pixel)) return i;
    return std::nullopt;
}

std::string ImageView::tooltip_at(Point at, Rect bounds) const {
    const auto spot = spot_at(at, bounds);
    return spot ? spots_[*spot].tip : std::string{};
}

void ImageView::point_at(std::optional<std::size_t> spot, ui::WidgetNode& node) {
    if (spots_.empty()) return;
    under_pointer_.set(spot);
    ui::set_node_cursor(node, spot ? ui::CursorShape::Pointer : ui::CursorShape::Default);
}

void ImageView::set_scale(float scale) {
    if (std::isfinite(scale) && scale > 0.f) zoom.set({std::clamp(scale, smallest, largest), false});
}

void ImageView::move_to(Middle middle, float scale, Rect bounds) {
    middle_.set({covered_middle(middle.x, size().w.raw() * scale, bounds.extent.w.raw()),
                 covered_middle(middle.y, size().h.raw() * scale, bounds.extent.h.raw())});
}

void ImageView::zoom_at(Point at, float scale, Rect bounds) {
    const Rect before = placed(bounds);
    if (before.extent.w.raw() <= 0.f || before.extent.h.raw() <= 0.f) return;
    scale = std::clamp(scale, smallest, largest);
    const float under_x = (at.x - before.origin.x).raw() / before.extent.w.raw();
    const float under_y = (at.y - before.origin.y).raw() / before.extent.h.raw();
    const Offset from_middle = at - bounds.center();
    zoom.set({scale, false});
    move_to({under_x - from_middle.dx.raw() / (size().w.raw() * scale), under_y - from_middle.dy.raw() / (size().h.raw() * scale)},
            scale, bounds);
}

void ImageView::canvas(render::DrawList& dl, Rect bounds, const ui::WidgetNode& node) {
    if (!image.get()) return;
    const Rect drawn = placed(Rect{Point{}, bounds.extent});
    dl.clip_push(bounds.origin, bounds.extent);
    dl.image(moving_ ? moving_->at(std::chrono::steady_clock::now()) : image.get(), drawn);
    for (const auto spot : {shown_.get(), under_pointer_.get()})
        if (spot && *spot < spots_.size()) outline(dl, spots_[*spot], drawn.origin, scale_in(bounds), *node.theme);
    dl.clip_pop();
}

void ImageView::outline(render::DrawList& dl, const Spot& spot, Point from, float scale, const ui::Theme& theme) const {
    const Offset in{DX{spot.area.origin.x.raw() * scale}, DY{spot.area.origin.y.raw() * scale}};
    dl.rect_outline(Rect{from + in, spot.area.extent * scale}, theme.accent, 2.f);
}

void ImageView::handle_canvas_input(const InputEvent& ev, ui::WidgetNode& node, Rect bounds) {
    if (!image.get()) return;
    const float scale = scale_in(bounds);
    if (const auto* wheel = std::get_if<MouseScroll>(&ev)) {
        zoom_at(wheel->position, scale * std::pow(wheel_step, wheel->dy.raw()), bounds);
    } else if (const auto* button = std::get_if<MouseButton>(&ev); button && button->button == buttons::left) {
        const auto ended = std::exchange(drag_, std::nullopt);
        if (!button->pressed) {
            const auto spot = ended && !ended->has_moved ? spot_at(button->position, bounds) : std::nullopt;
            if (spot) spot_clicked.emit(*spot);
            return;
        }
        if (button->clicks == 2) {
            if (zoom.get().fits && scale < 1.f) zoom_at(button->position, 1.f, bounds);
            else fit();
            return;
        }
        drag_ = Drag{button->position, middle_.get()};
    } else if (std::holds_alternative<MouseLeave>(ev)) {
        point_at(std::nullopt, node);
    } else if (const auto* move = std::get_if<MouseMove>(&ev); move && !drag_) {
        point_at(spot_at(move->position, bounds), node);
    } else if (move) {
        const Offset by = move->position - drag_->from;
        drag_->has_moved = drag_->has_moved || std::hypot(by.dx.raw(), by.dy.raw()) >= still;
        if (!drag_->has_moved) return;
        move_to({drag_->middle.x - by.dx.raw() / (size().w.raw() * scale), drag_->middle.y - by.dy.raw() / (size().h.raw() * scale)},
                scale, bounds);
    } else if (const auto* key = std::get_if<KeyPress>(&ev)) {
        if (key->key == '+' || key->key == '=') zoom_at(bounds.center(), scale * wheel_step, bounds);
        else if (key->key == '-') zoom_at(bounds.center(), scale / wheel_step, bounds);
        else if (key->key == '0') fit();
        else if (key->key == '1') zoom_at(bounds.center(), 1.f, bounds);
    }
}

} // namespace prism::widgets
