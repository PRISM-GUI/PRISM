#include <prism/widgets/page_view.hpp>

#include <prism/ui/clipboard.hpp>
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
constexpr float text_reach = 6.f;   // units beside a line of text where a drag still selects
// A page is white whatever the theme: so are these the same in all.
const Color paper = Color::rgba(255, 255, 255), marked = Color::rgba(255, 200, 0, 90), selected = Color::rgba(60, 120, 220, 90);

float clamped_origin(float place, float whole, float length) { return std::clamp(place, 0.f, std::max(0.f, whole - length)); }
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
    texts_.clear();
    selected_.set({});
    asked_.clear();
    drawn_.set(drawn_.get() + 1);
    move_to(place_.get(), seen_in_);
}

void PageView::set_picture(std::size_t page, Picture picture, float scale) {
    if (page >= pages_.size()) return;
    pictures_[page] = {std::move(picture), scale};
    drawn_.set(drawn_.get() + 1);
}

void PageView::set_text(std::size_t page, std::vector<PageLetter> letters) {
    if (page >= pages_.size()) return;
    texts_[page] = PageText{std::move(letters)};
    drawn_.set(drawn_.get() + 1);
}

void PageView::clear_selection() { selected_.set({}); }

bool PageView::is_selected(std::size_t page) const {
    const auto [from, to] = std::minmax(selected_.get().from, selected_.get().to);
    return from != to && from.page <= page && page <= to.page;
}

std::pair<std::size_t, std::size_t> PageView::selected_in(std::size_t page, std::size_t letters) const {
    if (!is_selected(page)) return {0, 0};
    const auto [from, to] = std::minmax(selected_.get().from, selected_.get().to);
    return {page == from.page ? from.letter : 0, page == to.page ? to.letter : letters};
}

std::string PageView::selected_text() const {
    std::string all;
    for (const auto& [page, text] : texts_) {
        const auto [from, to] = selected_in(page, text.size());
        const std::string of_page = text.text(from, to);
        if (!all.empty() && all.back() != '\n' && !of_page.empty()) all += '\n';
        all += of_page;
    }
    return all;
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
    const float x = widest_ <= width ? (widest_ - width) / 2.f : clamped_origin(place_.get().x + gap, whole, width) - gap;
    return {x, clamped_origin(place_.get().y, height(), bounds.extent.h.raw() / scale)};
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
        if (const auto marks = marks_.find(page); marks != marks_.end()) draw_places(dl, at, scale, marks->second, marked);
        if (const auto text = texts_.find(page); text != texts_.end() && is_selected(page)) {
            const auto [from, to] = selected_in(page, text->second.size());
            draw_places(dl, at, scale, text->second.boxes(from, to), selected);
        }
        if (node.theme) dl.rect_outline(at, node.theme->border);
    }
    if (node.theme && height() * scale > view.extent.h.raw())
        dl.rounded_rect(bar(view), node.theme->scrollbar_thumb, ui::scrollbar::track_width.raw() / 2.f);
    dl.clip_pop();

    const auto is_far = [&](std::size_t page) { return page + 2 < first || page > last + 2; };
    std::erase_if(pictures_, [&](const auto& each) { return is_far(each.first); });
    std::erase_if(texts_, [&](const auto& each) { return is_far(each.first) && !is_selected(each.first); });
    ask(view, first, last);
}

void PageView::draw_places(render::DrawList& dl, Rect page, float scale, const std::vector<Rect>& places, Color color) const {
    for (const Rect& each : places)
        dl.filled_rect({page.origin + Offset{DX{each.origin.x.raw() * scale}, DY{each.origin.y.raw() * scale}},
                        Size{Width{each.extent.w.raw() * scale}, Height{each.extent.h.raw() * scale}}}, color);
}

std::optional<PageView::Click> PageView::under(Point at, Rect bounds) const {
    for (std::size_t page = 0; page < pages_.size(); ++page) {
        const Rect place = placed(page, bounds);
        if (place.contains(at)) return nearest(at, bounds);
    }
    return std::nullopt;
}

