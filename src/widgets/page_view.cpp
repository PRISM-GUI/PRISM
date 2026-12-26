#include <prism/widgets/page_view.hpp>

#include <prism/ui/context.hpp>
#include <prism/ui/layout.hpp>

#include <algorithm>
#include <cmath>

namespace prism::widgets {
using namespace prism::core;
using namespace prism::input;

namespace {
constexpr float zoom_step = 1.2f, wheel_px = 60.f, key_px = 60.f, still_px = 4.f;
constexpr float same_scale = 0.02f;   // a picture this near to the wanted size is not asked for again
const Color paper = Color::rgba(255, 255, 255);

float within(float place, float whole, float length) { return std::clamp(place, 0.f, std::max(0.f, whole - length)); }
} // namespace

void PageView::show(std::vector<Size> pages) {
    pages_ = std::move(pages);
    tops_.clear();
    widest_ = 0.f;
    float top = gap;
    for (const Size& page : pages_) {
        tops_.push_back(top);
        top += page.h.raw() + gap;
        widest_ = std::max(widest_, page.w.raw());
    }
    tops_.push_back(top);
    std::erase_if(pictures_, [&](const auto& each) { return each.first >= pages_.size(); });
    for (auto& [page, drawn] : pictures_) drawn.scale = 0.f;   // of the old document: asked for again
    marks_.clear();
    asked_.clear();
    drawn_.set(drawn_.get() + 1);
    move_to(place_.get(), seen_in_);
}

void PageView::set_picture(std::size_t page, Picture picture, float scale) {
    if (page >= pages_.size()) return;
    pictures_[page] = {std::move(picture), scale};
    drawn_.set(drawn_.get() + 1);
}

void PageView::set_marks(std::size_t page, std::vector<Rect> marks) {
    if (marks.empty()) marks_.erase(page);
    else marks_[page] = std::move(marks);
    drawn_.set(drawn_.get() + 1);
}

void PageView::clear_marks() {
    if (marks_.empty()) return;
    marks_.clear();
    drawn_.set(drawn_.get() + 1);
}

float PageView::scale_in(Rect bounds) const {
    if (!zoom.get().fits || widest_ <= 0.f) return zoom.get().scale;
    const float room = bounds.extent.w.raw() - 2.f * ui::scrollbar::strip.raw();   // the bar covers no page
    return std::clamp(room / widest_, smallest, largest_fit);
}

PageView::Place PageView::shown_place(Rect bounds) const {
    const float scale = scale_in(bounds);
    const float width = bounds.extent.w.raw() / scale, whole = widest_ + 2.f * gap;
    const float x = widest_ <= width ? (widest_ - width) / 2.f : within(place_.get().x + gap, whole, width) - gap;
    return {x, within(place_.get().y, height(), bounds.extent.h.raw() / scale)};
}

Rect PageView::placed(std::size_t page, Rect bounds) const {
    const float scale = scale_in(bounds);
    const Place at = shown_place(bounds);
    const Size size = pages_[page];
    const float left = (widest_ - size.w.raw()) / 2.f;   // a narrower one in the middle of the others
    return {bounds.origin + Offset{DX{(left - at.x) * scale}, DY{(tops_[page] - at.y) * scale}},
            Size{Width{size.w.raw() * scale}, Height{size.h.raw() * scale}}};
}

void PageView::move_to(Place place, Rect bounds) {
    place_.set(place);
    if (bounds.extent.h.raw() > 0.f) place_.set(shown_place(bounds));   // no further than the pages go
    if (pages_.empty()) return current.set(0);
    const float scale = scale_in(bounds);
    const float read = place_.get().y + bounds.extent.h.raw() / scale / 3.f;
    const auto next = std::upper_bound(tops_.begin(), tops_.end() - 1, read);
    current.set(static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, next - tops_.begin() - 1)));
}

void PageView::go_to(std::size_t page, float y) {
    if (pages_.empty()) return;
    page = std::min(page, pages_.size() - 1);
    move_to({place_.get().x, tops_[page] - gap + y}, seen_in_);
}

void PageView::set_scale(float scale) {
    if (std::isfinite(scale) && scale > 0.f) zoom_at(seen_in_.center(), scale, seen_in_);
}

void PageView::zoom_at(Point at, float scale, Rect bounds) {
    const float before = scale_in(bounds);
    const Place place = shown_place(bounds);
    scale = std::clamp(scale, smallest, largest);
    const Offset in = at - bounds.origin;
    zoom.set({scale, false});
    move_to({place.x + in.dx.raw() / before - in.dx.raw() / scale, place.y + in.dy.raw() / before - in.dy.raw() / scale}, bounds);
}

Rect PageView::bar(Rect bounds) const {
    const float scale = scale_in(bounds);
    return ui::scrollbar::thumb(bounds, Height{height() * scale}, DY{shown_place(bounds).y * scale});
}

void PageView::ask(Rect bounds, std::size_t first, std::size_t last) {
    const float scale = scale_in(bounds);
    std::vector<Wanted> lacking;
    const auto want = [&](std::size_t page) {
        const auto drawn = pictures_.find(page);
        if (drawn == pictures_.end() || std::abs(drawn->second.scale / scale - 1.f) > same_scale) lacking.push_back({page, scale});
    };
    for (std::size_t page = first; page <= last; ++page) want(page);
    if (last + 1 < pages_.size()) want(last + 1);   // the next to be read, and the one before
    if (first > 0) want(first - 1);
    const bool all_asked = std::ranges::all_of(lacking, [&](const Wanted& each) { return std::ranges::contains(asked_, each); });
    if (all_asked) return;
    asked_ = std::move(lacking);
    wanted.emit(asked_);
}

