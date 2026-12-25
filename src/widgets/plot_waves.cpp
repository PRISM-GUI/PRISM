#include <prism/widgets/plot_waves.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <cmath>

namespace prism::plot {

namespace {

constexpr double narrowest = 2.0;      // pixels: changes closer than that are drawn as one block
constexpr float line_px = 1.5f;
constexpr float grab = 5.f;            // pixels between a click and the change it means
constexpr float text_pad = 4.f;

std::size_t count_of(const WaveValues& v)
{
    return std::visit([](const auto& values) { return values.size(); }, v);
}

void clean(Wave& w)
{
    w.times.resize(std::min(w.times.size(), count_of(w.values)));
    std::visit([&](auto& values) {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < w.times.size(); ++i) {
            if (!std::isfinite(w.times[i])) continue;
            if (kept > 0 && (w.times[i] <= w.times[kept - 1] || values[i] == values[kept - 1])) continue;
            if (kept != i) {
                w.times[kept] = w.times[i];
                values[kept] = std::move(values[i]);
            }
            ++kept;
        }
        w.times.resize(kept);
        values.resize(kept);
    }, w.values);
}

const std::string& longer(const std::string& a, const std::string& b) { return b.size() > a.size() ? b : a; }

WaveLevel bit_level(char c)
{
    switch (c) {
    case '0': case 'l': case 'L': return WaveLevel::Low;
    case '1': case 'h': case 'H': return WaveLevel::High;
    case 'z': case 'Z': return WaveLevel::Floating;
    default: return WaveLevel::Unknown;
    }
}

struct RowPainter {
    DrawList& dl;
    const SpanXScale& xs;
    const PlotMapping& map;
    const Theme& t;
    LaneRows rows;

    X left(const WaveRun& r) const { return xs.to_pixel(r.from); }
    Width width(const WaveRun& r) const { return Width{(xs.to_pixel(r.to) - xs.to_pixel(r.from)).raw()}; }
    Y middle() const { return rows.top + DY{(rows.height().raw() - line_px) / 2.f}; }
    void level_line(const WaveRun& r, Y y, Color c) const { dl.filled_rect(Rect{Point{left(r), y}, Size{width(r), Height{line_px}}}, c); }
    void block(const WaveRun& r, Color c) const { dl.filled_rect(Rect{Point{left(r), rows.top}, Size{width(r), rows.height()}}, c); }
    void edge(const WaveRun& r, Color c) const
    {
        dl.filled_rect(Rect{Point{left(r), rows.top}, Size{Width{line_px}, rows.height()}}, c);
    }
    Y low() const { return rows.bottom - DY{line_px}; }
};

Color faded(Color c, std::uint8_t alpha) { return Color::rgba(c.r, c.g, c.b, alpha); }

bool is_known(WaveLevel l) { return l == WaveLevel::Low || l == WaveLevel::High; }

void draw_bit_run(const RowPainter& p, const WaveRun& run, WaveLevel level, bool from_known)
{
    const Color wire = p.t.line_added;
    if (run.changes > 1) return p.block(run, faded(wire, 170));
    if (from_known && is_known(level)) p.edge(run, wire);
    if (is_known(level)) p.level_line(run, level == WaveLevel::High ? p.rows.top : p.low(), wire);
    else if (level == WaveLevel::Floating) p.level_line(run, p.middle(), p.t.warning);
    else p.block(run, faded(p.t.error, 110));
}

void draw_bus_text(const RowPainter& p, const WaveRun& run, std::string_view value)
{
    const float line = line_height(p.t.measurer, tick_font_size);
    if (p.rows.height().raw() < line) return;
    const X left = std::max(p.left(run), p.map.left()) + DX{text_pad};
    const X right = std::min(p.left(run) + DX{p.width(run).raw()}, p.map.right()) - DX{text_pad / 2.f};
    if (right - left < DX{tick_font_size / 2.f}) return;
    std::string text = fit_label(p.t.measurer, value, Width{(right - left).raw()}, tick_font_size);
    if (text.empty()) return;
    p.dl.text(std::move(text), Point{left, p.rows.top + DY{(p.rows.height().raw() - line) / 2.f}}, tick_font_size, p.t.text);
}

void draw_bus_run(const RowPainter& p, const WaveRun& run, WaveLevel level, std::string_view value)
{
    const Color wire = level == WaveLevel::Unknown ? p.t.error : p.t.accent;
    if (run.changes > 1) return p.block(run, faded(p.t.accent, 170));
    if (level == WaveLevel::Floating) return p.level_line(run, p.middle(), p.t.warning);
    p.block(run, faded(wire, level == WaveLevel::Unknown ? 90 : 36));
    p.level_line(run, p.rows.top, wire);
    p.level_line(run, p.low(), wire);
    p.edge(run, wire);
    draw_bus_text(p, run, value);
}

void draw_row(const RowPainter& p, const WaveData& data, std::size_t i, std::span<const WaveRun> runs)
{
    bool known_before = false;
    for (const WaveRun& run : runs) {
        const WaveLevel level = data.level(i, run.change);
        if (data.is_bit(i)) draw_bit_run(p, run, level, known_before);
        else draw_bus_run(p, run, level, data.value(i, run.change));
        known_before = run.changes == 1 && is_known(level);
    }
}

std::optional<std::size_t> row_at(const WaveData& data, const PlotMapping& map, Point p)
{
    const double lane = std::floor(lane_space(map.to_data(p).second, map.lane_order));
    if (!(lane >= 0.0 && lane < static_cast<double>(data.size()))) return std::nullopt;
    return static_cast<std::size_t>(lane);
}

double pixel_time(const PlotMapping& map)
{
    return (map.x_range.max - map.x_range.min) / static_cast<double>(map.plot_area.extent.w.raw());
}

std::optional<double> nearest_change(const WaveData& data, std::size_t i, double time, double within)
{
    const auto times = data.times(i);
    const auto after = std::ranges::lower_bound(times, time);
    std::optional<double> best;
    if (after != times.end() && *after - time <= within) best = *after;
    if (after != times.begin() && time - *(after - 1) <= within && (!best || time - *(after - 1) < *best - time)) best = *(after - 1);
    return best;
}

}   // namespace

