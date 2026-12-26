// The find bar's look and its clicks: drawn over the view's top right corner, as the completion
// list is drawn over the text (editor.cpp holds its keys).
#include <prism/text/editor.hpp>

#include <prism/ui/shortcut.hpp>
#include <prism/ui/delegate.hpp>

#include <algorithm>
#include <array>
#include <span>

namespace prism::text {

namespace {
using Part = Editor::FindPart;
using Placed = std::vector<std::pair<Part, core::Rect>>;

constexpr float margin = 8.f, pad = 4.f, gap = 4.f;
constexpr float toggle_w = 26.f, arrow_w = 24.f;
constexpr float box_max = 220.f, box_min = 60.f;
constexpr float box_text = 14.f, button_text = 13.f, count_text = 12.f;

struct Item {
    Part part;
    float width;
};

std::string_view label(Part part, bool short_form = false) {
    switch (part) {
        case Part::case_sensitive: return "Aa";
        case Part::whole_word: return "ab";
        case Part::fuzzy: return "Fuzzy";
        case Part::previous: return "\xe2\x86\x91";
        case Part::next: return "\xe2\x86\x93";
        case Part::close: return "\xc3\x97";
        case Part::replace_one: return "Replace";
        case Part::replace_all: return short_form ? "All" : "Replace all";
        default: return {};
    }
}

float button_width(const ui::TextMeasurer* m, Part part, bool short_form) {
    return ui::text_width(m, label(part, short_form), button_text) + 16.f;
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

constexpr float min_bar = 100.f;   // narrower than this beside a minimap: the bar covers the minimap instead

std::vector<Item> first_row(const ui::TextMeasurer* m, bool toggles, float count_w, float box) {
    // push_back, not insert of a braced list: GCC 16 -O3 on aarch64 reports a false
    // -Warray-bounds on the insert (a Mac build failure).
    std::vector<Item> row;
    row.reserve(8);
    row.push_back({Part::query, box});
    if (toggles) {
        row.push_back({Part::case_sensitive, toggle_w});
        row.push_back({Part::whole_word, toggle_w});
        row.push_back({Part::fuzzy, button_width(m, Part::fuzzy, false)});
    }
    if (count_w > 0.f) row.push_back({Part::count, count_w});
    for (Part p : {Part::previous, Part::next, Part::close}) row.push_back({p, arrow_w});
    return row;
}

std::vector<Item> second_row(const ui::TextMeasurer* m, float box, bool short_form) {
    return {{Part::replacement, box}, {Part::replace_one, button_width(m, Part::replace_one, short_form)},
            {Part::replace_all, button_width(m, Part::replace_all, short_form)}};
}

float width_of(const std::vector<Item>& items) { return right_edge(place_row(items, 0.f, 0.f)); }

// What the first row keeps as the room shrinks: the count goes first, then the toggles; the arrows
// and the cross stay, and the query box takes what is left (it may shrink to nothing).
std::vector<Item> fit_first_row(const ui::TextMeasurer* m, float avail, float count_w) {
    constexpr std::array<std::pair<bool, bool>, 2> richer{{{true, true}, {true, false}}};
    for (auto [toggles, count] : richer) {
        const float counted = count ? count_w : 0.f;
        if (width_of(first_row(m, toggles, counted, box_min)) <= avail) {
            const float rest = width_of(first_row(m, toggles, counted, 0.f));
            return first_row(m, toggles, counted, std::min(box_max, avail - rest));
        }
    }
    const float rest = width_of(first_row(m, false, 0.f, 0.f));
    return first_row(m, false, 0.f, std::clamp(avail - rest, 0.f, box_max));
}

struct Layout {
    Placed parts;
    float width = 0.f;
    bool short_form = false;   // "All" for "Replace all": the replace row's buttons would leave no room for its box
};

// The bar's parts from its own top left corner, no wider than `avail` unless even the arrows do not fit.
Layout find_layout(bool replacing, float avail, float row, float count_w, const ui::TextMeasurer* m) {
    const auto first = fit_first_row(m, avail, count_w);
    Layout out{place_row(first, pad, row), width_of(first), false};
    if (!replacing) return out;
    const float box = first.front().width;
    const bool long_fits = avail - width_of(second_row(m, 0.f, false)) >= std::min(box, box_min);
    out.short_form = !long_fits;
    const float rest = width_of(second_row(m, 0.f, out.short_form));
    const auto second = second_row(m, std::clamp(avail - rest, 0.f, box), out.short_form);
    const Placed lower = place_row(second, pad + row + gap, row);
    out.width = std::max(out.width, right_edge(lower));
    out.parts.insert(out.parts.end(), lower.begin(), lower.end());
    return out;
}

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

// The count's label with the most digits it will have for these matches, so stepping does not move the bar;
// never narrower than "No results", so typing a query does not either.
float count_box_width(const ui::TextMeasurer* m, const FindBar& bar) {
    const auto n = std::to_string(bar.matches.size());
    const std::string widest = bar.matches.empty() || bar.more ? count_label(bar) : n + " of " + n;
    const float text = std::max(ui::text_width(m, widest, count_text), ui::text_width(m, "No results", count_text));
    return text + 2.f * pad;
}

float centered(const ui::Theme& t, core::Rect r, float size) {
    return r.origin.y.raw() + (r.extent.h.raw() - ui::line_height(t.measurer, size)) / 2.f;
}

void draw_button(render::DrawList& dl, const FindBar& bar, Part part, core::Rect r, bool short_form, const ui::Theme& t) {
    const bool on = is_on(bar, part), inert = is_inert(bar, part);
    if (!inert) fill_box(dl, r, on ? t.accent : t.surface_hover, t.corner_radius);
    const auto text = label(part, short_form);
    const float x = r.origin.x.raw() + (r.extent.w.raw() - ui::text_width(t.measurer, text, button_text)) / 2.f;
    dl.text(std::string(text), core::Point{core::X{x}, core::Y{centered(t, r, button_text)}}, button_text,
            on ? t.text_on_primary : inert ? t.text_placeholder : t.text);
}

void draw_box(render::DrawList& dl, const FindBar& bar, Part part, core::Rect r, const ui::Theme& t, ui::Composing composing) {
    const bool query = part == Part::query;
    const auto& edit = query ? bar.query : bar.replacement;
    const bool focused = bar.focus == (query ? FindBar::Focus::query : FindBar::Focus::replacement);
    if (focused) return ui::draw_line_editor(dl, edit, false, r, box_text, t, composing);
    fill_box(dl, r, t.surface, t.corner_radius);
    const bool empty = edit.text.empty();
    dl.clip_push(r.origin, r.extent);
    dl.text(empty ? std::string(query ? "Find" : "Replace") : edit.text,
            core::Point{core::X{ui::line_editor_pad}, core::Y{ui::line_editor_text_y(r.extent.h.raw(), box_text)}}, box_text,
            empty ? t.text_placeholder : t.text);
    dl.clip_pop();
    outline_box(dl, r, t.border, 1.f, t.corner_radius);
}

void draw_count(render::DrawList& dl, const FindBar& bar, core::Rect r, const ui::Theme& t) {
    const bool none = !bar.query.text.empty() && bar.matches.empty();
    dl.text(count_label(bar), core::Point{r.origin.x + core::DX{pad}, core::Y{centered(t, r, count_text)}}, count_text,
            none ? t.error : t.text_muted);
}

void draw_part(render::DrawList& dl, const FindBar& bar, Part part, core::Rect r, bool short_form, const ui::Theme& t,
               ui::Composing composing) {
    if (is_box(part)) draw_box(dl, bar, part, r, t, composing);
    else if (part == Part::count) draw_count(dl, bar, r, t);
    else draw_button(dl, bar, part, r, short_form, t);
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
    const float beside_minimap = view.minimap_left() - margin;
    const bool left_of_minimap = options_.view.minimap && beside_minimap - margin >= min_bar;
    const float right = left_of_minimap ? beside_minimap : view_size.w.raw() - margin;
    find_measurer_ = t.measurer;

    auto layout = find_layout(bar.replacing, std::max(0.f, right - margin), row, count_box_width(t.measurer, bar), t.measurer);
    const core::Point origin{core::X{std::max(0.f, right - layout.width)}, core::Y{margin}};
    const float height = (bar.replacing ? 2.f * row + gap : row) + 2.f * pad;
    find_rect_ = core::Rect{origin, core::Size{core::Width{layout.width}, core::Height{height}}};
    find_parts_ = shifted(std::move(layout.parts), origin);
    find_short_ = layout.short_form;

    fill_box(dl, find_rect_, t.popup_bg, t.corner_radius);
    outline_box(dl, find_rect_, t.popup_border, 1.f, t.corner_radius);
    if (uncover_match_ && uncover_match()) view_moved_ = true;
    for (const auto& [part, r] : find_parts_) draw_part(dl, bar, part, r, find_short_, t, {preedit_, preedit_caret_});
}

bool Editor::find_click(const input::MouseButton& b) {
    if (!find_ || !find_rect_.contains(b.position)) return false;
    if (!b.pressed || b.button != input::buttons::left) return true;
    if (const auto hit = find_part_at(b.position)) find_press(*hit, b.position);
    return true;
}

std::optional<Part> Editor::find_part_at(core::Point at) const {
    const auto hit = std::ranges::find_if(find_parts_, [&](const auto& p) { return p.second.contains(at); });
    return hit == find_parts_.end() ? std::nullopt : std::optional{hit->first};
}

std::string Editor::find_tip(FindPart part) {
    const auto with_keys = [](std::string_view what, std::string_view keys) {
        return std::string{what} + " (" + ui::shortcut_text(ui::parse_shortcut(keys).value_or(ui::Shortcut{})) + ")";
    };
    switch (part) {
        case Part::case_sensitive: return with_keys("Match case", "Alt+C");
        case Part::whole_word: return with_keys("Whole word", "Alt+W");
        case Part::fuzzy: return with_keys("Fuzzy", "Alt+Z");
        case Part::previous: return with_keys("Previous match", "Shift+Enter");
        case Part::next: return with_keys("Next match", "Enter");
        case Part::close: return with_keys("Close", "Esc");
        case Part::replace_one: return with_keys("Replace", "Ctrl+Shift+1");
        case Part::replace_all: return with_keys("Replace all", "Ctrl+Alt+Enter");
        default: return {};
    }
}

bool Editor::find_hover(core::Point at) {
    cursor_ = ui::CursorShape::Text;
    const auto part = find_part_at(at);
    const auto tipped = part && !find_tip(*part).empty() ? part : std::nullopt;
    if (tipped == hover_part_ && !hover_at_) return false;
    hover_clear();
    hover_part_ = tipped;
    if (tipped) hover_rest(at);
    return true;
}

void Editor::find_press(FindPart part, core::Point at) {
    auto& bar = *find_;
    switch (part) {
        case Part::query:
        case Part::replacement: {
            const bool query = part == Part::query;
            auto& edit = query ? bar.query : bar.replacement;
            const core::Rect box = find_part_rect(part);
            const bool drawn_scrolled = bar.focus == (query ? FindBar::Focus::query : FindBar::Focus::replacement);
            const float scroll = drawn_scrolled ? ui::line_editor_scroll(find_measurer_, edit, box.extent.w.raw(), box_text) : 0.f;
            const float inside = at.x.raw() - box.origin.x.raw() - ui::line_editor_pad + scroll;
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
