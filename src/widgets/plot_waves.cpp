#include <prism/widgets/plot_waves.hpp>
#include <prism/ui/text_metrics.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace prism::plot {

namespace {

constexpr double narrowest = 2.0;      // pixels: changes closer than that are drawn as one block
constexpr float line_px = 1.5f;
constexpr float least_gap = 2.f;       // what lane_rows leaves
constexpr float grab = 5.f;            // pixels between a click and the change it means
constexpr float text_pad = 4.f;

// Both of one length, each change later than the one before and of another value.
void clean(std::vector<double>& times, WaveValues& any_values)
{
    std::visit([&](auto& values) {
        const std::size_t count = std::min(times.size(), values.size());
        std::size_t kept = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(times[i])) continue;
            if (kept > 0 && (times[i] <= times[kept - 1] || values[i] == values[kept - 1])) continue;
            if (kept != i) {
                times[kept] = times[i];
                values[kept] = std::move(values[i]);
            }
            ++kept;
        }
        times.resize(kept);
        values.resize(kept);
    }, any_values);
}

std::size_t longest_of(const WaveValues& any_values)
{
    const auto* texts = std::get_if<std::vector<std::string>>(&any_values);
    if (!texts) return std::get<std::string>(any_values).empty() ? 0 : 1;
    const auto longest = std::ranges::max_element(*texts, {}, &std::string::size);
    return longest == texts->end() ? 0 : longest->size();
}

WaveLevel bit_level(char c)
{
    switch (c) {
    case '0': case 'l': case 'L': return WaveLevel::Low;
    case '1': case 'h': case 'H': return WaveLevel::High;
    case 'z': case 'Z': return WaveLevel::Floating;
    default: return WaveLevel::Unknown;
    }
}

constexpr int most_rows = 100;

// NaN where a value is not known; all in the middle when they are the same.
std::vector<float> heights_of(const Wave& w)
{
    if (!w.curve || w.changes.is_bit()) return {};
    std::vector<double> numbers(w.changes.size());
    for (std::size_t i = 0; i < numbers.size(); ++i) numbers[i] = wave_value_number(w.changes.value(i), w.width, w.radix);
    double least = std::numeric_limits<double>::infinity(), most = -least;
    for (const double n : numbers)
        if (std::isfinite(n)) least = std::min(least, n), most = std::max(most, n);
    std::vector<float> heights(numbers.size());
    std::ranges::transform(numbers, heights.begin(), [&](double n) {
        if (!std::isfinite(n)) return std::numeric_limits<float>::quiet_NaN();
        return most > least ? static_cast<float>((n - least) / (most - least)) : 0.5f;
    });
    return heights;
}

std::size_t longest_text_of(const Wave& w)
{
    const bool as_given = w.changes.is_bit() || w.radix == WaveRadix::Text || w.changes.size() == 0;
    return as_given ? w.changes.longest_value() : wave_value_length(w.width, w.radix);
}

