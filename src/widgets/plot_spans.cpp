#include <prism/widgets/plot_spans.hpp>
#include <prism/core/utf8.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <cmath>

namespace prism::plot {

namespace {

bool is_good(const Span& s)
{
    return std::isfinite(s.start) && std::isfinite(s.end) && s.end >= s.start && s.lane >= 0
           && s.lane <= max_lane;
}

bool by_lane_then_start(const Span& a, const Span& b)
{
    return a.lane != b.lane ? a.lane < b.lane : a.start < b.start;
}

// First index in [first, last) where `pred` turns false; `pred` must be true then false.
template <typename Pred>
std::size_t partition_index(std::size_t first, std::size_t last, Pred pred)
{
    while (first < last) {
        const std::size_t mid = first + (last - first) / 2;
        if (pred(mid)) first = mid + 1;
        else last = mid;
    }
    return first;
}

std::vector<std::size_t> good_spans_in_order(const std::vector<Span>& spans)
{
    std::vector<std::size_t> order;
    order.reserve(spans.size());
    for (std::size_t i = 0; i < spans.size(); ++i)
        if (is_good(spans[i])) order.push_back(i);
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return by_lane_then_start(spans[a], spans[b]); });
    return order;
}

std::vector<double> lane_prefix_max_end(const std::vector<Span>& spans)
{
    std::vector<double> out(spans.size());
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const bool lane_start = i == 0 || spans[i - 1].lane != spans[i].lane;
        out[i] = lane_start ? spans[i].end : std::max(out[i - 1], spans[i].end);
    }
    return out;
}

std::pair<double, double> spans_x_extent(const std::vector<Span>& spans)
{
    if (spans.empty()) return {0.0, 1.0};
    double lo = spans.front().start, hi = spans.front().end;
    for (const Span& s : spans) {
        lo = std::min(lo, s.start);
        hi = std::max(hi, s.end);
    }
    return {lo, hi};
}

SpanBlock at_least_one_pixel(SpanBlock b)
{
    if (b.right - b.left < DX{1.f}) b.right = b.left + DX{1.f};
    return b;
}

// Absorbs into `block` the spans from i on that start and end before the pixel after it (the
// prefix whose latest end is before it, max_end being monotone): they would merge one by one
// anyway. A span that ends a pixel or more after the first one starts may be a pixel wide, which
// is drawn on its own, so the prefix stops short of it. Returns the first index not absorbed.
std::size_t absorb_dense_run(const SpanData& data, std::size_t i, std::size_t last, const SpanXScale& xs,
                             SpanBlock& block)
{
    constexpr double narrow = 0.99;   // of a pixel: float rounding must not turn a wide span into a narrow one
    while (i < last) {
        const double reach = xs.to_data(block.right + DX{1.f});
        const double end_limit = std::min(reach, data.span(i).start + narrow / xs.px_per_unit);
        const std::size_t j = partition_index(i, last, [&](std::size_t k) { return data.span(k).start < reach; });
        const std::size_t done = partition_index(i, j, [&](std::size_t k) { return data.max_end(k) < end_limit; });
        if (done == i) return i;
        block.right = std::max(block.right, xs.to_pixel(data.max_end(done - 1)));
        block.count += done - i;
        i = done;
    }
    return i;
}

// The lanes [first, last) the y range shows.
std::pair<int, int> visible_lanes(const PlotMapping& map, int lane_count)
{
    const double a = lane_space(map.y_range.min, map.lane_order), b = lane_space(map.y_range.max, map.lane_order);
    const double lo = std::min(a, b), hi = std::max(a, b);
    if (!std::isfinite(lo) || !std::isfinite(hi) || !(hi > lo)) return {0, 0};
    const double n = lane_count;
    return {static_cast<int>(std::clamp(std::floor(lo), 0.0, n)), static_cast<int>(std::clamp(std::ceil(hi), 0.0, n))};
}

