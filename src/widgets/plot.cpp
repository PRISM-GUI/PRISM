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

std::vector<std::string> cut_lane_names(std::span<const std::string> names, const TextMeasurer* m)
{
    std::vector<std::string> out;
    out.reserve(names.size());
    for (const std::string& n : names) out.push_back(fit_label(m, n, lane_label_max_width, tick_font_size));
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

void draw_tooltip(DrawList& dl, const PlotMapping& map, std::string full_text, Rect anchor, X pointer_x,
                  const Theme& t)
{
    std::string text = fit_label(t.measurer, full_text, Width{map.plot_area.extent.w.raw() - 2.f * tooltip_pad},
                                 label_font_size);
    if (text.empty()) return;
    const Size box{Width{text_width(t.measurer, text, label_font_size) + 2.f * tooltip_pad},
                   Height{line_height(t.measurer, label_font_size) + 2.f * tooltip_pad}};
    const Point at = tooltip_origin(map, anchor, pointer_x, box);
    dl.filled_rect(Rect{at, box}, t.surface);
    dl.rect_outline(Rect{at, box}, t.border);
    dl.text(std::move(text), Point{at.x + DX{tooltip_pad}, at.y + DY{tooltip_pad}}, label_font_size, t.text);
}

} // namespace

std::size_t KindLayer::add_spans(SpanData data, SpanStyle style)
{
    return add_kind(GraphKind{SpanKind{std::move(data), std::move(style)}});
}

std::size_t KindLayer::add_kind(GraphKind kind)
{
    kinds_.push_back(std::move(kind));
    caches_.push_back(kinds_.back().make_cache());
    origins_.emplace_back();
    click_zoom_.push_back(false);
    restyle_.emplace_back();
    autofit_cache.valid = false;
    right_memo_.valid = false;
    return kinds_.size() - 1;
}

bool KindLayer::set_grid_style(std::size_t slot, GridStyle style)
{
    if (slot >= restyle_.size() || !restyle_[slot]) return false;
    kinds_[slot] = restyle_[slot](std::move(style));
    caches_[slot] = kinds_[slot].make_cache();
    autofit_cache.valid = false;   // the orientation decides which axis the rows are on
    right_memo_.valid = false;
    return true;
}

void KindLayer::remove_spans(std::size_t index)
{
    if (index >= kinds_.size()) return;
    kinds_.erase(kinds_.begin() + static_cast<std::ptrdiff_t>(index));
    caches_.erase(caches_.begin() + static_cast<std::ptrdiff_t>(index));
    origins_.erase(origins_.begin() + static_cast<std::ptrdiff_t>(index));
    click_zoom_.erase(click_zoom_.begin() + static_cast<std::ptrdiff_t>(index));
    restyle_.erase(restyle_.begin() + static_cast<std::ptrdiff_t>(index));
    autofit_cache.valid = false;
    right_memo_.valid = false;
    forget_pointer_state();
    if (kinds_.empty()) forget_builder_state();
}

void KindLayer::clear_spans()
{
    kinds_.clear();
    caches_.clear();
    origins_.clear();
    click_zoom_.clear();
    restyle_.clear();
    autofit_cache.valid = false;
    right_memo_.valid = false;
    forget_pointer_state();
    forget_builder_state();
}

void KindLayer::forget_builder_state()
{
    if (labels_from_timeline_) lane_labels.set({});
    if (numbers_off_by_flame_) lane_numbers = true;
    labels_from_timeline_ = numbers_off_by_flame_ = false;
}

void KindLayer::forget_pointer_state()
{
    hovered.set(std::nullopt);
    selected.set(std::nullopt);
    hovered_cell.set(std::nullopt);
}

std::size_t KindLayer::kinds_lane_count() const
{
    const auto fit = fit_lane_kinds(kinds_, LaneOrder::BottomUp, lane_labels.get().size());
    return fit ? static_cast<std::size_t>(fit->y.max) : 0;
}

std::optional<LaneAxis> KindLayer::lane_axis(const TextMeasurer* m)
{
    if (!any_lanes(kinds_)) return std::nullopt;
    const auto& names = lane_labels.get();
    if (!cut_valid_ || cut_with_ != m || cut_from_ != names) {
        cut_names_ = cut_lane_names(names, m);
        cut_widest_ = widest_text(cut_names_, m);
        cut_from_ = names;
        cut_with_ = m;
        cut_valid_ = true;
    }
    const bool zoom_rows = zoom_axes == ZoomAxes::Both;
    if (!cut_names_.empty())
        return LaneAxis{cut_names_, lane_order, cut_widest_, true, kinds_lane_count(), lane_height, zoom_rows};
    const std::size_t lanes = kinds_lane_count();
    const std::string highest = fmt::format("{}", lanes > 0 ? lanes - 1 : 0);
    const Width widest = lane_numbers ? Width{text_width(m, highest, tick_font_size)} : Width{0.f};
    return LaneAxis{{}, lane_order, widest, lane_numbers, lanes, lane_height, zoom_rows};
}

bool KindLayer::locks_y(bool has_series) const
{
    if (zoom_axes == ZoomAxes::Auto) return any_lanes(kinds_) && !has_series;
    return zoom_axes == ZoomAxes::XOnly;
}

void KindLayer::draw_kinds(DrawList& dl, const PlotMapping& map, const Theme& t)
{
    for (std::size_t k = 0; k < kinds_.size(); ++k) kinds_[k].draw(dl, map, t, caches_[k]);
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
    if (const auto k = margin_kind()) kinds_[*k].draw_margin(dl, map, t, caches_[*k]);
}

void KindLayer::draw_kind_overlay(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x,
                                  bool pointer_here, const AxisFormat& x_tick_format) const
{
    if (const auto& s = selected.get(); s && s->kind < kinds_.size() && span_in_view(map, s->span))
        dl.rect_outline(span_rect(map, s->span), t.text, selection_thickness);
    if (const auto& h = hovered.get(); pointer_here && h && h->kind < kinds_.size())
        draw_tooltip(dl, map, kinds_[h->kind].describe(*h), span_rect(map, h->span),
                     map.to_pixel(pointer_x, 0.0).x, t);
    if (const auto& c = hovered_cell.get(); pointer_here && c && c->kind < kinds_.size()) {
        const Rect at = pointer_in_cell(map, *c);
        draw_tooltip(dl, map, kinds_[c->kind].describe(*c, x_tick_format), at, at.origin.x, t);
    }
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

std::optional<SpanHit> KindLayer::route_kind_input(const InputEvent& ev, const PlotMapping& map, bool press_was_here,
                                                   Point press_at)
{
    if (kinds_.empty()) return std::nullopt;
    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        const auto h = map.plot_area.contains(mm->position) ? hit(map, mm->position) : std::nullopt;
        hovered.set(alternative_of<SpanHit>(h));
        hovered_cell.set(alternative_of<CellHit>(h));
        return std::nullopt;
    }
    const auto at = clicked_at(ev, map, press_was_here, press_at);
    if (!at) return std::nullopt;
    const auto h = alternative_of<SpanHit>(hit(map, *at));
    selected.set(h);
    if (h && on_span_click) on_span_click(*h);
    return h;
}

} // namespace prism::plot
