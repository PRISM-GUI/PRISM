#include <prism/widgets/plot.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <cmath>

namespace prism::plot {

namespace {

constexpr float tooltip_pad = 4.f;
constexpr float tooltip_offset = 12.f;   // from the pointer, so the box does not sit under it
constexpr float selection_thickness = 2.f;

bool is_click(Point press, Point release)
{
    return std::abs((release.x - press.x).raw()) <= click_slop && std::abs((release.y - press.y).raw()) <= click_slop;
}

// Where a left click (press and release on the plot, hardly moved) ended.
std::optional<Point> clicked_at(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at)
{
    const auto* mb = std::get_if<MouseButton>(&ev);
    if (!mb || mb->button != buttons::left || mb->pressed || !press_was_here) return std::nullopt;
    if (!map.plot_area.contains(mb->position) || !is_click(press_at, mb->position)) return std::nullopt;
    return mb->position;
}

bool span_in_view(const PlotMapping& map, const Span& s)
{
    const double a = lane_space(map.y_range.min, map.lane_order), b = lane_space(map.y_range.max, map.lane_order);
    return s.end >= map.x_range.min && s.start <= map.x_range.max && s.lane + 1.0 >= std::min(a, b)
           && s.lane <= std::max(a, b);
}

std::vector<std::string> cut_names(std::span<const std::string> names, const TextMeasurer* m, Width max_width)
{
    std::vector<std::string> out;
    out.reserve(names.size());
    for (const std::string& n : names) out.push_back(fit_middle(m, n, max_width, tick_font_size));
    return out;
}

Width widest_text(std::span<const std::string> texts, const TextMeasurer* m)
{
    float widest = 0.f;
    for (const std::string& t : texts) widest = std::max(widest, text_width(m, t, tick_font_size));
    return Width{widest};
}

// Under the hovered span, or above it when there is no room below, inside the plot.
Point tooltip_origin(const PlotMapping& map, Rect anchor, X pointer_x, Size box)
{
    const X right_most = map.right() - DX{box.w.raw()};
    const X x = std::max(map.left(), std::min(pointer_x + DX{tooltip_offset}, right_most));
    const Y below = anchor.origin.y + DY{anchor.extent.h.raw() + tooltip_pad};
    const Y above = anchor.origin.y - DY{tooltip_pad + box.h.raw()};
    if (below + DY{box.h.raw()} <= map.bottom()) return Point{x, below};
    return Point{x, std::max(map.top(), above)};
}

template <typename Hit>
std::optional<Hit> alternative_of(const std::optional<KindHit>& h)
{
    const auto* a = h ? std::get_if<Hit>(&*h) : nullptr;
    return a ? std::optional<Hit>{*a} : std::nullopt;
}

bool any_lanes(std::span<const GraphKind> kinds)
{
    return std::ranges::any_of(kinds, [](const GraphKind& k) { return k.lanes(); });
}

// The pointer, kept inside its cell (a live grid scrolls under a still pointer): a zero-size
// anchor, so the tooltip sits by the pointer, not at the edge of a cell bigger than the plot.
Rect pointer_in_cell(const PlotMapping& map, const CellHit& c)
{
    const Point a = map.to_pixel(c.x0, c.y0), b = map.to_pixel(c.x1, c.y1);
    const Point p = map.to_pixel(c.pointer_x, c.pointer_y);
    const float x = std::clamp(p.x.raw(), std::min(a.x, b.x).raw(), std::max(a.x, b.x).raw());
    const float y = std::clamp(p.y.raw(), std::min(a.y, b.y).raw(), std::max(a.y, b.y).raw());
    return Rect{Point{X{x}, Y{y}}, Size{Width{0.f}, Height{0.f}}};
}

// `text` on lines no wider than `max_width`: a long path breaks instead of losing its end. The
// fourth line is cut if there is more.
std::vector<std::string> tooltip_lines(const TextMeasurer* m, std::string_view text, Width max_width)
{
    constexpr std::size_t most_lines = 4, most_characters = 1000;
    if (max_width.raw() < label_font_size) return {};
    text = text.substr(0, core::utf8::offset(text, most_characters));
    std::vector<std::string> lines;
    for (const auto& s : ui::wrap_lines(text, max_width, m, label_font_size, render::FontRole::Ui)) {
        const bool last = lines.size() + 1 == most_lines;
        lines.push_back(fit_label(m, text.substr(s.start, last ? std::string_view::npos : s.length), max_width, label_font_size));
        if (last) break;
    }
    return lines;
}

float widest_line(std::span<const std::string> lines, const TextMeasurer* m)
{
    float widest = 0.f;
    for (const std::string& l : lines) widest = std::max(widest, text_width(m, l, label_font_size));
    return widest;
}

void draw_tooltip(DrawList& dl, const PlotMapping& map, std::string_view text, Rect anchor, X pointer_x, const Theme& t)
{
    auto lines = tooltip_lines(t.measurer, text, Width{map.plot_area.extent.w.raw() - 2.f * tooltip_pad});
    const float widest = widest_line(lines, t.measurer), line = line_height(t.measurer, label_font_size);
    if (widest <= 0.f) return;
    const Size box{Width{widest + 2.f * tooltip_pad}, Height{static_cast<float>(lines.size()) * line + 2.f * tooltip_pad}};
    const Point at = tooltip_origin(map, anchor, pointer_x, box);
    dl.filled_rect(Rect{at, box}, t.surface);
    dl.rect_outline(Rect{at, box}, t.border);
    for (std::size_t i = 0; i < lines.size(); ++i)
        dl.text(std::move(lines[i]), Point{at.x + DX{tooltip_pad}, at.y + DY{tooltip_pad + static_cast<float>(i) * line}},
                label_font_size, t.text);
}

} // namespace

std::size_t KindLayer::add_spans(SpanData data, SpanStyle style)
{
    return add_kind(GraphKind{SpanKind{std::move(data), std::move(style)}});
}

std::size_t KindLayer::add_kind(GraphKind kind)
{
    kinds_.push_back(std::move(kind));
    extras_.push_back({.cache = kinds_.back().make_cache()});
    autofit_cache.valid = false;
    right_memo_.valid = false;
    return kinds_.size() - 1;
}

bool KindLayer::set_grid_style(std::size_t slot, GridStyle style)
{
    if (slot >= extras_.size() || !extras_[slot].restyle) return false;
    kinds_[slot] = extras_[slot].restyle(std::move(style));
    extras_[slot].cache = kinds_[slot].make_cache();
    autofit_cache.valid = false;   // the orientation decides which axis the rows are on
    right_memo_.valid = false;
    return true;
}

void KindLayer::remove_spans(std::size_t index)
{
    if (index >= kinds_.size()) return;
    kinds_.erase(kinds_.begin() + static_cast<std::ptrdiff_t>(index));
    extras_.erase(extras_.begin() + static_cast<std::ptrdiff_t>(index));
    autofit_cache.valid = false;
    right_memo_.valid = false;
    forget_pointer_state();
    if (kinds_.empty()) forget_builder_state();
}

void KindLayer::clear_spans()
{
    kinds_.clear();
    extras_.clear();
    autofit_cache.valid = false;
    right_memo_.valid = false;
    forget_pointer_state();
    forget_builder_state();
}

void KindLayer::forget_builder_state()
{
    if (lane_labels_from_builder_) lane_labels.set({});
    if (x_names_from_bars_) x_names.set({});
    if (scroll_from_bars_) wheel_scrolls_rows = false;
    if (numbers_off_by_flame_) lane_numbers = true;
    if (waves_) picked_lane.set(std::nullopt), drop_row.set(std::nullopt);
    waves_.reset();
    lane_labels_from_builder_ = x_names_from_bars_ = scroll_from_bars_ = numbers_off_by_flame_ = false;
}

void KindLayer::forget_hover()
{
    hovered.set(std::nullopt);
    hovered_cell.set(std::nullopt);
    hovered_bar.set(std::nullopt);
    hovered_wave.set(std::nullopt);
}

void KindLayer::forget_pointer_state()
{
    forget_hover();
    selected.set(std::nullopt);
}

std::size_t KindLayer::add_waves(WaveData data, WaveStyle style)
{
    std::vector<std::string> names(data.row_count());
    headings_.assign(data.row_count(), 0);
    for (std::size_t i = 0; i < data.size(); ++i) {
        names[data.first_row(i)] = data.name(i);
        headings_[data.first_row(i)] = data.wave(i).heading;
    }
    lane_labels.set(std::move(names));
    lane_labels_from_builder_ = true;
    waves_ = WaveKind{std::make_shared<const WaveData>(std::move(data)), style};
    wave_values_.valid = false;
    return add_kind(GraphKind{*waves_});
}

void KindLayer::update_wave_values(const TextMeasurer* m)
{
    const auto time = cursors.get().first;
    if (wave_values_.valid && wave_values_.measurer == m && wave_values_.time == time) return;
    const WaveData& data = *waves_->data;
    std::vector<std::string> texts(time ? data.row_count() : 0);
    for (std::size_t i = 0; time && i < data.size(); ++i)
        texts[data.first_row(i)] = fit_label(m, data.value_at(i, *time), lane_value_max_width, tick_font_size);
    const float widest = std::min(text_width(m, data.longest_value(), tick_font_size), lane_value_max_width.raw());
    wave_values_ = {std::move(texts), Width{widest + lane_value_gap}, time, m, true};
}

void KindLayer::put_cursor(const PlotMapping& map, Point p, bool second)
{
    PlotCursors now = cursors.get();
    (second ? now.second : now.first) = waves_->time_at(map, p);
    cursors.set(now);
}

void KindLayer::step_cursor(bool forward)
{
    const auto row = picked_row();
    if (!row) return;
    PlotCursors now = cursors.get();
    const double here = now.first.value_or(forward ? waves_->data->start() - 1.0 : waves_->data->end());
    const auto there = forward ? waves_->data->next_change(*row, here) : waves_->data->previous_change(*row, here);
    if (!there) return;
    now.first = there;
    cursors.set(now);
}

std::optional<std::size_t> KindLayer::picked_row() const
{
    const auto lane = picked_lane.get();
    if (!lane || !waves_) return lane;
    return *lane < waves_->data->row_count() ? std::optional{waves_->data->signal_of_row(*lane)} : std::nullopt;
}

void KindLayer::pick_row(std::optional<std::size_t> row)
{
    if (row && waves_) row = *row < waves_->data->size() ? std::optional{waves_->data->first_row(*row)} : std::nullopt;
    picked_lane.set(row);
}

std::optional<std::pair<std::size_t, std::size_t>> KindLayer::picked_lanes() const
{
    const auto lane = picked_lane.get();
    if (!lane || *lane >= kinds_lane_count()) return std::nullopt;
    if (!waves_) return std::pair{*lane, *lane + 1};
    const std::size_t row = waves_->data->signal_of_row(*lane);
    return std::pair{waves_->data->first_row(row), row + 1 < waves_->data->size() ? waves_->data->first_row(row + 1) : waves_->data->row_count()};
}

// Headings are passed over: they have no changes to go through.
void KindLayer::step_row(bool down)
{
    const auto count = static_cast<std::ptrdiff_t>(waves_->data->size());
    const auto now = picked_row();
    std::ptrdiff_t i = now ? static_cast<std::ptrdiff_t>(*now) : down ? -1 : count;
    const auto there = [&] { return i >= 0 && i < count; };
    do i += down ? 1 : -1;
    while (there() && waves_->data->wave(static_cast<std::size_t>(i)).heading);
    if (there()) pick_row(static_cast<std::size_t>(i));
}

namespace {

// The signal at the height of p, on its waves or on its name.
std::optional<std::size_t> row_beside(const WaveData& data, const PlotMapping& map, Point p)
{
    if (p.y < map.top() || p.y > map.bottom() || p.x > map.right()) return std::nullopt;
    const double lane = std::floor(lane_space(map.to_data(Point{map.left(), p.y}).second, map.lane_order));
    if (!(lane >= 0.0 && lane < static_cast<double>(data.row_count()))) return std::nullopt;
    return data.signal_of_row(static_cast<std::size_t>(lane));
}

// The row before which a name let go at p.y goes: the nearest edge between two of them.
std::size_t gap_at(const WaveKind& waves, const PlotMapping& map, Y y)
{
    std::size_t gap = 0;
    while (gap < waves.data->size()) {
        const LaneRows rows = waves.rows_of(map, gap);
        if (y.raw() < (rows.top.raw() + rows.bottom.raw()) / 2.f) break;
        ++gap;
    }
    return gap;
}

}   // namespace

void KindLayer::drop_name(const PlotMapping& map, Point release, Point press_at)
{
    drop_row.set(std::nullopt);
    const auto from = row_beside(*waves_->data, map, press_at);
    if (!from) return;
    const std::size_t gap = gap_at(*waves_, map, release.y);
    const std::size_t to = gap > *from ? gap - 1 : gap;
    if (to != *from) row_moved.emit(*from, to);
}

void KindLayer::route_row_names(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at)
{
    const bool pressed_name = press_was_here && press_at.x < map.left();
    if (const auto* move = std::get_if<MouseMove>(&ev); move && pressed_name && !is_click(press_at, move->position))
        drop_row.set(gap_at(*waves_, map, move->position.y));
    const auto* mb = std::get_if<MouseButton>(&ev);
    if (!mb) return;
    if (mb->button == buttons::right && mb->pressed)
        if (const auto row = row_beside(*waves_->data, map, mb->position)) pick_row(row);
    if (mb->button != buttons::left || mb->pressed || !pressed_name) return;
    if (drop_row.get()) return drop_name(map, mb->position, press_at);
    if (const auto row = row_beside(*waves_->data, map, mb->position)) {
        pick_row(row);
        row_name_clicked.emit(*row);   // last: a listener may replace the waves
    }
}

std::size_t KindLayer::kinds_lane_count() const
{
    const auto fit = fit_lane_kinds(kinds_, LaneOrder::BottomUp, lane_labels.get().size());
    return fit ? static_cast<std::size_t>(fit->y.max) : 0;
}

std::optional<LaneAxis> KindLayer::lane_axis(const TextMeasurer* m)
{
    if (!any_lanes(kinds_)) return std::nullopt;
    lane_cut_.update(lane_labels.get(), m, lane_label_max_width);
    const bool zoom_rows = zoom_axes == ZoomAxes::Both;
    if (!lane_cut_.names.empty()) {
        LaneAxis axis{lane_cut_.names, lane_order, lane_cut_.widest, true, kinds_lane_count(), lane_height, zoom_rows};
        if (waves_) {
            update_wave_values(m);
            axis.values = wave_values_.texts;
            axis.values_width = wave_values_.widest;
            axis.widest = axis.widest + axis.values_width;
            axis.names_left = true;
            axis.strong = headings_;
        }
        return axis;
    }
    const std::size_t lanes = kinds_lane_count();
    const std::string highest = fmt::format("{}", lanes > 0 ? lanes - 1 : 0);
    const Width widest = lane_numbers ? Width{text_width(m, highest, tick_font_size)} : Width{0.f};
    return LaneAxis{{}, lane_order, widest, lane_numbers, lanes, lane_height, zoom_rows};
}

void KindLayer::CutNames::update(const std::vector<std::string>& now, const TextMeasurer* m, Width max_width)
{
    if (valid && measurer == m && from == now) return;
    names = cut_names(now, m, max_width);
    widest = widest_text(names, m);
    from = now;
    measurer = m;
    valid = true;
}

std::optional<NameAxis> KindLayer::name_axis(const TextMeasurer* m)
{
    if (x_names.get().empty()) return std::nullopt;
    x_cut_.update(x_names.get(), m, name_max_width);
    return NameAxis{.names = x_cut_.names, .widest = x_cut_.widest};
}

std::size_t KindLayer::add_bars(BarData data, BarStyle style)
{
    if (!data.axis_names().empty()) {
        x_names.set(data.axis_names());
        x_names_from_bars_ = true;
    }
    const std::size_t slot = add_kind(GraphKind{BarKind{std::move(data), std::move(style)}});
    extras_[slot].stands_on_zero = true;
    return slot;
}

std::size_t KindLayer::add_bar_rows(BarData data, BarStyle style)
{
    std::vector<std::string> names;
    names.reserve(data.size());
    for (std::size_t i = 0; i < data.size(); ++i) names.push_back(bar_name(data.bar(i), style.edge_format));
    lane_labels.set(std::move(names));
    wheel_scrolls_rows = true;
    lane_labels_from_builder_ = scroll_from_bars_ = true;
    return add_kind(GraphKind{BarRowKind{std::move(data), std::move(style)}});
}

bool KindLayer::locks_y(bool has_series) const
{
    if (zoom_axes == ZoomAxes::Auto && std::ranges::any_of(extras_, &SlotExtras::stands_on_zero)) return true;
    if (zoom_axes == ZoomAxes::Auto) return any_lanes(kinds_) && !has_series;
    return zoom_axes == ZoomAxes::XOnly;
}

void KindLayer::draw_kinds(DrawList& dl, const PlotMapping& map, const Theme& t)
{
    if (const auto lanes = picked_lanes()) {
        const Y top = lane_rows(map, static_cast<int>(lanes->first)).top;
        const Y bottom = lane_rows(map, static_cast<int>(lanes->second) - 1).bottom;
        dl.filled_rect(Rect{Point{map.left(), top}, Size{map.plot_area.extent.w, Height{(bottom - top).raw()}}},
                       Color::rgba(t.text.r, t.text.g, t.text.b, 22));
    }
    for (std::size_t k = 0; k < kinds_.size(); ++k) kinds_[k].draw(dl, map, t, extras_[k].cache);
    if (const auto gap = drop_row.get(); gap && waves_ && waves_->data->size() > 0) {
        const bool last = *gap >= waves_->data->size();
        const LaneRows rows = waves_->rows_of(map, last ? waves_->data->size() - 1 : *gap);
        const Y y = last ? rows.bottom : rows.top;
        dl.line(Point{map.left(), y}, Point{map.right(), y}, t.primary, 2.f);
    }
}

std::optional<std::size_t> KindLayer::margin_kind() const
{
    for (std::size_t k = 0; k < kinds_.size(); ++k)
        if (kinds_[k].right_margin(nullptr).raw() > 0.f) return k;
    return std::nullopt;
}

// simplify: one colour bar per plot, the first grid's; a plot of several grids with other value
// ranges would want one bar each, side by side.
Width KindLayer::right_margin(const TextMeasurer* m) const
{
    if (right_memo_.valid && right_memo_.measurer == m) return right_memo_.width;
    const auto k = margin_kind();
    right_memo_ = {m, k ? kinds_[*k].right_margin(m) : Width{0.f}, true};
    return right_memo_.width;
}

void KindLayer::draw_kind_margins(DrawList& dl, const PlotMapping& map, const Theme& t) const
{
    if (const auto k = margin_kind()) kinds_[*k].draw_margin(dl, map, t, extras_[*k].cache);
}

void KindLayer::draw_kind_overlay(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x,
                                  bool pointer_here, const AxisFormat& x_tick_format, const AxisFormat& y_format) const
{
    if (const auto& s = selected.get(); s && s->kind < kinds_.size() && span_in_view(map, s->span))
        dl.rect_outline(span_rect(map, s->span), t.text, selection_thickness);
    if (const auto& h = hovered.get(); pointer_here && h && h->kind < kinds_.size())
        draw_tooltip(dl, map, kinds_[h->kind].describe(*h), span_rect(map, h->span),
                     map.to_pixel(pointer_x, 0.0).x, t);
    if (const auto& c = hovered_cell.get(); pointer_here && c && c->kind < kinds_.size()) {
        const Rect at = pointer_in_cell(map, *c);
        draw_tooltip(dl, map, kinds_[c->kind].describe(*c, x_tick_format, y_format), at, at.origin.x, t);
    }
    if (const auto& b = hovered_bar.get(); pointer_here && b && b->kind < kinds_.size()) {
        dl.filled_rect(bar_strip(map, *b), Color::rgba(t.text.r, t.text.g, t.text.b, 28));
        const Rect at{map.to_pixel(b->pointer_x, b->pointer_y), Size{Width{0.f}, Height{0.f}}};
        draw_tooltip(dl, map, kinds_[b->kind].describe(*b), at, at.origin.x, t);
    }
    if (const auto& w = hovered_wave.get(); pointer_here && w && w->kind < kinds_.size()) {
        const Rect at{map.to_pixel(w->pointer_x, w->pointer_y), Size{Width{0.f}, Height{0.f}}};
        draw_tooltip(dl, map, kinds_[w->kind].describe(*w), at, at.origin.x, t);
    }
}

namespace {

Color second_cursor_color(const Theme& t) { return t.text_muted; }

void draw_cursor_line(DrawList& dl, const PlotMapping& map, double x, Color c)
{
    if (x < map.x_range.min || x > map.x_range.max) return;
    const X at = map.to_pixel(x, 0.0).x;
    dl.line(Point{at, map.top()}, Point{at, map.bottom()}, c, 1.5f);
}

// `text` on a chip over the x axis, centred on x but inside the plot's width.
void draw_cursor_time(DrawList& dl, const PlotMapping& map, double x, std::string text, Color c, const Theme& t)
{
    if (x < map.x_range.min || x > map.x_range.max) return;
    const Size box{Width{text_width(t.measurer, text, tick_font_size) + 2.f * tooltip_pad},
                   Height{line_height(t.measurer, tick_font_size) + 2.f}};
    const X middle = map.to_pixel(x, 0.0).x - DX{box.w.raw() / 2.f};
    const Point at{std::max(map.left(), std::min(middle, map.right() - DX{box.w.raw()})), map.bottom() + DY{tick_gap - 1.f}};
    dl.filled_rect(Rect{at, box}, c);
    dl.text(std::move(text), Point{at.x + DX{tooltip_pad}, at.y + DY{1.f}}, tick_font_size, text_color_on(c));
}

}   // namespace

void KindLayer::draw_cursor_lines(DrawList& dl, const PlotMapping& map, const Theme& t) const
{
    const PlotCursors c = cursors.get();
    if (c.second) draw_cursor_line(dl, map, *c.second, second_cursor_color(t));
    if (c.first) draw_cursor_line(dl, map, *c.first, t.primary);
}

// simplify: two cursors nearer than their times are wide: the first one's covers the second one's.
// Upgrade: put them side by side.
void KindLayer::draw_cursor_times(DrawList& dl, const PlotMapping& map, const Theme& t, const AxisFormat& x_tick_format,
                                  const AxisFormat& apart) const
{
    const auto text = [&](double x) { return x_tick_format ? x_tick_format(x) : fmt::format("{:.9g}", x); };
    const PlotCursors c = cursors.get();
    if (c.second) draw_cursor_time(dl, map, *c.second, text(*c.second), second_cursor_color(t), t);
    if (!c.first) return;
    const auto distance = [&](double x) { return apart ? apart(x) : text(x); };
    const std::string beside = c.second ? "  Δ " + distance(std::abs(*c.first - *c.second)) : std::string{};
    draw_cursor_time(dl, map, *c.first, text(*c.first) + beside, t.primary, t);
}

void KindLayer::set_point_tips(PointTips tips)
{
    const auto n = std::min(tips.xs.size(), tips.texts.size());
    tips.xs.resize(n);
    tips.texts.resize(n);
    point_tips_ = std::move(tips);
}

std::optional<std::size_t> KindLayer::nearest_point_tip(const PlotMapping& map, double x) const
{
    const auto at = std::ranges::min_element(point_tips_.xs, {}, [x](double tip) { return std::abs(tip - x); });
    if (at == point_tips_.xs.end() || *at < map.x_range.min || *at > map.x_range.max) return std::nullopt;
    return static_cast<std::size_t>(at - point_tips_.xs.begin());
}

void KindLayer::draw_point_tip(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x) const
{
    const auto i = nearest_point_tip(map, pointer_x);
    if (!i) return;
    const X x = map.to_pixel(point_tips_.xs[*i], 0.0).x;
    dl.line(Point{x, map.top()}, Point{x, map.bottom()}, t.text, 1.f);
    draw_tooltip(dl, map, point_tips_.texts[*i], Rect{Point{x, map.top()}, Size{Width{0.f}, Height{0.f}}}, x, t);
}

void KindLayer::route_point_click(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at)
{
    const auto at = clicked_at(ev, map, press_was_here, press_at);
    if (!at) return;
    if (const auto i = nearest_point_tip(map, map.to_data(*at).first)) point_clicked.emit(*i);
}

std::optional<KindHit> KindLayer::hit(const PlotMapping& map, Point p) const
{
    for (std::size_t k = kinds_.size(); k > 0; --k)
        if (auto h = kinds_[k - 1].hit(map, p)) {
            std::visit([k](auto& alternative) { alternative.kind = k - 1; }, *h);
            return h;
        }
    return std::nullopt;
}

std::optional<KindHit> KindLayer::route_kind_input(const InputEvent& ev, const PlotMapping& map, bool press_was_here,
                                                   Point press_at)
{
    if (kinds_.empty()) return std::nullopt;
    if (waves_) route_row_names(ev, map, press_was_here, press_at);
    if (std::holds_alternative<MouseLeave>(ev)) forget_hover();
    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        const auto h = map.plot_area.contains(mm->position) ? hit(map, mm->position) : std::nullopt;
        hovered.set(alternative_of<SpanHit>(h));
        hovered_cell.set(alternative_of<CellHit>(h));
        hovered_bar.set(alternative_of<BarHit>(h));
        hovered_wave.set(alternative_of<WaveHit>(h));
        return std::nullopt;
    }
    if (const auto* key = std::get_if<KeyPress>(&ev); key && waves_) {
        if (key->key == keys::left || key->key == keys::right) step_cursor(key->key == keys::right);
        else if (key->key == keys::up || key->key == keys::down) step_row(key->key == keys::down);
    }
    const auto at = clicked_at(ev, map, press_was_here, press_at);
    if (!at) return std::nullopt;
    const auto h = hit(map, *at);
    selected.set(alternative_of<SpanHit>(h));
    if (waves_) {
        put_cursor(map, *at, (std::get<MouseButton>(ev).mods & mods::shift) != 0);
        if (const auto wave = row_beside(*waves_->data, map, *at)) pick_row(wave);
    }
    return h;
}

