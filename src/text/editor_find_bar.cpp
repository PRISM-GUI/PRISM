// The find bar's look and its clicks: drawn over the view's top right corner, as the completion
// list is drawn over the text (editor.cpp holds its keys).
#include <prism/text/editor.hpp>

#include <prism/ui/delegate.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace prism::text {

namespace {
using Part = Editor::FindPart;
using Placed = std::vector<std::pair<Part, core::Rect>>;

constexpr float margin = 8.f, pad = 4.f, gap = 4.f;
constexpr float toggle_w = 26.f, arrow_w = 24.f, count_w = 64.f;
constexpr float box_max = 220.f, box_min = 60.f;
constexpr float box_text = 14.f, button_text = 13.f, count_text = 12.f;

struct Item {
    Part part;
    float width;
};

std::string_view label(Part part) {
    switch (part) {
        case Part::case_sensitive: return "Aa";
        case Part::whole_word: return "ab";
        case Part::fuzzy: return "~";
        case Part::previous: return "\xe2\x86\x91";
        case Part::next: return "\xe2\x86\x93";
        case Part::close: return "\xc3\x97";
        case Part::replace_one: return "Replace";
        case Part::replace_all: return "Replace all";
        default: return {};
    }
}

float button_width(const ui::TextMeasurer* m, Part part) {
    return ui::text_width(m, label(part), button_text) + 16.f;
}

// One row's parts side by side from x = pad, `h` tall, the top at y.
Placed place_row(std::span<const Item> items, float y, float h) {
    Placed out;
    float x = pad;
    for (const auto& i : items) {
        out.push_back({i.part, core::Rect{core::Point{core::X{x}, core::Y{y}}, core::Size{core::Width{i.width}, core::Height{h}}}});
        x += i.width + gap;
    }
    return out;
}

float right_edge(const Placed& row) {
    const auto& r = row.back().second;
    return r.origin.x.raw() + r.extent.w.raw() + pad;
}

Placed shifted(Placed parts, core::Point by) {
    for (auto& [part, r] : parts) r.origin = core::Point{r.origin.x + core::DX{by.x.raw()}, r.origin.y + core::DY{by.y.raw()}};
    return parts;
}

// The query box takes what the row's other parts leave, between box_min and box_max.
float box_width(float available, float others) { return std::clamp(available - others, box_min, box_max); }

bool is_box(Part part) { return part == Part::query || part == Part::replacement; }

using ui::delegate_detail::fill_box;
using ui::delegate_detail::outline_box;

bool is_on(const FindBar& bar, Part part) {
    switch (part) {
        case Part::case_sensitive: return bar.options.case_sensitive;
        case Part::whole_word: return bar.options.whole_word;
        case Part::fuzzy: return bar.options.fuzzy;
        default: return false;
    }
}

bool is_inert(const FindBar& bar, Part part) {
    return bar.options.fuzzy && (part == Part::replace_one || part == Part::replace_all);
}

float centered(const ui::Theme& t, core::Rect r, float size) {
    return r.origin.y.raw() + (r.extent.h.raw() - ui::line_height(t.measurer, size)) / 2.f;
}

void draw_button(render::DrawList& dl, const FindBar& bar, Part part, core::Rect r, const ui::Theme& t) {
    const bool on = is_on(bar, part), inert = is_inert(bar, part);
    fill_box(dl, r, on ? t.accent : t.surface_hover, t.corner_radius);
    const auto text = label(part);
    const float x = r.origin.x.raw() + (r.extent.w.raw() - ui::text_width(t.measurer, text, button_text)) / 2.f;
    dl.text(std::string(text), core::Point{core::X{x}, core::Y{centered(t, r, button_text)}}, button_text,
            on ? t.text_on_primary : inert ? t.text_muted : t.text);
}

void draw_box(render::DrawList& dl, const FindBar& bar, Part part, core::Rect r, const ui::Theme& t) {
    const bool query = part == Part::query;
    const auto& edit = query ? bar.query : bar.replacement;
    const bool focused = bar.focus == (query ? FindBar::Focus::query : FindBar::Focus::replacement);
    if (focused) return ui::draw_line_editor(dl, edit, false, r, box_text, t);
    fill_box(dl, r, t.surface, t.corner_radius);
    const bool empty = edit.text.empty();
    dl.text(empty ? std::string(query ? "Find" : "Replace") : edit.text,
            core::Point{r.origin.x + core::DX{pad}, core::Y{centered(t, r, box_text)}}, box_text,
            empty ? t.text_placeholder : t.text);
    outline_box(dl, r, t.border, 1.f, t.corner_radius);
}

void draw_count(render::DrawList& dl, const FindBar& bar, core::Rect r, const ui::Theme& t) {
    const bool none = !bar.query.text.empty() && bar.matches.empty();
    dl.text(count_label(bar), core::Point{r.origin.x + core::DX{pad}, core::Y{centered(t, r, count_text)}}, count_text,
            none ? t.error : t.text_muted);
}

void draw_part(render::DrawList& dl, const FindBar& bar, Part part, core::Rect r, const ui::Theme& t) {
    if (is_box(part)) draw_box(dl, bar, part, r, t);
    else if (part == Part::count) draw_count(dl, bar, r, t);
    else draw_button(dl, bar, part, r, t);
}
} // namespace

