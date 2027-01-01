#pragma once
// The graphs of set_spans, set_timeline, set_flame_graph, set_grid, set_bars and
// set_histogram, from Python data. Everything
// is checked and laid out on the calling thread; only the finished graph crosses to the logic thread.

#include "plot_columns.hpp"
#include "plot_model.hpp"

namespace prism_py {

// "s": a duration in seconds with its prefix ("4 ms"); "": a plain number; else "12.5 MB".
inline std::string amount_text(double v, const std::string& unit) {
    if (unit == "s") return prism::plot::si_duration(v);
    return unit.empty() ? fmt::format("{:.6g}", v) : fmt::format("{:.6g} {}", v, unit);
}

inline prism::plot::SpanStyle span_style(std::string unit) {
    return {.duration_format = [unit = std::move(unit)](double v) { return amount_text(v, unit); }};
}

inline float row_height_of(double pixels) {
    if (!std::isfinite(pixels) || pixels < 0.0) raise_value("row_height must be 0 (stretch the rows) or more");
    return static_cast<float>(pixels);
}

inline void check_interval(double start, double end, const std::string& where) {
    if (!std::isfinite(start) || !std::isfinite(end)) raise_value(where + ": the start or the end is not finite");
    if (end < start) raise_value(where + ": ends before it starts");
}

inline std::vector<int> lanes_of(nb::handle lanes, std::size_t count) {
    if (lanes.is_none()) return std::vector<int>(count, 0);
    std::vector<int> out;
    for (double lane : numbers_of<double>(lanes, "lanes")) {
        if (!(lane >= 0.0 && lane <= prism::plot::max_lane) || lane != std::floor(lane))
            raise_value(fmt::format("lanes[{}] must be a whole number from 0 to {}", out.size(), prism::plot::max_lane));
        out.push_back(static_cast<int>(lane));
    }
    check_same_length("lanes", out.size(), "starts", count);
    return out;
}

// One colour for all, one (or None) for each, or None for the theme's.
inline std::vector<std::optional<Color>> colors_of(nb::handle h, const char* others, std::size_t count) {
    if (h.is_none()) return std::vector<std::optional<Color>>(count);
    if (nb::isinstance<nb::str>(h)) return std::vector<std::optional<Color>>(count, hex_color(nb::cast<std::string>(h)));
    std::vector<std::optional<Color>> out;
    for (const nb::object& item : items_of(h, "colors"))
        out.push_back(item.is_none() ? std::nullopt : std::optional{hex_color(text_of(item, fmt::format("colors[{}]", out.size())))});
    check_same_length("colors", out.size(), others, count);
    return out;
}

inline prism::plot::SpanData spans_of(nb::handle starts_in, nb::handle ends_in, nb::handle lanes_in, nb::handle labels_in,
                                       nb::handle colors_in, nb::handle tips_in) {
    const auto starts = numbers_of<double>(starts_in, "starts");
    const auto ends = numbers_of<double>(ends_in, "ends");
    check_same_length("starts", starts.size(), "ends", ends.size());
    const auto lanes = lanes_of(lanes_in, starts.size());
    auto labels = labels_in.is_none() ? std::vector<std::string>(starts.size()) : texts_of(labels_in, "labels");
    check_same_length("labels", labels.size(), "starts", starts.size());
    const auto colors = colors_of(colors_in, "starts", starts.size());
    auto tips = tips_in.is_none() ? std::vector<std::string>(starts.size()) : texts_of(tips_in, "tips");
    check_same_length("tips", tips.size(), "starts", starts.size());
    std::vector<prism::plot::Span> spans;
    spans.reserve(starts.size());
    for (std::size_t i = 0; i < starts.size(); ++i) {
        check_interval(starts[i], ends[i], fmt::format("span {}", i));
        spans.push_back({starts[i], ends[i], lanes[i], std::move(labels[i]), std::move(tips[i]), colors[i]});
    }
    return prism::plot::SpanData{std::move(spans)};
}

// {"main": [...]} or [("main", [...]), ...]
inline std::vector<std::pair<nb::object, nb::object>> named_items(nb::handle h, const char* what, const char* shape) {
    const nb::object pairs = nb::isinstance<nb::dict>(h) ? nb::object(h.attr("items")()) : nb::borrow(h);
    std::vector<std::pair<nb::object, nb::object>> out;
    for (const nb::object& item : items_of(pairs, what)) {
        if (!nb::isinstance<nb::tuple>(item) || nb::len(item) != 2) raise_type(fmt::format("{} must be {}", what, shape));
        const nb::tuple pair = nb::borrow<nb::tuple>(item);
        out.emplace_back(nb::borrow(pair[0]), nb::borrow(pair[1]));
    }
    return out;
}

inline prism::plot::timeline::Interval interval_of(nb::handle h, const std::string& where) {
    if (!is_list_or_tuple(h) || nb::len(h) < 2 || nb::len(h) > 3)
        raise_type(where + " must be (start, end) or (start, end, label)");
    const auto parts = items_of(h, where);
    prism::plot::timeline::Interval out;
    if (!nb::try_cast(parts[0], out.start) || !nb::try_cast(parts[1], out.end))
        raise_type(where + ": the start and the end must be numbers");
    check_interval(out.start, out.end, where);
    if (parts.size() == 3) out.label = text_of(parts[2], where + ": the label");
    return out;
}

inline std::vector<prism::plot::timeline::Track> tracks_of(nb::handle h) {
    std::vector<prism::plot::timeline::Track> out;
    for (const auto& [name, intervals] : named_items(h, "tracks", "{name: intervals} or a list of (name, intervals)")) {
        prism::plot::timeline::Track track{text_of(name, "a track's name"), {}};
        for (const nb::object& item : items_of(intervals, fmt::format("the intervals of '{}'", track.name)))
            track.intervals.push_back(interval_of(item, fmt::format("interval {} of '{}'", track.intervals.size(), track.name)));
        out.push_back(std::move(track));
    }
    return out;
}

inline double weight_of(nb::handle h, std::size_t i) {
    double weight = 0.0;
    if (is_text(h) || !nb::try_cast(h, weight)) raise_type(fmt::format("the weight of stack {} is not a number", i));
    if (!std::isfinite(weight) || weight < 0.0) raise_value(fmt::format("the weight of stack {} must be 0 or more", i));
    return weight;
}

inline void add_stack(prism::plot::flame::Stacks& stacks, nb::handle frames, double weight, std::size_t i) {
    const auto names = texts_of(frames, fmt::format("the frames of stack {}", i));
    const std::vector<std::string_view> views(names.begin(), names.end());
    if (std::ranges::all_of(views, [](auto v) { return v.empty(); })) raise_value(fmt::format("stack {} has no frame", i));
    stacks.add(views, weight);
}

inline prism::plot::flame::Stacks folded_stacks(const std::string& text) {
    auto stacks = prism::plot::flame::parse_folded(text);
    const bool blank = text.find_first_not_of(" \t\r\n") == std::string::npos;
    if (!blank && stacks.nodes().size() == 1) raise_value("no line of the text is a folded stack: \"main;load;read 12\"");
    return stacks;
}

inline prism::plot::flame::Stacks stacks_of(nb::handle h) {
    if (nb::isinstance<nb::str>(h)) return folded_stacks(nb::cast<std::string>(h));
    prism::plot::flame::Stacks stacks;
    std::size_t i = 0;
    for (const auto& [frames, weight] : named_items(h, "stacks", "folded text, {frames: weight} or a list of (frames, weight)")) {
        add_stack(stacks, frames, weight_of(weight, i), i);
        ++i;
    }
    return stacks;
}

inline void check_increasing(const std::vector<double>& v, const char* what) {
    check_finite(v, what);
    const auto bad = std::ranges::adjacent_find(v, std::greater_equal<>{});
    if (bad != v.end()) raise_value(fmt::format("{} must increase: {}[{}] does not", what, what, bad - v.begin() + 1));
}

// `count` cells from `h`: where each starts (the last is as wide as the one before it), the
// count + 1 edges, or None for 0, 1, 2...
inline std::vector<double> edges_of(nb::handle h, const char* what, std::size_t count) {
    std::vector<double> edges;
    if (h.is_none()) {
        for (std::size_t i = 0; i <= count; ++i) edges.push_back(static_cast<double>(i));
        return edges;
    }
    edges = numbers_of<double>(h, what);
    if (edges.size() != count && edges.size() != count + 1)
        raise_value(fmt::format("{} has {} values for {} cells: give {} starts or {} edges", what, edges.size(), count, count, count + 1));
    check_increasing(edges, what);
    if (edges.size() == count) edges.push_back(edges.back() + (count > 1 ? edges[count - 1] - edges[count - 2] : 1.0));
    return edges;
}

inline std::optional<std::pair<double, double>> range_of(nb::handle h) {
    if (h.is_none()) return std::nullopt;
    const auto ends = numbers_of<double>(h, "range");
    if (ends.size() != 2) raise_value("range must be (low, high)");
    check_increasing(ends, "range");
    return std::pair{ends[0], ends[1]};
}

inline prism::plot::Grid grid_of(nb::handle values, nb::handle rows, nb::handle columns) {
    Table table = table_of(values, "values");
    if (table.rows == 0 || table.columns == 0) raise_value("values is empty: clear_graph() shows no grid");
    auto row_edges = edges_of(rows, "rows", table.rows);
    auto column_edges = edges_of(columns, "columns", table.columns);
    std::vector<double> starts(row_edges.begin(), row_edges.end() - 1);
    std::vector<double> ends(row_edges.begin() + 1, row_edges.end());
    return prism::plot::Grid{std::move(starts), std::move(column_edges), std::move(table.values), {.row_ends = std::move(ends)}};
}

inline prism::plot::ValueScale value_scale_of(const std::string& scale, nb::handle range) {
    using prism::plot::ValueScale;
    ValueScale out = choice_of<ValueScale>(scale, "scale", {{"linear", ValueScale{}},
                                                            {"log", ValueScale{.kind = ValueScale::Log}},
                                                            {"db", ValueScale{.kind = ValueScale::Log, .already_db = true}},
                                                            {"log10", ValueScale{.kind = ValueScale::Log10}}});
    if (is_text(range)) {
        out.exact = choice_of<bool>(text_of(range, "range"), "range", {{"full", true}});
        return out;
    }
    const auto ends = range_of(range);
    if (ends && out.kind == ValueScale::Log10 && ends->first <= 0) raise_value("range must be above zero with scale=\"log10\"");
    if (ends) out.range = {static_cast<float>(ends->first), static_cast<float>(ends->second)};
    return out;
}

inline prism::plot::ColorMap color_map_of(const std::string& name) {
    using prism::plot::ColorMap;
    return choice_of<ColorMap>(name, "colors", {{"viridis", ColorMap::Viridis}, {"magma", ColorMap::Magma},
                                                {"inferno", ColorMap::Inferno}, {"grey", ColorMap::Grey},
                                                {"diverging", ColorMap::Diverging}});
}

inline prism::plot::GridStyle grid_style_of(const std::string& colors, const std::string& scale, nb::handle range,
                                            const std::string& reduce, bool rows_up, const std::string& unit) {
    using namespace prism::plot;
    GridStyle style{.map = color_map_of(colors),
                    .scale = value_scale_of(scale, range),
                    .reduce = choice_of<Reduce>(reduce, "reduce", {{"max", Reduce::Max}, {"mean", Reduce::Mean}}),
                    .orientation = rows_up ? GridOrientation::FrequencyX : GridOrientation::TimeX};
    const bool powers = style.scale.kind == ValueScale::Log10;
    if (!unit.empty())
        style.value_format = [unit, powers](double v) { return powers ? fmt::format("{} {}", power_text(std::log10(v)), unit) : fmt::format("{:.3g} {}", v, unit); };
    return style;
}

inline prism::plot::BarData bars_of(nb::handle names_in, nb::handle values_in, nb::handle colors_in) {
    auto names = texts_of(names_in, "names");
    const auto values = numbers_of<double>(values_in, "values");
    check_same_length("names", names.size(), "values", values.size());
    const auto colors = colors_of(colors_in, "names", names.size());
    std::vector<prism::plot::Bar> bars;
    bars.reserve(names.size());
    for (std::size_t i = 0; i < names.size(); ++i)
        bars.push_back({.start = double(i), .end = double(i + 1), .value = values[i], .name = names[i], .color = colors[i]});
    return prism::plot::BarData{std::move(bars), std::move(names)};
}

inline prism::plot::BarData histogram_of(nb::handle samples, std::optional<std::int64_t> bins, nb::handle range) {
    constexpr std::int64_t most_bins = 100'000;
    if (bins && (*bins < 1 || *bins > most_bins)) raise_value(fmt::format("bins must be from 1 to {}", most_bins));
    return prism::plot::histogram(numbers_of<double>(samples, "samples"),
                                  {.bins = static_cast<std::size_t>(bins.value_or(0)), .range = range_of(range)});
}

inline void check_never_back(const std::vector<double>& times, const std::string& what) {
    check_finite(times, what);
    const auto bad = std::ranges::adjacent_find(times, std::greater<>{});
    if (bad != times.end()) raise_value(fmt::format("{}[{}] is before the one it follows", what, bad - times.begin() + 1));
}

inline prism::plot::WaveRadix wave_radix_of(const std::string& name, const std::string& wave) {
    using prism::plot::WaveRadix;
    static constexpr std::array radixes{std::pair{"text", WaveRadix::Text}, std::pair{"hex", WaveRadix::Hex},
                                        std::pair{"decimal", WaveRadix::Decimal}, std::pair{"signed", WaveRadix::Signed},
                                        std::pair{"binary", WaveRadix::Binary}, std::pair{"octal", WaveRadix::Octal},
                                        std::pair{"ascii", WaveRadix::Ascii}};
    for (const auto& [word, radix] : radixes)
        if (name == word) return radix;
    raise_value(fmt::format("the radix of '{}' must be text, hex, decimal, signed, binary, octal or ascii", wave));
}

inline std::vector<std::pair<double, double>> wave_marks_of(nb::handle h, const std::string& wave) {
    std::vector<std::pair<double, double>> out;
    for (const nb::object& item : items_of(h, "marks")) {
        const auto ends = range_of(item);
        if (!ends) raise_type(fmt::format("the marks of '{}' must be (start, end)", wave));
        out.push_back(*ends);
    }
    return out;
}

// What a dict says of a signal besides its name, times and values.
inline void dress_wave(prism::plot::Wave& wave, const nb::dict& said) {
    constexpr int most_rows = 100;
    constexpr std::int64_t most_bits = 1 << 20;
    for (const auto& [key, value] : said) {
        const std::string what = text_of(key, "a key of a wave");
        if (what == "name" || what == "times" || what == "values" || what == "changes") continue;
        if (what == "radix") wave.radix = wave_radix_of(text_of(value, "radix"), wave.name);
        else if (what == "color") wave.color = value.is_none() ? std::nullopt : std::optional{hex_color(text_of(value, "color"))};
        else if (what == "curve") wave.curve = nb::cast<bool>(value);
        else if (what == "heading") wave.heading = nb::cast<bool>(value);
        else if (what == "marks") wave.marks = wave_marks_of(value, wave.name);
        else if (what == "width") {
            const auto bits = nb::cast<std::int64_t>(value);
            if (bits < 0 || bits > most_bits) raise_value(fmt::format("the width of '{}' must be from 0 to {}", wave.name, most_bits));
            wave.width = static_cast<std::size_t>(bits);
        } else if (what == "rows") {
            wave.rows = nb::cast<int>(value);
            if (wave.rows < 1 || wave.rows > most_rows) raise_value(fmt::format("the rows of '{}' must be from 1 to {}", wave.name, most_rows));
        } else raise_value(fmt::format("'{}' has a key set_waves() does not know: '{}'", wave.name, what));
    }
}

// (name, times, values), or a dict of these with what else is said of the signal.
inline nb::tuple wave_parts(nb::handle h, std::size_t i) {
    if (nb::isinstance<nb::tuple>(h) && nb::len(h) == 3) return nb::borrow<nb::tuple>(h);
    if (!nb::isinstance<nb::dict>(h)) raise_type(fmt::format("waves[{}] must be (name, times, values)", i));
    const nb::dict said = nb::borrow<nb::dict>(h);
    if (!said.contains("name")) raise_value(fmt::format("waves[{}] has no name", i));
    const nb::object times = said.contains("times") ? nb::object(said["times"]) : nb::list();
    const nb::object values = said.contains("values") ? nb::object(said["values"]) : nb::list();
    return nb::make_tuple(nb::object(said["name"]), times, values);
}

inline prism::plot::WaveChanges wave_changes_of(nb::handle times_in, nb::handle values_in, const std::string& wave) {
    const std::string times_name = fmt::format("the times of '{}'", wave), values_name = fmt::format("the values of '{}'", wave);
    auto times = numbers_of<double>(times_in, times_name);
    check_never_back(times, times_name);
    prism::plot::WaveValues values;
    if (nb::isinstance<nb::str>(values_in)) values = nb::cast<std::string>(values_in);
    else values = texts_of(values_in, values_name);
    check_same_length(times_name, times.size(), values_name, std::visit([](const auto& v) { return v.size(); }, values));
    return {std::move(times), std::move(values)};
}

inline prism::plot::Wave wave_of(nb::handle h, std::size_t i) {
    const nb::tuple parts = wave_parts(h, i);
    prism::plot::Wave wave{text_of(parts[0], fmt::format("the name of waves[{}]", i))};
    if (nb::isinstance<nb::dict>(h)) {
        const nb::dict said = nb::borrow<nb::dict>(h);
        dress_wave(wave, said);
        if (said.contains("changes")) {
            const nb::object changes = said["changes"];
            if (!nb::isinstance<prism::plot::WaveChanges>(changes)) raise_type(fmt::format("the changes of '{}' must be a WaveChanges", wave.name));
            wave.changes = nb::cast<prism::plot::WaveChanges>(changes);
            return wave;
        }
    }
    wave.changes = wave_changes_of(parts[1], parts[2], wave.name);
    return wave;
}

inline prism::plot::WaveData waves_of(nb::handle h, std::optional<double> end) {
    if (end && !std::isfinite(*end)) raise_value("end is not finite");
    std::vector<prism::plot::Wave> waves;
    for (const nb::object& item : items_of(h, "waves")) waves.push_back(wave_of(item, waves.size()));
    return prism::plot::WaveData{std::move(waves), end};
}

inline prism::plot::WaveStyle wave_style_of(std::optional<double> tick, double gap) {
    if (tick && !(std::isfinite(*tick) && *tick > 0.0)) raise_value("tick must be more than 0 seconds, or None");
    if (!(std::isfinite(gap) && gap >= 0.0)) raise_value("gap must be 0 pixels or more");
    return {.tick = tick.value_or(0.0), .gap = static_cast<float>(gap)};
}

// A time, a pair of times (None for one not wanted) or None for no cursor.
inline prism::plot::PlotCursors cursors_of(nb::handle h) {
    const auto one = [](nb::handle v) -> std::optional<double> {
        if (v.is_none()) return std::nullopt;
        double x = 0.0;
        if (is_text(v) || !nb::try_cast(v, x)) raise_type("cursors must be a number, a pair of them or None");
        if (!std::isfinite(x)) raise_value("a cursor is not finite");
        return x;
    };
    if (!is_list_or_tuple(h)) return {one(h), std::nullopt};
    const auto pair = items_of(h, "cursors");
    if (pair.size() != 2) raise_value("cursors must be a number, a pair of them or None");
    return {one(pair[0]), one(pair[1])};
}

}  // namespace prism_py