WaveLevel bus_level(std::string_view text)
{
    if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2);
    if (text.empty()) return WaveLevel::Value;
    const auto only = [&](std::string_view letters) { return text.find_first_not_of(letters) == std::string_view::npos; };
    if (only("zZ")) return WaveLevel::Floating;
    if (text.find_first_of("xXUW") == std::string_view::npos) return WaveLevel::Value;
    return only("0123456789abcdefABCDEFxXzZUW_") ? WaveLevel::Unknown : WaveLevel::Value;
}

WaveData::WaveData(std::vector<Wave> waves, std::optional<double> end) : waves_{std::move(waves)}
{
    std::optional<double> first, last;
    for (Wave& w : waves_) {
        clean(w);
        if (w.times.empty()) continue;
        first = std::min(first.value_or(w.times.front()), w.times.front());
        last = std::max(last.value_or(w.times.back()), w.times.back());
        if (const auto* texts = std::get_if<std::vector<std::string>>(&w.values))
            for (const std::string& text : *texts) longest_value_ = longer(longest_value_, text);
        else longest_value_ = longer(longest_value_, "0");
    }
    start_ = first.value_or(0.0);
    end_ = std::max(last.value_or(start_), end && std::isfinite(*end) ? *end : start_);
    if (!(end_ > start_)) end_ = start_ + 1.0;
}

std::string_view WaveData::value(std::size_t i, std::size_t change) const
{
    if (const auto* letters = std::get_if<std::string>(&waves_[i].values)) return std::string_view{*letters}.substr(change, 1);
    return std::get<std::vector<std::string>>(waves_[i].values)[change];
}

WaveLevel WaveData::level(std::size_t i, std::size_t change) const
{
    return is_bit(i) ? bit_level(value(i, change).front()) : bus_level(value(i, change));
}

std::optional<std::size_t> WaveData::change_at(std::size_t i, double time) const
{
    const auto t = times(i);
    const auto after = std::ranges::upper_bound(t, time);
    return after == t.begin() ? std::nullopt : std::optional{static_cast<std::size_t>(after - t.begin()) - 1};
}

std::string_view WaveData::value_at(std::size_t i, double time) const
{
    const auto change = change_at(i, time);
    return change ? value(i, *change) : std::string_view{};
}

std::optional<double> WaveData::next_change(std::size_t i, double after) const
{
    const auto t = times(i);
    const auto it = std::ranges::upper_bound(t, after);
    return it == t.end() ? std::nullopt : std::optional{*it};
}

std::optional<double> WaveData::previous_change(std::size_t i, double before) const
{
    const auto t = times(i);
    const auto it = std::ranges::lower_bound(t, before);
    return it == t.begin() ? std::nullopt : std::optional{*(it - 1)};
}

