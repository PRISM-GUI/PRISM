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
    if (const auto* key = std::get_if<KeyPress>(&ev); key && waves_ && (key->key == keys::left || key->key == keys::right))
        step_cursor(key->key == keys::right);
    if (const auto* key = std::get_if<KeyPress>(&ev); key && waves_ && (key->key == keys::up || key->key == keys::down))
        step_row(key->key == keys::down);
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