void KindLayer::emit_kind_click(const KindHit& h) const
{
    // Copies: the hook may replace itself.
    if (const auto* span = std::get_if<SpanHit>(&h))
        if (const auto hook = on_span_click) hook(*span);
    if (const auto* cell = std::get_if<CellHit>(&h))
        if (const auto hook = on_cell_click) hook(*cell);
    if (const auto* bar = std::get_if<BarHit>(&h))
        if (const auto hook = on_bar_click) hook(*bar);
    if (const auto* wave = std::get_if<WaveHit>(&h))
        if (const auto hook = on_wave_click) hook(*wave);
}

std::optional<AxisRange> KindLayer::click_zoom(const KindHit& h, const PlotMapping& map, double click_x) const
{
    const auto* span = std::get_if<SpanHit>(&h);
    const bool zooms = span && zooms_on_click(*span) && span->span.end > span->span.start;   // not to a point
    return zooms ? std::optional{click_zoom_range(*span, map, click_x)} : std::nullopt;
}

} // namespace prism::plot

namespace prism::plot {

PlotMapping compute_mapping(Rect bounds,
                            const AxisRange& xr,
                            const AxisRange& yr,
                            const ViewTransform& vt,
                            std::span<const Series> series,
                            bool draw_x_axis,
                            const TextMeasurer* measurer,
                            AxisTitles titles,
                            const LaneAxis* lanes,
                            Width min_left,
                            Width min_right,
                            const NameAxis* names) {
    AxisRange eff_x = xr;
    AxisRange eff_y = yr;

    if (eff_x.auto_fit || eff_y.auto_fit) {
        BothAxisFit fitted = auto_fit_ranges(series);
        if (eff_x.auto_fit) eff_x = fitted.x;
        if (eff_y.auto_fit) eff_y = fitted.y;
    }

    auto& v = vt;
    const AxisRange whole_x = eff_x;
    eff_x = PlotMapping::apply_view(eff_x, v.offset_x, v.scale_x);
    eff_y = PlotMapping::apply_view(eff_y, v.offset_y, v.scale_y);

    // With no x-axis to label (a stacked panel that isn't the group's bottom one),
    // the tick-label-sized bottom margin would otherwise sit empty -- collapse it
    // to match the top margin instead, so the plot's own box fills the canvas.
    const Width own_left = plot_left_margin(eff_y, measurer, titles, lanes);
    const Width left = own_left.raw() < min_left.raw() ? min_left : own_left;
    const Width right{std::max(margin_right.raw(), min_right.raw())};   // a colour bar's room
    const NameAxis placed = names ? placed_names(*names, whole_x, bounds.extent.w - left - right, measurer) : NameAxis{};
    const Height bottom = bottom_margin(measurer, titles, draw_x_axis, names ? &placed : nullptr);
    Rect plot_area{
        Point{bounds.origin.x + DX{left.raw()},
              bounds.origin.y + DY{margin_top.raw()}},
        Size{bounds.extent.w - left - right,
             bounds.extent.h - margin_top - bottom},
    };
    if (has_fixed_rows(lanes, series))
        eff_y = lane_window(yr.max - yr.min, plot_area.extent.h.raw(), lane_row_px(*lanes, vt.scale_y), lanes->order,
                            vt.offset_y);

    return PlotMapping{eff_x, eff_y, plot_area, lanes ? lanes->order : LaneOrder::BottomUp};
}

AxisRange click_zoom_range(const SpanHit& h, const PlotMapping& map, double click_x) {
    const double view = map.x_range.max - map.x_range.min;
    if (h.merged <= 1 || h.span.end - h.span.start <= 0.5 * view) return AxisRange{h.span.start, h.span.end, false};
    return AxisRange{click_x - 0.125 * view, click_x + 0.125 * view, false};
}

std::size_t KindLayer::add_spans(std::vector<Span> spans, SpanStyle style) {
    return add_spans(SpanData{std::move(spans)}, std::move(style));
}

std::size_t KindLayer::add_timeline(timeline::TimelineData data, SpanStyle style) {
    lane_labels.set(std::move(data.lane_labels));
    lane_labels_from_builder_ = true;
    const std::size_t slot = add_spans(std::move(data.spans), std::move(style));
    extras_[slot].origins = std::move(data.origins);
    return slot;
}

std::optional<timeline::Origin> KindLayer::timeline_origin(const SpanHit& h) const {
    if (h.kind >= extras_.size() || h.source_index >= extras_[h.kind].origins.size()) return std::nullopt;
    return extras_[h.kind].origins[h.source_index];
}

std::size_t KindLayer::add_flame_graph(flame::FlameData data, SpanStyle style) {
    lane_numbers = false;
    numbers_off_by_flame_ = true;
    auto frames = data.frames;
    const std::size_t slot = add_kind(GraphKind{flame::make_kind(std::move(data), std::move(style))});
    extras_[slot].frames = std::move(frames);
    extras_[slot].click_zoom = true;
    return slot;
}

const flame::FrameStat* KindLayer::flame_frame(const SpanHit& h) const {
    const auto frames = flame_frames(h);
    return h.merged == 1 && h.source_index < frames.size() ? &frames[h.source_index] : nullptr;
}

std::span<const flame::FrameStat> KindLayer::flame_frames(const SpanHit& h) const {
    return h.kind < extras_.size() ? std::span<const flame::FrameStat>{extras_[h.kind].frames}
                                   : std::span<const flame::FrameStat>{};
}

double row_zoom_offset(const PlotMapping& map, Y pointer_y, double anchor, double lane_count,
                       const LaneAxis& lanes, double scale_y) {
    const float h = map.plot_area.extent.h.raw();
    const double from_top = (pointer_y - map.top()).raw() / h;
    const double visible = h / lane_row_px(lanes, scale_y);
    const bool top_down = lanes.order == LaneOrder::TopDown;
    const double wanted = top_down ? anchor + from_top * visible : anchor - (1.0 - from_top) * visible;
    const AxisRange w = lane_window(lane_count, h, lane_row_px(lanes, scale_y), lanes.order, wanted);
    return top_down ? w.max : w.min;
}

void PlotModel::add_series(std::vector<double> xs, std::vector<double> ys, SeriesStyle style) {
    add_series(XYData{std::move(xs), std::move(ys)}, style);
}

void PlotModel::remove_series(size_t index) {
    if (index < series_.size()) {
        series_.erase(series_.begin() + static_cast<ptrdiff_t>(index));
        draw_caches_.clear();
    }
}

bool PlotModel::set_grid_style(std::size_t slot, GridStyle style) {
    const bool changed = KindLayer::set_grid_style(slot, std::move(style));
    if (changed) notify();
    return changed;
}

void PlotModel::reset_view() {
    view.set(ViewTransform{});
    x_range.set(AxisRange{});
    y_range.set(AxisRange{});
}

AxisRange PlotModel::visible_x() {
    const auto r = ranges(false);
    const ViewTransform v = view.get();
    return PlotMapping::apply_view(r.x, v.offset_x, v.scale_x);
}

void PlotModel::fit_x() {
    x_range.set(AxisRange{});
    ViewTransform v = view.get();
    v.offset_x = 0.0;
    v.scale_x = 1.0;
    view.set(v);
}

void PlotModel::set_visible_x(double low, double high) {
    if (!std::isfinite(high - low) || !(high > low)) return;
    x_range.set(AxisRange{low, high, false});
    ViewTransform v = view.get();
    v.offset_x = 0.0;
    v.scale_x = 1.0;
    view.set(v);
}

AxisRange PlotModel::visible_y() {
    const auto r = ranges(false);
    const ViewTransform v = view.get();
    return PlotMapping::apply_view(r.y, v.offset_y, v.scale_y);
}

void PlotModel::bring_to_sight(double x, const AxisRange& shown) {
    if (x >= shown.min && x <= shown.max) return;
    const double half = (shown.max - shown.min) / 2.0;
    set_visible_x(x - half, x + half);
}

void PlotModel::bring_picked_to_sight(const AxisRange& shown) {
    const auto lanes = picked_lanes();
    if (!lanes || lane_order != LaneOrder::TopDown || lane_height <= 0.f) return;
    const double top = -static_cast<double>(lanes->first), bottom = -static_cast<double>(lanes->second);
    const double by = top > shown.max ? top - shown.max : bottom < shown.min ? bottom - shown.min : 0.0;
    if (by == 0.0) return;
    ViewTransform v = view.get();
    v.offset_y = shown.max + by;
    view.set(v);
}

void PlotModel::canvas(DrawList& dl, Rect bounds, const WidgetNode& node) {
    auto resolved = [&] {
        PRISM_PROFILE_SCOPE("plot auto-fit");
        return ranges(true);
    }();
    if (draw_caches_.size() != series_.size())
        draw_caches_.assign(series_.size(), SeriesDrawCache{});
    render_plot_panel(dl, bounds, node, resolved.x, resolved.y, view.get(), cursor,
                      std::span<const Series>(series_), x_label.get(), y_label.get(), true,
                      x_tick_format, revision.get(), std::span<SeriesDrawCache>(draw_caches_), this,
                      lined_up.left, cursor.get() != pointer_cursor_, lined_up.right, {x_dates, x_log10, y_log10});
}

PlotMapping PlotModel::mapping(Rect bounds, const TextMeasurer* m) {
    const auto resolved = ranges(true);
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    return compute_mapping(bounds, resolved.x, resolved.y, view.get(), std::span<const Series>(series_), true, m,
                           titles(), lanes ? &*lanes : nullptr, lined_up.left, right_needed(m), names ? &*names : nullptr);
}

PlotModel::LineUp PlotModel::needs(const TextMeasurer* m) {
    const auto own = resolve_auto_fit_ranges(x_range, y_range, std::span<const Series>(series_), autofit_cache, kind_set(), false);
    const ViewTransform v = view.get();
    const auto lanes = lane_axis(m);
    const bool has_x = x_range.get().auto_fit
                       && (!kinds().empty() || std::ranges::any_of(series_, [](const Series& s) { return s.size() > 0; }));
    return {plot_left_margin(PlotMapping::apply_view(own.y, v.offset_y, v.scale_y), m, titles(), lanes ? &*lanes : nullptr),
            right_margin(m), has_x ? std::optional{own.x} : std::nullopt};
}

void PlotModel::show_y(const AxisRange& range) {
    y_range.set(range);
    ViewTransform v = view.get();
    v.offset_y = 0.0;
    v.scale_y = 1.0;
    view.set(v);
}

ResolvedRanges PlotModel::ranges(bool count_frame) {
    auto r = resolve_auto_fit_ranges(x_range, y_range, std::span<const Series>(series_), autofit_cache, kind_set(), count_frame);
    if (x_range.get().auto_fit && lined_up.x) r.x = *lined_up.x;
    return r;
}

void PlotModel::handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds) {
    const bool press_was_here = drag_mode == DragMode::Pan;
    const TextMeasurer* m = nd.theme ? nd.theme->measurer : nullptr;
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    const PlotMapping map = route_plot_input(ev, nd, bounds, x_range, y_range, view, cursor,
                                             drag_mode, drag_start_pixel, drag_start_view,
                                             std::span<const Series>(series_), true, {}, &autofit_cache, titles(),
                                             PlotInputExtras{.kinds = kind_set(),
                                                             .lanes = lanes ? &*lanes : nullptr,
                                                             .lock_y = locks_y(!series_.empty()),
                                                             .ranges = ranges(true),
                                                             .min_left = lined_up.left,
                                                             .min_right = right_needed(m),
                                                             .names = names ? &*names : nullptr,
                                                             .wheel_scrolls_rows = wheel_scrolls_rows,
                                                             .names_are_dragged = shows_waves(),
                                                             .right_click_resets = right_click_resets});
    if (std::holds_alternative<MouseMove>(ev)) pointer_cursor_ = cursor.get();
    const PlotCursors before = cursors.get();
    const auto clicked = route_kind_input(ev, map, press_was_here, drag_start_pixel);
    if (cursors.get() != before && cursors.get().first) bring_to_sight(*cursors.get().first, map.x_range);
    if (std::holds_alternative<KeyPress>(ev)) bring_picked_to_sight(map.y_range);
    if (!clicked) {
        route_point_click(ev, map, press_was_here, drag_start_pixel);
        return;
    }
    if (const auto range = click_zoom(*clicked, map, map.to_data(std::get<MouseButton>(ev).position).first)) {
        set_visible_x(range->min, range->max);
    }
    emit_kind_click(*clicked);
}