bool ends_left_of_view(X right, const SpanXScale& xs) { return right < xs.left; }

bool at_least_a_pixel_wide(X left, X right) { return right - left >= DX{1.f}; }

Color merged_block_color(const Theme& t) { return ui::mix(t.text_muted, t.canvas_bg, 0.4f); }

constexpr float label_pad = 3.f;

} // namespace

SpanData::SpanData(std::vector<Span> spans)
    : source_index_{good_spans_in_order(spans)}
{
    spans_.reserve(source_index_.size());
    for (std::size_t i : source_index_) spans_.push_back(std::move(spans[i]));
    max_end_ = lane_prefix_max_end(spans_);
    label_hash_.reserve(spans_.size());
    for (const Span& s : spans_) label_hash_.push_back(plot::label_hash(s.label));
    x_extent_ = spans_x_extent(spans_);
}

IndexRange SpanData::lane_range(int lane) const
{
    const std::size_t first = partition_index(0, spans_.size(), [&](std::size_t i) { return spans_[i].lane < lane; });
    const std::size_t last = partition_index(first, spans_.size(), [&](std::size_t i) { return spans_[i].lane == lane; });
    return {first, last};
}

std::optional<int> SpanData::next_lane(int from) const
{
    const std::size_t i = partition_index(0, spans_.size(), [&](std::size_t k) { return spans_[k].lane < from; });
    if (i == spans_.size()) return std::nullopt;
    return spans_[i].lane;
}

LaneRows lane_rows(const PlotMapping& map, int lane)
{
    const double top = map.top().raw(), h = map.plot_area.extent.h.raw();
    const double y_min = map.y_range.min, y_span = map.y_range.max - map.y_range.min;
    if (!(y_span > 0.0)) return LaneRows{map.top(), map.top()};
    const auto to_pixel = [&](double v) {
        return Y{static_cast<float>(std::clamp(top + (1.0 - (v - y_min) / y_span) * h, top - 1.0, top + h + 1.0))};
    };
    const double a = lane_space(static_cast<double>(lane), map.lane_order);
    const double b = lane_space(lane + 1.0, map.lane_order);
    LaneRows rows{to_pixel(std::max(a, b)), to_pixel(std::min(a, b))};
    const float lane_h = rows.height().raw();
    rows.top += DY{lane_h >= 8.f ? 2.f : lane_h >= 4.f ? 1.f : 0.f};
    return rows;
}

IndexRange visible_spans(const SpanData& data, int lane, double x0, double x1)
{
    if (!(x0 <= x1)) return {};
    const IndexRange r = data.lane_range(lane);
    const std::size_t last = partition_index(r.first, r.last, [&](std::size_t i) { return data.span(i).start <= x1; });
    const std::size_t first = partition_index(r.first, last, [&](std::size_t i) { return data.max_end(i) < x0; });
    return {first, last};
}

SpanXScale::SpanXScale(const PlotMapping& map)
    : data_min{map.x_range.min},
      px_per_unit{map.plot_area.extent.w.raw() / (map.x_range.max - map.x_range.min)},
      left{map.left()},
      right{map.right()}
{}

bool SpanXScale::usable() const
{
    return std::isfinite(data_min) && std::isfinite(px_per_unit) && px_per_unit > 0.0;
}

X SpanXScale::to_pixel(double data_x) const
{
    const double px = left.raw() + (data_x - data_min) * px_per_unit;
    return X{static_cast<float>(std::clamp(px, left.raw() - 1.0, right.raw() + 1.0))};
}

double SpanXScale::to_data(X px) const { return data_min + (px.raw() - left.raw()) / px_per_unit; }