core::Rect Editor::find_part_rect(Part part) const {
    if (!find_) return {};
    const auto at = std::ranges::find(find_parts_, part, &decltype(find_parts_)::value_type::first);
    return at == find_parts_.end() ? core::Rect{} : at->second;
}

void Editor::draw_find_bar(render::DrawList& dl, core::Size view_size, const ui::Theme& t) {
    if (!find_) return;
    const auto& bar = *find_;
    const float row = completion_row_height();
    const float right = options_.view.minimap ? view.minimap_left() - margin : view_size.w.raw() - margin;
    find_measurer_ = t.measurer;

    std::array<Item, 8> first{{{Part::query, 0.f}, {Part::case_sensitive, toggle_w}, {Part::whole_word, toggle_w},
                               {Part::fuzzy, toggle_w}, {Part::count, count_w}, {Part::previous, arrow_w},
                               {Part::next, arrow_w}, {Part::close, arrow_w}}};
    const float others = 2.f * pad + std::ranges::fold_left(first, 0.f, [](float a, const Item& i) { return a + i.width + gap; });
    const float box = box_width(right - margin, others);
    first[0].width = box;
    const std::array<Item, 3> second{{{Part::replacement, box}, {Part::replace_one, button_width(t.measurer, Part::replace_one)},
                                      {Part::replace_all, button_width(t.measurer, Part::replace_all)}}};

    Placed parts = place_row(first, pad, row);
    float width = right_edge(parts);
    if (bar.replacing) {
        const Placed lower = place_row(second, pad + row + gap, row);
        width = std::max(width, right_edge(lower));
        parts.insert(parts.end(), lower.begin(), lower.end());
    }
    const core::Point origin{core::X{std::max(0.f, right - width)}, core::Y{margin}};
    const float height = (bar.replacing ? 2.f * row + gap : row) + 2.f * pad;
    find_rect_ = core::Rect{origin, core::Size{core::Width{width}, core::Height{height}}};
    find_parts_ = shifted(std::move(parts), origin);

    fill_box(dl, find_rect_, t.popup_bg, t.corner_radius);
    outline_box(dl, find_rect_, t.popup_border, 1.f, t.corner_radius);
    for (const auto& [part, r] : find_parts_) draw_part(dl, bar, part, r, t);
}

bool Editor::find_click(const input::MouseButton& b) {
    if (!find_ || !find_rect_.contains(b.position)) return false;
    if (!b.pressed || b.button != input::buttons::left) return true;
    const auto hit = std::ranges::find_if(find_parts_, [&](const auto& p) { return p.second.contains(b.position); });
    if (hit != find_parts_.end()) find_press(hit->first, b.position);
    return true;
}

void Editor::find_press(FindPart part, core::Point at) {
    auto& bar = *find_;
    switch (part) {
        case Part::query:
        case Part::replacement: {
            const bool query = part == Part::query;
            auto& edit = query ? bar.query : bar.replacement;
            const float inside = at.x.raw() - find_part_rect(part).origin.x.raw() - pad;
            edit.cursor = edit.anchor = ui::logical_index_at(find_measurer_, edit.text, box_text, inside);
            bar.focus = query ? FindBar::Focus::query : FindBar::Focus::replacement;
            break;
        }
        case Part::case_sensitive: bar.options.case_sensitive = !bar.options.case_sensitive; find_search(); break;
        case Part::whole_word: bar.options.whole_word = !bar.options.whole_word; find_search(); break;
        case Part::fuzzy: bar.options.fuzzy = !bar.options.fuzzy; find_search(); break;
        case Part::previous: find_step(-1); break;
        case Part::next: find_step(1); break;
        case Part::close: close_find(); break;
        case Part::replace_one: find_replace(false); break;
        case Part::replace_all: find_replace(true); break;
        case Part::count: break;
    }
}

} // namespace prism::text