void PlotPanel::add_series(std::vector<double> xs, std::vector<double> ys, SeriesStyle style) {
    add_series(XYData{std::move(xs), std::move(ys)}, style);
}

bool PlotPanel::set_grid_style(std::size_t slot, GridStyle style) {
    const bool changed = KindLayer::set_grid_style(slot, std::move(style));
    if (changed) notify();
    return changed;
}

PlotPanel& PlotGroup::add_plot(std::string y_label) {
    if (!panels_.empty())
        panels_.back()->draw_x_axis_ = false;
    panels_.push_back(std::make_unique<PlotPanel>(std::move(y_label)));
    panels_.back()->group_ = this;
    panels_.back()->draw_x_axis_ = true;
    return *panels_.back();
}

void PlotGroup::reset_view() {
    x_view.set(ViewTransform{});
    x_range.set(AxisRange{});
    for (auto& p : panels_) {
        p->y_range.set(AxisRange{});
        p->y_view.set(ViewTransform{});
    }
}

void PlotGroup::view(WidgetTree::ViewBuilder& vb) {
    vb.vstack([&] {
        for (auto& p : panels_) {
            vb.canvas(*p);
        }
    });
}

AxisRange PlotGroup::fitted_x() {
    std::optional<AxisRange> x;
    for (auto& p : panels_) {
        if (!p->has_content()) continue;
        const AxisRange own = p->own_ranges(false).x;
        x = x ? AxisRange{std::min(x->min, own.min), std::max(x->max, own.max), false} : own;
    }
    return x.value_or(AxisRange{0.0, 1.0, false});
}