std::size_t merge_lane(const SpanData& data, IndexRange visible, const SpanXScale& xs, std::vector<SpanBlock>& out)
{
    if (!xs.usable()) return 0;
    std::size_t steps = 0;
    std::optional<SpanBlock> pending;
    const auto flush = [&] {
        if (pending) out.push_back(at_least_one_pixel(*pending));
        pending.reset();
    };
    for (std::size_t i = visible.first; i < visible.last; ++steps) {
        const Span& s = data.span(i);
        const X l = xs.to_pixel(s.start), r = xs.to_pixel(s.end);
        if (ends_left_of_view(r, xs)) {
            ++i;
            continue;
        }
        if (at_least_a_pixel_wide(l, r)) {
            flush();
            out.push_back(SpanBlock{l, r, i, 1});
            ++i;
            continue;
        }
        if (pending && l - pending->right < DX{1.f}) {
            pending->right = std::max(pending->right, r);
            ++pending->count;
        } else {
            flush();
            pending = SpanBlock{l, r, i, 1};
        }
        i = absorb_dense_run(data, i + 1, visible.last, xs, *pending);
    }
    flush();
    return steps;
}

Rect span_rect(const PlotMapping& map, const Span& span)
{
    const SpanXScale xs{map};
    if (!xs.usable()) return {};
    const X l = xs.to_pixel(span.start);
    const X r = std::max(xs.to_pixel(span.end), l + DX{1.f});
    const LaneRows rows = lane_rows(map, span.lane);
    return Rect{Point{l, rows.top}, Size{Width{(r - l).raw()}, rows.height()}};
}

std::string fit_label(const TextMeasurer* m, std::string_view label, Width max_width, float font_size)
{
    if (label.empty() || !(max_width.raw() > 0.f)) return {};
    // simplify: only the first 512 code points are measured: no span label is drawn wider than
    // the plot, which holds far fewer glyphs. Raise it for plots wider than ~2000 em.
    constexpr std::size_t measured_code_points = 512;
    const std::string_view head = label.substr(0, core::utf8::offset(label, measured_code_points));
    if (head.size() == label.size() && text_width(m, label, font_size) <= max_width.raw()) return std::string(label);

    constexpr std::string_view ellipsis = "…";
    const float room = max_width.raw() - text_width(m, ellipsis, font_size);
    if (room <= 0.f) return {};
    const std::size_t bytes = fit_bytes(m, head, font_size, room);
    if (core::utf8::count_upto(head, bytes) < 2) return {};
    return std::string(head.substr(0, bytes)).append(ellipsis);
}

std::uint32_t label_hash(std::string_view label)
{
    std::uint32_t h = 2166136261u;
    for (char c : label) {
        h ^= static_cast<unsigned char>(c);
        h *= 16777619u;
    }
    return h;
}

Color span_color(const Theme& t, std::uint32_t hash)
{
    const auto palette = default_series_colors(t);
    const Color hue = palette[hash % palette.size()];
    const float fade = 0.05f * static_cast<float>((hash >> 16) & 7u);   // 8 hues x 8 shades: 64 fills
    return fade > 0.f ? ui::mix(hue, t.canvas_bg, fade) : hue;
}

Color text_color_on(Color fill)
{
    const float luma = 0.299f * fill.r + 0.587f * fill.g + 0.114f * fill.b;
    return luma > 140.f ? Color::rgba(24, 24, 24) : Color::rgba(255, 255, 255);
}

std::string si_duration(double seconds)
{
    if (!std::isfinite(seconds)) return "—";
    const double a = std::abs(seconds);
    if (a == 0.0) return "0 s";
    if (a >= 1e6) return fmt::format("{:.3g} s", seconds);
    if (a >= 999.5) return fmt::format("{:.0f} s", seconds);
    struct Unit {
        double scale;
        const char* name;
    };
    // A unit is taken from 0.9995 of it up: below, 3 significant digits of the next unit down
    // would round to "1e+03".
    static constexpr Unit units[] = {{1.0, "s"}, {1e-3, "ms"}, {1e-6, "µs"}, {1e-9, "ns"}};
    for (const Unit& u : units)
        if (a >= u.scale * 0.9995) return fmt::format("{:.3g} {}", seconds / u.scale, u.name);
    return fmt::format("{:.3g} ns", seconds / 1e-9);
}