void wave_runs(const WaveData& data, std::size_t i, double from, double to, double pixel, std::vector<WaveRun>& out)
{
    const auto times = data.times(i);
    if (times.empty() || !(pixel > 0.0) || !std::isfinite(pixel)) return;
    const double column = narrowest * pixel;
    const double stop = std::min(to, data.end());
    std::size_t change = data.change_at(i, from).value_or(0);
    // On a grid of columns, so that a block of changes does not flicker while the view moves.
    double at = std::max(times[change], std::floor(from / column) * column);
    while (at < stop) {
        const auto rest = times.subspan(change + 1);
        const auto next = static_cast<std::size_t>(std::ranges::lower_bound(rest, at + column) - rest.begin());
        if (next == 0) {
            const double until = rest.empty() ? data.end() : rest.front();
            out.push_back({at, until, change, 1});
            if (rest.empty()) return;
            at = until;
            ++change;
            continue;
        }
        change += next;
        if (!out.empty() && out.back().changes > 1 && out.back().to >= at) {
            out.back().to = at + column;
            out.back().changes += next;
            out.back().change = change;
        } else {
            out.push_back({at, at + column, change, next + 1});
        }
        if (!(at + column > at)) return;
        at += column;
    }
}

std::string wave_time_text(double time, double tick)
{
    struct Unit {
        double seconds;
        const char* name;
    };
    static constexpr Unit units[] = {{1.0, "s"}, {1e-3, "ms"}, {1e-6, "µs"}, {1e-9, "ns"}, {1e-12, "ps"}, {1e-15, "fs"}};
    const double seconds = tick > 0.0 ? time * tick : time;
    if (!std::isfinite(seconds)) return "—";
    if (seconds == 0.0) return "0 s";
    const auto* unit = std::ranges::find_if(units, [&](const Unit& u) { return std::abs(seconds) >= u.seconds * (1.0 - 1e-12); });
    if (unit == std::end(units)) --unit;
    return fmt::format("{:.13g} {}", seconds / unit->seconds, unit->name);
}

std::optional<BothAxisFit> WaveKind::fit() const
{
    if (!data || data->size() == 0) return std::nullopt;
    return BothAxisFit{AxisRange{data->start(), data->end(), true}, AxisRange{0.0, static_cast<double>(data->size()), true}};
}

void WaveKind::draw(DrawList& dl, const PlotMapping& map, const Theme& t, Cache& runs) const
{
    const SpanXScale xs{map};
    if (!data || !xs.usable()) return;
    const auto [first, last] = visible_lanes(map, static_cast<int>(data->size()));
    for (int lane = first; lane < last; ++lane) {
        runs.clear();
        wave_runs(*data, static_cast<std::size_t>(lane), map.x_range.min, map.x_range.max, pixel_time(map), runs);
        draw_row(RowPainter{dl, xs, map, t, lane_rows(map, lane)}, *data, static_cast<std::size_t>(lane), runs);
    }
}

double WaveKind::time_at(const PlotMapping& map, Point p) const
{
    const double pointer = std::clamp(map.to_data(p).first, data->start(), data->end());
    const auto row = row_at(*data, map, p);
    const auto change = row ? nearest_change(*data, *row, pointer, grab * pixel_time(map)) : std::nullopt;
    if (change) return *change;
    return style.tick > 0.0 ? std::clamp(std::round(pointer), data->start(), data->end()) : pointer;
}

std::optional<WaveHit> WaveKind::hit(const PlotMapping& map, Point p) const
{
    const auto row = data ? row_at(*data, map, p) : std::nullopt;
    const auto pointer = map.to_data(p);
    if (!row || !std::isfinite(pointer.first) || pointer.first > data->end()) return std::nullopt;
    const auto change = data->change_at(*row, pointer.first);
    if (!change) return std::nullopt;
    const auto times = data->times(*row);
    return WaveHit{.index = *row, .name = data->name(*row), .value = std::string{data->value(*row, *change)},
                   .time = time_at(map, p), .start = times[*change],
                   .end = *change + 1 < times.size() ? times[*change + 1] : data->end(),
                   .pointer_x = pointer.first, .pointer_y = pointer.second};
}

std::string WaveKind::describe(const KindHit& h) const
{
    const auto* w = std::get_if<WaveHit>(&h);
    if (!w) return {};
    return fmt::format("{} = {}\n{} – {}", w->name, w->value, wave_time_text(w->start, style.tick), wave_time_text(w->end, style.tick));
}

}   // namespace prism::plot