Width PlotGroup::common_left(const TextMeasurer* m) {
    float widest = 0.f;
    for (auto& p : panels_) widest = std::max(widest, p->left_needed(m).raw());
    return Width{widest};
}

Width PlotGroup::common_right(const TextMeasurer* m) const {
    float widest = 0.f;
    for (auto& p : panels_) widest = std::max(widest, p->right_margin(m).raw());
    return Width{widest};
}

std::tuple<Field<AxisRange>&, Field<ViewTransform>&, Field<PlotGroupCursor>&, Field<std::string>&,
                  Field<AxisRange>&, Field<ViewTransform>&, Field<std::string>&, Field<uint32_t>&,
                  Field<std::vector<std::string>>&, Field<std::optional<SpanHit>>&, Field<std::optional<SpanHit>>&,
                  Field<std::optional<CellHit>>&, Field<std::optional<BarHit>>&, Field<std::vector<std::string>>&,
                  Field<std::optional<WaveHit>>&, Field<PlotCursors>&, Field<std::optional<std::size_t>>&,
               Field<std::optional<std::size_t>>&>
PlotPanel::watched_fields() {
    return std::tie(group_->x_range, group_->x_view, group_->cursor, group_->x_label, y_range, y_view, y_label,
                    revision, lane_labels, hovered, selected, hovered_cell, hovered_bar, x_names, hovered_wave, cursors,
                    picked_lane, drop_row);
}