void PageView::canvas(render::DrawList& dl, Rect bounds, const ui::WidgetNode& node) {
    seen_in_ = bounds;
    if (pages_.empty() || bounds.extent.h.raw() <= 0.f || bounds.extent.w.raw() <= 0.f) return;
    const Rect view{Point{}, bounds.extent};
    const float scale = scale_in(view), top = shown_place(view).y, bottom = top + view.extent.h.raw() / scale;
    const auto page_at = [&](float y) {
        const auto next = std::upper_bound(tops_.begin(), tops_.end() - 1, y);
        return static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, next - tops_.begin() - 1));
    };
    const std::size_t last = page_at(bottom);
    std::size_t first = page_at(top);
    if (first < last && tops_[first] + pages_[first].h.raw() <= top) ++first;   // only the space under it is in sight

    dl.clip_push(view.origin, view.extent);
    for (std::size_t page = first; page <= last; ++page) {
        const Rect at = placed(page, view);
        dl.filled_rect(at, paper);
        if (const auto drawn = pictures_.find(page); drawn != pictures_.end() && drawn->second.picture) dl.image(drawn->second.picture, at);
        if (const auto marks = marks_.find(page); marks != marks_.end())
            for (const Rect& mark : marks->second)
                dl.filled_rect({at.origin + Offset{DX{mark.origin.x.raw() * scale}, DY{mark.origin.y.raw() * scale}},
                                Size{Width{mark.extent.w.raw() * scale}, Height{mark.extent.h.raw() * scale}}},
                               Color::rgba(255, 200, 0, 90));
        if (node.theme) dl.rect_outline(at, node.theme->border);
    }
    if (node.theme && height() * scale > view.extent.h.raw())
        dl.rounded_rect(bar(view), node.theme->scrollbar_thumb, ui::scrollbar::track_width.raw() / 2.f);
    dl.clip_pop();

    std::erase_if(pictures_, [&](const auto& each) { return each.first + 2 < first || each.first > last + 2; });
    ask(view, first, last);
}

std::optional<PageView::Click> PageView::under(Point at, Rect bounds) const {
    for (std::size_t page = 0; page < pages_.size(); ++page) {
        const Rect place = placed(page, bounds);
        if (!place.contains(at)) continue;
        const Offset in = at - place.origin;
        const float scale = scale_in(bounds);
        return Click{.page = page, .at = Point{X{in.dx.raw() / scale}, Y{in.dy.raw() / scale}}};
    }
    return std::nullopt;
}

void PageView::handle_canvas_input(const InputEvent& ev, ui::WidgetNode&, Rect bounds) {
    if (pages_.empty()) return;
    const float scale = scale_in(bounds), view_h = bounds.extent.h.raw() / scale;
    const Place place = shown_place(bounds);
    const auto by = [&](float dx, float dy) { move_to({place.x + dx, place.y + dy}, bounds); };
    if (const auto* wheel = std::get_if<MouseScroll>(&ev)) {
        if (wheel->mods & (mods::ctrl | mods::gui)) zoom_at(wheel->position, scale * std::pow(zoom_step, wheel->dy.raw()), bounds);
        else if (wheel->mods & mods::shift) by(-wheel->dy.raw() * wheel_px / scale, 0.f);
        else by(wheel->dx.raw() * wheel_px / scale, -wheel->dy.raw() * wheel_px / scale);
    } else if (const auto* button = std::get_if<MouseButton>(&ev); button && button->button == buttons::left) {
        if (button->pressed) {
            const bool on_bar = height() > view_h && button->position.x.raw() >= bar(bounds).origin.x.raw();
            drag_ = Drag{button->position, place, on_bar};
            return;
        }
        const auto drag = std::exchange(drag_, std::nullopt);
        if (!drag || drag->bar || drag->moved) return;
        if (auto click = under(button->position, bounds)) {
            click->mods = button->mods;
            click->clicks = button->clicks;
            clicked.emit(*click);
        }
    } else if (const auto* move = std::get_if<MouseMove>(&ev); move && drag_) {
        const Offset moved = move->position - drag_->from;
        drag_->moved = drag_->moved || moved.length() > still_px;
        if (!drag_->moved) return;
        if (drag_->bar) {
            const float room = bounds.extent.h.raw() - bar(bounds).extent.h.raw();
            if (room > 0.f) move_to({place.x, drag_->place.y + moved.dy.raw() / room * (height() - view_h)}, bounds);
        } else {
            move_to({drag_->place.x - moved.dx.raw() / scale, drag_->place.y - moved.dy.raw() / scale}, bounds);
        }
    } else if (const auto* key = std::get_if<KeyPress>(&ev)) {
        const bool shift = key->mods & mods::shift;
        if (key->key == '+' || key->key == '=') zoom_at(bounds.center(), scale * zoom_step, bounds);
        else if (key->key == '-') zoom_at(bounds.center(), scale / zoom_step, bounds);
        else if (key->key == '0') fit();
        else if (key->key == '1') zoom_at(bounds.center(), 1.f, bounds);
        else if (key->key == keys::up) by(0.f, -key_px / scale);
        else if (key->key == keys::down) by(0.f, key_px / scale);
        else if (key->key == keys::left) by(-key_px / scale, 0.f);
        else if (key->key == keys::right) by(key_px / scale, 0.f);
        else if (key->key == keys::page_up || (key->key == keys::space && shift)) by(0.f, -0.9f * view_h);
        else if (key->key == keys::page_down || key->key == keys::space) by(0.f, 0.9f * view_h);
        else if (key->key == keys::home) move_to({place.x, 0.f}, bounds);
        else if (key->key == keys::end) move_to({place.x, height()}, bounds);
    }
}

} // namespace prism::widgets
