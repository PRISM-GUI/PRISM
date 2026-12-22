#include "find_box.hpp"

#include <prism/ui/delegate.hpp>

#include <algorithm>

namespace prism::term {
namespace {

using namespace core;
using Part = FindBox::Part;

constexpr float margin = 8.f, pad = 4.f, gap = 4.f, row = 24.f;
constexpr float button_w = 24.f, box_max = 220.f, box_min = 40.f;
constexpr float box_text = 14.f, button_text = 13.f, count_text = 12.f;

std::string_view button_label(Part part) {
    return part == Part::older ? "\xe2\x86\x91" : part == Part::newer ? "\xe2\x86\x93" : "\xc3\x97";
}

Point text_corner(Rect r, float text_w, float size, const ui::Theme& t) {
    return {r.origin.x + DX{(r.extent.w.raw() - text_w) / 2.f}, r.origin.y + DY{(r.extent.h.raw() - ui::line_height(t.measurer, size)) / 2.f}};
}

void draw_query(render::DrawList& dl, const ui::TextEdit& query, bool typing, Rect r, const ui::Theme& t) {
    if (typing) return ui::draw_line_editor(dl, query, false, r, box_text, t);
    ui::delegate_detail::fill_box(dl, r, t.surface, t.corner_radius);
    dl.clip_push(r.origin, r.extent);
    dl.text(query.text, Point{X{ui::line_editor_pad}, Y{ui::line_editor_text_y(row, box_text)}}, box_text, t.text);
    dl.clip_pop();
    ui::delegate_detail::outline_box(dl, r, t.border, 1.f, t.corner_radius);
}

void draw_button(render::DrawList& dl, Part part, Rect r, const ui::Theme& t) {
    const auto label = button_label(part);
    ui::delegate_detail::fill_box(dl, r, t.surface_hover, t.corner_radius);
    dl.text(std::string{label}, text_corner(r, ui::text_width(t.measurer, label, button_text), button_text, t), button_text, t.text);
}

} // namespace

std::string count_label(std::string_view query, const Emulator::Found& found) {
    if (query.empty()) return {};
    if (found.count == 0) return "No results";
    return std::to_string(found.count - found.current.value_or(0)) + " of " + std::to_string(found.count);
}

void FindBox::draw(render::DrawList& dl, Size view, const Emulator::Found& found, const ui::Theme& t) {
    measurer_ = t.measurer;
    const std::string count = count_label(query.text, found);
    // Never narrower than "No results", so that typing does not move the bar.
    const float widest = std::max(ui::text_width(t.measurer, count, count_text), ui::text_width(t.measurer, "No results", count_text));
    const float room = view.w.raw() - 2.f * margin, buttons = 2.f * pad + 3.f * button_w + 4.f * gap;
    const float count_w = room >= box_min + widest + buttons ? widest : 0.f;   // a narrow terminal shows no count
    const float rest = count_w + buttons;
    const float box_w = std::clamp(room - rest, box_min, box_max);
    const float width = box_w + rest;
    bar_ = {Point{X{std::max(0.f, view.w.raw() - margin - width)}, Y{margin}}, Size{Width{width}, Height{row + 2.f * pad}}};

    float x = bar_.origin.x.raw() + pad;
    const auto place = [&](Part part, float w) {
        const Rect r{Point{X{x}, Y{margin + pad}}, Size{Width{w}, Height{row}}};
        x += w + gap;
        return std::pair{part, r};
    };
    parts_ = {place(Part::query, box_w), place(Part::count, count_w), place(Part::older, button_w), place(Part::newer, button_w),
              place(Part::close, button_w)};

    ui::delegate_detail::fill_box(dl, bar_, t.popup_bg, t.corner_radius);
    ui::delegate_detail::outline_box(dl, bar_, t.popup_border, 1.f, t.corner_radius);
    for (const auto& [part, r] : parts_) {
        if (part == Part::query) draw_query(dl, query, typing, r, t);
        else if (part == Part::count && r.extent.w.raw() > 0.f)
            dl.text(count, text_corner(r, ui::text_width(t.measurer, count, count_text), count_text, t), count_text,
                    found.count == 0 ? t.error : t.text_muted);
        else if (part != Part::count) draw_button(dl, part, r, t);
    }
}

Part FindBox::part_at(Point p) const {
    if (!bar_.contains(p)) return Part::none;
    const auto hit = std::ranges::find_if(parts_, [&](const auto& part) { return part.second.contains(p); });
    return hit == parts_.end() ? Part::bar : hit->first;
}

void FindBox::place_caret(Point p) {
    const Rect box = parts_.front().second;
    const float scroll = typing ? ui::line_editor_scroll(measurer_, query, box.extent.w.raw(), box_text) : 0.f;
    const float inside = p.x.raw() - box.origin.x.raw() - ui::line_editor_pad + scroll;
    query.cursor = query.anchor = ui::logical_index_at(measurer_, query.text, box_text, inside);
}

} // namespace prism::term