bool PlotPanel::has_content() const {
    return std::ranges::any_of(kinds(), [](const GraphKind& k) { return k.fit().has_value(); })
           || std::ranges::any_of(series_, [](const Series& s) { return s.size() > 0; });
}

ResolvedRanges PlotPanel::own_ranges(bool count_frame) {
    return resolve_auto_fit_ranges(group_->x_range, y_range, std::span<const Series>(series_), autofit_cache,
                                   kind_set(), count_frame);
}

ResolvedRanges PlotPanel::ranges() {
    ResolvedRanges r = own_ranges(true);
    if (group_->x_range.get().auto_fit) r.x = group_->fitted_x();
    return r;
}

Width PlotPanel::left_needed(const TextMeasurer* m) {
    const ViewTransform v = merged_transform();
    const AxisRange y = PlotMapping::apply_view(own_ranges(false).y, v.offset_y, v.scale_y);
    const auto lanes = lane_axis(m);
    const AxisTitles t = titles();
    const LeftMarginKey key{lanes ? 0.0 : y.min, lanes ? 0.0 : y.max, lanes ? lanes->widest.raw() : 0.f,
                            lanes.has_value(), t.x, t.y, t.y_log10, m};
    if (left_margin_memo_ && left_margin_memo_->first == key) return left_margin_memo_->second;
    const Width margin = plot_left_margin(y, m, t, lanes ? &*lanes : nullptr);
    left_margin_memo_ = {key, margin};
    return margin;
}

