#include <prism/widgets/plot.hpp>
#include <prism/ui/text_metrics.hpp>
#include <cmath>

namespace prism::plot {

namespace {

constexpr float click_slop = 3.f;   // px a press may move and still be a click, not a drag
constexpr float tooltip_pad = 4.f;
constexpr float tooltip_offset = 12.f;   // from the pointer, so the box does not sit under it
constexpr float selection_thickness = 2.f;

bool is_click(Point press, Point release)
{
    return std::abs((release.x - press.x).raw()) <= click_slop && std::abs((release.y - press.y).raw()) <= click_slop;
}

bool span_in_view(const PlotMapping& map, const Span& s)
{
    return s.end >= map.x_range.min && s.start <= map.x_range.max && s.lane + 1.0 >= map.y_range.min
           && s.lane <= map.y_range.max;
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

void draw_tooltip(DrawList& dl, const PlotMapping& map, std::string text, Rect anchor, X pointer_x, const Theme& t)
{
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
    kinds_.emplace_back(SpanKind{std::move(data), std::move(style)});
    caches_.emplace_back();
    autofit_cache.valid = false;
    return kinds_.size() - 1;
}

void KindLayer::remove_spans(std::size_t index)
{
    if (index >= kinds_.size()) return;
    kinds_.erase(kinds_.begin() + static_cast<std::ptrdiff_t>(index));
    caches_.erase(caches_.begin() + static_cast<std::ptrdiff_t>(index));
    autofit_cache.valid = false;
    forget_pointer_state();
}

void KindLayer::clear_spans()
{
    kinds_.clear();
    caches_.clear();
    autofit_cache.valid = false;
    forget_pointer_state();
}

void KindLayer::forget_pointer_state()
{
    hovered.set(std::nullopt);
    selected.set(std::nullopt);
}

std::optional<LaneAxis> KindLayer::lane_axis() const
{
    if (kinds_.empty()) return std::nullopt;
    return LaneAxis{lane_labels.get()};
}

bool KindLayer::locks_y(bool has_series) const
{
    if (zoom_axes == ZoomAxes::Auto) return !kinds_.empty() && !has_series;
    return zoom_axes == ZoomAxes::XOnly;
}

void KindLayer::draw_kinds(DrawList& dl, const PlotMapping& map, const Theme& t)
{
    for (std::size_t k = 0; k < kinds_.size(); ++k) kinds_[k].draw(dl, map, t, caches_[k]);
}

void KindLayer::draw_kind_overlay(DrawList& dl, const PlotMapping& map, const Theme& t, double pointer_x,
                                  const DurationFormat& x_format) const
{
    if (const auto& s = selected.get(); s && s->kind < kinds_.size() && span_in_view(map, s->span))
        dl.rect_outline(span_rect(map, s->span), t.text, selection_thickness);
    if (const auto& h = hovered.get(); h && h->kind < kinds_.size())
        draw_tooltip(dl, map, kinds_[h->kind].describe(*h, x_format), span_rect(map, h->span),
                     map.to_pixel(pointer_x, 0.0).x, t);
}

std::optional<SpanHit> KindLayer::hit(const PlotMapping& map, Point p) const
{
    for (std::size_t k = kinds_.size(); k > 0; --k)
        if (auto h = kinds_[k - 1].hit(map, p)) {
            h->kind = k - 1;
            return h;
        }
    return std::nullopt;
}

void KindLayer::route_kind_input(const InputEvent& ev, const PlotMapping& map, bool press_was_here, Point press_at)
{
    if (kinds_.empty()) return;
    if (auto* mm = std::get_if<MouseMove>(&ev)) {
        hovered.set(map.plot_area.contains(mm->position) ? hit(map, mm->position) : std::nullopt);
        return;
    }
    auto* mb = std::get_if<MouseButton>(&ev);
    if (!mb || mb->button != buttons::left || mb->pressed || !press_was_here) return;
    if (!map.plot_area.contains(mb->position) || !is_click(press_at, mb->position)) return;
    const auto h = hit(map, mb->position);
    selected.set(h);
    if (h && on_span_click) on_span_click(*h);
}

} // namespace prism::plot