std::optional<SpanHit> hit_span(const SpanData& data, double x, double y, double x_slop)
{
    if (!std::isfinite(x) || !(y >= 0.0) || !(y < data.lane_count())) return std::nullopt;
    const double slop = std::isfinite(x_slop) ? std::max(x_slop, 0.0) : 0.0;
    const IndexRange r = data.lane_range(static_cast<int>(std::floor(y)));
    std::optional<std::size_t> nearest;
    for (std::size_t k = partition_index(r.first, r.last, [&](std::size_t i) { return data.span(i).start <= x + slop; });
         k > r.first; --k) {
        const std::size_t i = k - 1;
        if (data.max_end(i) < x - slop) break;
        const Span& s = data.span(i);
        if (s.start <= x && x <= s.end) return SpanHit{i, data.source_index(i), 0, s};
        if (!nearest && s.end >= x - slop) nearest = i;
    }
    if (!nearest) return std::nullopt;
    return SpanHit{*nearest, data.source_index(*nearest), 0, data.span(*nearest)};
}

std::optional<BothAxisFit> SpanKind::fit() const
{
    if (data.size() == 0) return std::nullopt;
    auto [lo, hi] = data.x_extent();
    if (lo == hi) {
        lo -= 0.5;
        hi += 0.5;
    }
    return BothAxisFit{AxisRange{lo, hi, true}, AxisRange{0.0, static_cast<double>(data.lane_count()), true}};
}

namespace {

// A span wider than this leaves its last pixel empty, so neighbours of one colour read as two.
constexpr float span_gap_min_width = 3.f;

void draw_label(DrawList& dl, const PlotMapping& map, const SpanBlock& b, LaneRows rows, std::string_view label,
                Color fill, const SpanStyle& style, const TextMeasurer* m)
{
    const float lh = line_height(m, style.font_size);
    if (rows.height().raw() < lh) return;
    const X left = std::max(b.left, map.left()) + DX{label_pad};
    const X right = std::min(b.right, map.right()) - DX{label_pad};
    if (right - left < DX{style.font_size}) return;   // no two glyphs and an ellipsis fit: skip measuring
    std::string text = fit_label(m, label, Width{(right - left).raw()}, style.font_size);
    if (text.empty()) return;
    const Y y = rows.top + DY{(rows.height().raw() - lh) / 2.f};
    dl.text(std::move(text), Point{left, y}, style.font_size, text_color_on(fill));
}

void draw_lane(DrawList& dl, const PlotMapping& map, const SpanXScale& xs, const SpanKind& kind, int lane,
               const Theme& t, std::vector<SpanBlock>& blocks)
{
    const LaneRows rows = lane_rows(map, lane);
    blocks.clear();
    merge_lane(kind.data, visible_spans(kind.data, lane, map.x_range.min, map.x_range.max), xs, blocks);
    for (const SpanBlock& b : blocks) {
        const bool single = b.count == 1;
        const Color fill = single ? span_color(t, kind.data.label_hash(b.first)) : merged_block_color(t);
        const float width = (b.right - b.left).raw();
        dl.filled_rect(Rect{Point{b.left, rows.top}, Size{Width{width > span_gap_min_width ? width - 1.f : width}, rows.height()}}, fill);
        if (single && kind.style.labels)
            draw_label(dl, map, b, rows, kind.data.span(b.first).label, fill, kind.style, t.measurer);
    }
}

} // namespace

void SpanKind::draw(DrawList& dl, const PlotMapping& map, const Theme& t, KindDrawCache& cache) const
{
    cache.lanes_visited = 0;
    const SpanXScale xs{map};
    if (data.size() == 0 || !xs.usable()) return;
    const auto [first_lane, last_lane] = visible_lanes(map, data.lane_count());
    for (auto lane = data.next_lane(first_lane); lane && *lane < last_lane; lane = data.next_lane(*lane + 1)) {
        draw_lane(dl, map, xs, *this, *lane, t, cache.blocks);
        ++cache.lanes_visited;
    }
}