struct RowPainter {
    DrawList& dl;
    const SpanXScale& xs;
    const PlotMapping& map;
    const Theme& t;
    LaneRows rows;
    std::optional<Color> color{};   // the signal's own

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

Color with_alpha(Color c, std::uint8_t alpha) { return Color::rgba(c.r, c.g, c.b, alpha); }

bool is_known(WaveLevel l) { return l == WaveLevel::Low || l == WaveLevel::High; }

void draw_bit_run(const RowPainter& p, const WaveRun& run, WaveLevel level, bool from_known)
{
    const Color wire = p.color.value_or(p.t.line_added);
    if (run.changes > 1) return p.block(run, with_alpha(wire, 170));
    if (from_known && is_known(level)) p.edge(run, wire);
    if (level == WaveLevel::High) p.block(run, with_alpha(wire, 30));
    if (is_known(level)) p.level_line(run, level == WaveLevel::High ? p.rows.top : p.low(), wire);
    else if (level == WaveLevel::Floating) p.level_line(run, p.middle(), p.t.warning);
    else p.block(run, with_alpha(p.t.error, 110));
}

void draw_bus_text(const RowPainter& p, const WaveData& data, std::size_t i, const WaveRun& run)
{
    const float line = line_height(p.t.measurer, tick_font_size);
    if (p.rows.height().raw() < line) return;
    const X left = std::max(p.left(run), p.map.left()) + DX{text_pad};
    const X right = std::min(p.left(run) + DX{p.width(run).raw()}, p.map.right()) - DX{text_pad / 2.f};
    if (right - left < DX{tick_font_size / 2.f}) return;
    std::string text = fit_label(p.t.measurer, data.text(i, run.change), Width{(right - left).raw()}, tick_font_size);
    if (text.empty()) return;
    p.dl.text(std::move(text), Point{left, p.rows.top + DY{(p.rows.height().raw() - line) / 2.f}}, tick_font_size, p.t.text);
}

void draw_bus_run(const RowPainter& p, const WaveData& data, std::size_t i, const WaveRun& run)
{
    const WaveLevel level = data.level(i, run.change);
    const Color own = p.color.value_or(p.t.accent);
    const Color wire = level == WaveLevel::Unknown ? p.t.error : own;
    if (run.changes > 1) return p.block(run, with_alpha(own, 170));
    if (level == WaveLevel::Floating) return p.level_line(run, p.middle(), p.t.warning);
    p.block(run, with_alpha(wire, level == WaveLevel::Unknown ? 90 : 36));
    p.level_line(run, p.rows.top, wire);
    p.level_line(run, p.low(), wire);
    p.edge(run, wire);
    draw_bus_text(p, data, i, run);
}

// The heights a run takes: of all its changes when they are too close to be told apart.
// simplify: every change in sight is read when the view holds more than the pixels do; a pyramid of the least and the
// greatest would make a million of them cost what the pixels cost.
std::pair<float, float> heights_in(const WaveData& data, std::size_t i, const WaveRun& run)
{
    float least = std::numeric_limits<float>::infinity(), most = -least;
    for (std::size_t change = run.change + 1 - run.changes; change <= run.change; ++change)
        if (const auto h = static_cast<float>(data.height(i, change)); std::isfinite(h)) least = std::min(least, h), most = std::max(most, h);
    return {least, most};
}

void draw_curve(const RowPainter& p, const WaveData& data, std::size_t i, std::span<const WaveRun> runs)
{
    const Color wire = p.color.value_or(p.t.accent);
    const float room = p.rows.height().raw() - line_px;
    const auto y_of = [&](float height) { return p.rows.top + DY{(1.f - height) * room}; };
    std::optional<float> before;
    for (const WaveRun& run : runs) {
        const auto [least, most] = heights_in(data, i, run);
        if (!(least <= most)) {
            p.block(run, with_alpha(p.t.error, 110));
            before.reset();
            continue;
        }
        const float from = std::min(least, before.value_or(least)), to = std::max(most, before.value_or(most));
        const Width rise = run.changes > 1 ? p.width(run) : Width{line_px};
        p.dl.filled_rect(Rect{Point{p.left(run), y_of(to)}, Size{rise, Height{(to - from) * room + line_px}}}, wire);
        if (run.changes == 1) p.level_line(run, y_of(least), wire);
        before = static_cast<float>(data.height(i, run.change));
        if (!std::isfinite(*before)) before.reset();
    }
}

void draw_heading(const RowPainter& p)
{
    p.dl.filled_rect(Rect{Point{p.map.left(), p.rows.top}, Size{p.map.plot_area.extent.w, p.rows.height()}}, with_alpha(p.t.text, 14));
}

// Marks a pixel or less apart are drawn as one.
void draw_marks(const RowPainter& p, const std::vector<std::pair<double, double>>& marks)
{
    auto mark = std::ranges::partition_point(marks, [&](const auto& m) { return m.second < p.map.x_range.min; });
    while (mark != marks.end() && mark->first <= p.map.x_range.max) {
        const X left = p.xs.to_pixel(mark->first);
        X right = std::max(p.xs.to_pixel(mark->second), left + DX{2.f});
        for (++mark; mark != marks.end() && p.xs.to_pixel(mark->first) <= right + DX{1.f}; ++mark)
            right = std::max(right, p.xs.to_pixel(mark->second));
        p.dl.filled_rect(Rect{Point{left, p.rows.top}, Size{Width{(right - left).raw()}, p.rows.height()}}, with_alpha(p.t.error, 80));
    }
}

void draw_row(const RowPainter& p, const WaveData& data, std::size_t i, std::span<const WaveRun> runs)
{
    if (data.wave(i).heading) return draw_heading(p);
    if (data.wave(i).curve && !data.is_bit(i)) return draw_curve(p, data, i, runs);
    bool known_before = false;
    for (const WaveRun& run : runs) {
        const WaveLevel level = data.level(i, run.change);
        if (data.is_bit(i)) draw_bit_run(p, run, level, known_before);
        else draw_bus_run(p, data, i, run);
        known_before = run.changes == 1 && is_known(level);
    }
}

std::optional<std::size_t> row_at(const WaveData& data, const PlotMapping& map, Point p)
{
    const double lane = std::floor(lane_space(map.to_data(p).second, map.lane_order));
    if (!(lane >= 0.0 && lane < static_cast<double>(data.row_count()))) return std::nullopt;
    return data.signal_of_row(static_cast<std::size_t>(lane));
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

WaveChanges::WaveChanges(std::vector<double> times, WaveValues values)
{
    clean(times, values);
    const std::size_t longest = longest_of(values);
    kept_ = std::make_shared<const Kept>(Kept{std::move(times), std::move(values), longest});
}

std::string_view WaveChanges::value(std::size_t change) const
{
    if (const auto* letters = std::get_if<std::string>(&kept_->values)) return std::string_view{*letters}.substr(change, 1);
    return std::get<std::vector<std::string>>(kept_->values)[change];
}

WaveData::WaveData(std::vector<Wave> waves, std::optional<double> end) : waves_{std::move(waves)}
{
    std::optional<double> first, last;
    std::size_t longest = 0;
    heights_.reserve(waves_.size());
    first_rows_.reserve(waves_.size());
    for (Wave& w : waves_) {
        heights_.push_back(heights_of(w));
        first_rows_.push_back(signal_of_row_.size());
        signal_of_row_.resize(signal_of_row_.size() + static_cast<std::size_t>(std::clamp(w.rows, 1, most_rows)), first_rows_.size() - 1);
        std::erase_if(w.marks, [](const auto& m) { return !(m.first <= m.second); });
        std::ranges::sort(w.marks);
        const auto times = w.changes.times();
        if (times.empty()) continue;
        first = std::min(first.value_or(times.front()), times.front());
        last = std::max(last.value_or(times.back()), times.back());
        longest = std::max(longest, longest_text_of(w));
    }
    longest_value_.assign(longest, '0');
    start_ = first.value_or(0.0);
    end_ = std::max(last.value_or(start_), end && std::isfinite(*end) ? *end : start_);
    if (!(end_ > start_)) end_ = start_ + 1.0;
}

std::string WaveData::text(std::size_t i, std::size_t change) const
{
    if (is_bit(i)) return std::string{value(i, change)};
    return wave_value_text(value(i, change), waves_[i].width, waves_[i].radix);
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

std::string WaveData::value_at(std::size_t i, double time) const
{
    const auto change = change_at(i, time);
    return change ? text(i, *change) : std::string{};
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
    const bool joined = !data.wave(i).curve || data.is_bit(i);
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
        if (joined && !out.empty() && out.back().changes > 1 && out.back().to >= at) {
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
    return BothAxisFit{AxisRange{data->start(), data->end(), true}, AxisRange{0.0, static_cast<double>(data->row_count()), true}};
}

void WaveKind::draw(DrawList& dl, const PlotMapping& map, const Theme& t, Cache& runs) const
{
    const SpanXScale xs{map};
    if (!data || !xs.usable()) return;
    const auto [first, last] = visible_lanes(map, static_cast<int>(data->row_count()));
    if (first >= last) return;
    for (std::size_t i = data->signal_of_row(static_cast<std::size_t>(first)); i <= data->signal_of_row(static_cast<std::size_t>(last) - 1); ++i) {
        const RowPainter painter{dl, xs, map, t, rows_of(map, i), data->wave(i).color};
        runs.clear();
        wave_runs(*data, i, map.x_range.min, map.x_range.max, pixel_time(map), runs);
        draw_row(painter, *data, i, runs);
        draw_marks(painter, data->wave(i).marks);
    }
}

LaneRows WaveKind::rows_of(const PlotMapping& map, std::size_t i) const
{
    const std::size_t next = i + 1 < data->size() ? data->first_row(i + 1) : data->row_count();
    const LaneRows first = lane_rows(map, static_cast<int>(data->first_row(i))), last = lane_rows(map, static_cast<int>(next) - 1);
    const DY apart{std::clamp((style.gap - least_gap) / 2.f, 0.f, first.height().raw() / 4.f)};   // half above, half below: the name stays beside it
    return LaneRows{first.top + apart, last.bottom - apart};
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
    return WaveHit{.index = *row, .name = data->name(*row), .value = data->text(*row, *change),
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
