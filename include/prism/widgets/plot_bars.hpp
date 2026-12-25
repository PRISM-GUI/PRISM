#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Bars: one value for each name (a file, a test) or for each interval of numbers (a histogram),
// standing on an axis of names or numbers (add_bars), or lying in rows, one name a row
// (add_bar_rows). However thin a bar is, its tooltip names it.
namespace prism::plot {

// `start` to `end` on the bars' own axis, from 0 to `value` on the other. A value that is not
// finite draws no bar. Bars of one plot must not overlap.
struct Bar {
    double start = 0.0;
    double end = 0.0;
    double value = 0.0;
    std::string name{};                  // for the tooltip; empty: the interval
    std::optional<Color> color{};        // unset: the style's
};

// Bars sorted by start. One whose start or end is not finite, or that ends before it starts, is
// dropped. Immutable once built.
class BarData {
  public:
    BarData() = default;
    // `axis_names`: names[i] is written on the bars' axis from i to i + 1; empty: numbers.
    explicit BarData(std::vector<Bar> bars, std::vector<std::string> axis_names = {});

    std::size_t size() const { return bars_.size(); }
    const Bar& bar(std::size_t i) const { return bars_[i]; }
    std::size_t source_index(std::size_t i) const { return source_index_[i]; }
    const std::vector<std::string>& axis_names() const { return axis_names_; }
    // From the first start (0 with names) to the last end; {0, 1} when empty.
    std::pair<double, double> extent() const { return extent_; }
    // The values, 0 and a little room past the longest bar; {0, 1} when all are 0.
    std::pair<double, double> value_range() const { return value_range_; }
    // The bars that touch [from, to].
    IndexRange touching(double from, double to) const;

  private:
    std::vector<Bar> bars_;
    std::vector<std::size_t> source_index_;
    std::vector<std::string> axis_names_;
    std::pair<double, double> extent_{0.0, 1.0};
    std::pair<double, double> value_range_{0.0, 1.0};
};

// One bar a name, in the order given: bar i from i to i + 1. The shorter list counts.
BarData named_bars(std::vector<std::string> names, std::span<const double> values);

struct HistogramOptions {
    std::size_t bins = 0;                                     // 0: chosen from the samples
    std::optional<std::pair<double, double>> range = std::nullopt;   // unset: from the smallest to the largest
};
// How many samples fall in each of the equal bins of a range (its two ends included); samples that
// are not finite or outside are left out. Empty when none is left.
BarData histogram(std::span<const double> samples, HistogramOptions options = {});

using NumberFormat = std::function<std::string(double)>;   // empty: plain numbers

// The bar's name, or its interval ("0.5 – 1").
std::string bar_name(const Bar& bar, const NumberFormat& edge_format = {});

struct BarStyle {
    std::optional<Color> color{};                             // unset: the theme's accent
    NumberFormat value_format{};
    NumberFormat edge_format{};                               // of the interval that names a nameless bar
};

// Bars drawn as one: a single bar, or neighbours thinner than a pixel. `low` and `high`: their
// smallest and largest value, 0 included; `tallest`: the index of the one the colour is taken from.
struct BarBlock {
    double start = 0.0;
    double end = 0.0;
    double low = 0.0;
    double high = 0.0;
    std::size_t tallest = 0;
    std::size_t count = 0;
};
// Appends the blocks of the bars `visible`, each at least a pixel (1 / px_per_unit) wide.
void merge_bars(const BarData& data, IndexRange visible, double px_per_unit, std::vector<BarBlock>& out);

using BarCache = std::vector<BarBlock>;

// Bars standing on the x axis. The pointer needs no aim: it is on the bar whose column it is in, at
// any height, and on the tallest one of a pixel that holds several.
struct BarKind {
    BarData data;
    BarStyle style;

    static constexpr bool lanes = false;
    using Cache = BarCache;
    std::optional<BothAxisFit> fit() const;
    void draw(DrawList& dl, const PlotMapping& map, const Theme& t, Cache& cache) const;
    std::optional<BarHit> hit(const PlotMapping& map, Point p) const;
    // "name\nvalue"
    std::string describe(const KindHit& h) const;
};

// Bars lying in rows: bar i in lane i, its value written at its end.
struct BarRowKind {
    BarData data;
    BarStyle style;

    using Cache = BarCache;
    std::optional<BothAxisFit> fit() const;
    void draw(DrawList& dl, const PlotMapping& map, const Theme& t, Cache& cache) const;
    std::optional<BarHit> hit(const PlotMapping& map, Point p) const;
    std::string describe(const KindHit& h) const;
};

// The plot's strip a hit bar has for itself, from edge to edge: what is lit under the pointer.
Rect bar_strip(const PlotMapping& map, const BarHit& h);

}   // namespace prism::plot