PlotMapping PlotPanel::mapping(Rect bounds, const TextMeasurer* m) {
    const ResolvedRanges r = ranges();
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    return compute_mapping(bounds, r.x, r.y, merged_transform(), std::span<const Series>(series_), draw_x_axis_, m,
                           titles(), lanes ? &*lanes : nullptr, group_->common_left(m), group_->common_right(m),
                           names ? &*names : nullptr);
}

ViewTransform PlotPanel::merged_transform() const {
    ViewTransform merged = group_->x_view.get();
    auto yv = y_view.get();
    merged.offset_y = yv.offset_y;
    merged.scale_y = yv.scale_y;
    return merged;
}

void PlotPanel::canvas(DrawList& dl, Rect bounds, const WidgetNode& node) {
    const ViewTransform merged_view = merged_transform();

    const ResolvedRanges resolved = ranges();
    if (draw_caches_.size() != series_.size())
        draw_caches_.assign(series_.size(), SeriesDrawCache{});
    render_plot_panel(dl, bounds, node, resolved.x, resolved.y, merged_view,
                      group_->cursor, std::span<const Series>(series_),
                      group_->x_label.get(), y_label.get(), draw_x_axis_,
                      group_->x_tick_format, revision.get(),
                      std::span<SeriesDrawCache>(draw_caches_), this, group_->common_left(node.theme->measurer), false,
                      group_->common_right(node.theme->measurer), {group_->x_dates, group_->x_log10, y_log10});
}