namespace {

// A sub-pixel hit inside a block of merged spans is that block: the hit then covers the block's
// drawn extent (what the tooltip anchors to, a click zooms to and the selection outlines) and
// counts its spans. The block is found by merging the lane as the draw does.
void merge_into_block(const SpanData& data, SpanHit& h, const SpanXScale& xs, const PlotMapping& map)
{
    if (at_least_a_pixel_wide(xs.to_pixel(h.span.start), xs.to_pixel(h.span.end))) return;
    std::vector<SpanBlock> blocks;
    merge_lane(data, visible_spans(data, h.span.lane, map.x_range.min, map.x_range.max), xs, blocks);
    const auto holds_hit = [&](const SpanBlock& b) { return b.first <= h.index && h.index < b.first + b.count; };
    const auto block = std::ranges::find_if(blocks, holds_hit);
    if (block == blocks.end() || block->count < 2) return;
    h.merged = block->count;
    h.span = Span{xs.to_data(block->left), xs.to_data(block->right), h.span.lane, {}};
}

} // namespace

std::optional<SpanHit> SpanKind::hit(const PlotMapping& map, Point p) const
{
    const SpanXScale xs{map};
    if (!xs.usable()) return std::nullopt;
    const auto [x, y] = map.to_data(p);
    auto h = hit_span(data, x, lane_space(y, map.lane_order), 1.0 / xs.px_per_unit);
    if (h) merge_into_block(data, *h, xs, map);
    return h;
}

std::string SpanKind::describe(const KindHit& hit) const
{
    const auto* span_hit = std::get_if<SpanHit>(&hit);
    if (!span_hit) return {};
    const SpanHit& h = *span_hit;
    if (h.merged > 1) return fmt::format("{} spans", h.merged);
    const double duration = h.span.end - h.span.start;
    std::string text = style.duration_format ? style.duration_format(duration) : si_duration(duration);
    if (h.span.label.empty()) return text;
    return fmt::format("{} — {}", h.span.label, text);
}

BothAxisFit fit_union(const BothAxisFit& a, const BothAxisFit& b)
{
    return {AxisRange{std::min(a.x.min, b.x.min), std::max(a.x.max, b.x.max), true},
            AxisRange{std::min(a.y.min, b.y.min), std::max(a.y.max, b.y.max), true}};
}

std::optional<BothAxisFit> fit_lane_kinds(std::span<const GraphKind> kinds, LaneOrder order, std::size_t min_lanes)
{
    std::optional<BothAxisFit> fit;
    for (const GraphKind& k : kinds)
        if (const auto own = k.lanes() ? k.fit() : std::nullopt) fit = fit ? fit_union(*fit, *own) : *own;
    if (!fit && min_lanes == 0) return std::nullopt;
    if (!fit) fit = BothAxisFit{};
    fit->y.max = std::max(fit->y.max, static_cast<double>(min_lanes));
    const double a = lane_space(fit->y.min, order), b = lane_space(fit->y.max, order);
    fit->y = AxisRange{std::min(a, b), std::max(a, b), true};
    return fit;
}

std::optional<BothAxisFit> fit_kinds(std::span<const GraphKind> kinds, LaneOrder order, std::size_t min_lanes)
{
    std::optional<BothAxisFit> fit = fit_lane_kinds(kinds, order, min_lanes);
    for (const GraphKind& k : kinds)
        if (const auto own = k.lanes() ? std::nullopt : k.fit()) fit = fit ? fit_union(*fit, *own) : *own;
    return fit;
}

std::uint64_t kinds_revision(std::span<const GraphKind> kinds)
{
    std::uint64_t key = 0;
    for (const GraphKind& k : kinds) key = key * 0x100000001b3ULL ^ k.revision();
    return key;
}

} // namespace prism::plot