PageView::Click PageView::nearest(Point at, Rect bounds) const {
    const float scale = scale_in(bounds), y = shown_place(bounds).y + (at.y - bounds.origin.y).raw() / scale;
    const auto next = std::upper_bound(tops_.begin(), tops_.end() - 1, y);
    const auto page = static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, next - tops_.begin() - 1));
    const Offset in = at - placed(page, bounds).origin;
    return {.page = page, .at = Point{X{in.dx.raw() / scale}, Y{in.dy.raw() / scale}}};
}

bool PageView::is_on_text(Point at, Rect bounds) const {
    const auto there = under(at, bounds);
    const auto text = there ? texts_.find(there->page) : texts_.end();
    return text != texts_.end() && text->second.holds(there->at, text_reach);
}

void PageView::select_at(Point at, std::uint8_t clicks, Rect bounds) {
    const Click there = nearest(at, bounds);
    const PageText& text = texts_.at(there.page);
    const std::size_t place = text.place_at(there.at);
    const auto [from, to] = clicks == 2 ? text.word_at(there.at) : clicks > 2 ? text.line_at(there.at) : std::pair{place, place};
    selected_.set({{there.page, from}, {there.page, to}});
}

void PageView::select_to(Point at, Rect bounds) {
    const Click there = nearest(at, bounds);
    if (const auto text = texts_.find(there.page); text != texts_.end())
        selected_.set({selected_.get().from, {there.page, text->second.place_at(there.at)}});
}

void PageView::handle_canvas_input(const InputEvent& ev, ui::WidgetNode& node, Rect bounds) {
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
            const bool on_text = !on_bar && is_on_text(button->position, bounds);
            if (on_text) select_at(button->position, button->clicks, bounds);
            else if (!on_bar) clear_selection();
            drag_ = Drag{button->position, place, on_bar, on_text};
            return;
        }
        const auto drag = std::exchange(drag_, std::nullopt);
        if (!drag || drag->bar || drag->moved) return;
        if (auto click = under(button->position, bounds)) {
            click->mods = button->mods;
            click->clicks = button->clicks;
            clicked.emit(*click);
        }
    } else if (const auto* over = std::get_if<MouseMove>(&ev); over && !drag_) {
        ui::set_node_cursor(node, is_on_text(over->position, bounds) ? ui::CursorShape::Text : ui::CursorShape::Default);
    } else if (const auto* move = std::get_if<MouseMove>(&ev)) {
        const Offset moved = move->position - drag_->from;
        drag_->moved = drag_->moved || moved.length() > still_px;
        if (!drag_->moved) return;
        if (drag_->bar) {
            const float room = bounds.extent.h.raw() - bar(bounds).extent.h.raw();
            if (room > 0.f) move_to({place.x, drag_->place.y + moved.dy.raw() / room * (height() - view_h)}, bounds);
        } else if (drag_->text) {
            const float below = move->position.y.raw() - bounds.origin.y.raw() - bounds.extent.h.raw();
            const float above = bounds.origin.y.raw() - move->position.y.raw();
            if (above > 0.f || below > 0.f) by(0.f, (above > 0.f ? -above : below) / scale);
            select_to(move->position, bounds);
        } else {
            move_to({drag_->place.x - moved.dx.raw() / scale, drag_->place.y - moved.dy.raw() / scale}, bounds);
        }
    } else if (const auto* key = std::get_if<KeyPress>(&ev)) {
        const bool shift = key->mods & mods::shift;
        if (key->key == 'c' && mods::shortcut(key->mods)) {
            if (std::string text = selected_text(); !text.empty() && node.theme && node.theme->clipboard) node.theme->clipboard->set_text(std::move(text));
        } else if (key->key == '+' || key->key == '=') zoom_at(bounds.center(), scale * zoom_step, bounds);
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