void PlotPanel::handle_canvas_input(const InputEvent& ev, WidgetNode& nd, Rect bounds) {
    Field<ViewTransform> merged_view{merged_transform()};

    // Resets the whole group (shared x-axis + every panel's own y-axis), not just this
    // panel's fields -- merged_view is reset to identity too so the split-back below
    // (which runs unconditionally after route_plot_input returns) re-writes the same
    // already-reset values instead of clobbering them with merged_view's stale pre-reset
    // state.
    auto reset_whole_group = [this, &merged_view] {
        group_->reset_view();
        merged_view.set(ViewTransform{});
    };

    const bool press_was_here = drag_mode == DragMode::Pan;
    const TextMeasurer* m = nd.theme ? nd.theme->measurer : nullptr;
    const auto lanes = lane_axis(m);
    const auto names = name_axis(m);
    const PlotMapping map = route_plot_input(ev, nd, bounds, group_->x_range, y_range, merged_view,
                                             group_->cursor, drag_mode, drag_start_pixel, drag_start_view,
                                             std::span<const Series>(series_), draw_x_axis_, reset_whole_group,
                                             &autofit_cache, titles(),
                                             PlotInputExtras{.kinds = kind_set(),
                                                             .lanes = lanes ? &*lanes : nullptr,
                                                             .lock_y = locks_y(!series_.empty()),
                                                             .ranges = ranges(),
                                                             .min_left = group_->common_left(m),
                                                             .min_right = group_->common_right(m),
                                                             .names = names ? &*names : nullptr,
                                                             .wheel_scrolls_rows = wheel_scrolls_rows,
                                                             .names_are_dragged = shows_waves(),
                                                             .right_click_resets = right_click_resets});

    auto result = merged_view.get();

    auto xr = group_->x_view.get();
    xr.offset_x = result.offset_x;
    xr.scale_x = result.scale_x;
    group_->x_view.set(xr);

    auto yr = y_view.get();
    yr.offset_y = result.offset_y;
    yr.scale_y = result.scale_y;
    y_view.set(yr);

    // After the copy-back above, so a click hook that zooms the group keeps its zoom.
    const auto clicked = route_kind_input(ev, map, press_was_here, drag_start_pixel);
    if (!clicked) {
        route_point_click(ev, map, press_was_here, drag_start_pixel);
        return;
    }
    if (const auto range = click_zoom(*clicked, map, map.to_data(std::get<MouseButton>(ev).position).first)) {
        group_->x_range.set(*range);
        group_->x_view.set(ViewTransform{});
    }
    emit_kind_click(*clicked);
}

} // namespace prism::plot
