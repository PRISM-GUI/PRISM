#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Digital signals over time, one a row (add_waves), as a logic analyser or a simulator shows them:
// a line up or down for a bit, a box with its value for a bus. Unknown values (X) are red, the floating
// ones (Z) a line half way up.
namespace prism::plot {

// One letter a change for a bit ("01x1"), one text a change for a bus ({"00", "A5"}), as it is to be
// written. A bit's letters: 0 1 l h, z for floating, any other is unknown.
using WaveValues = std::variant<std::string, std::vector<std::string>>;

// At times[i] the signal became values[i], and it stays so until the next change.
struct Wave {
    std::string name;
    std::vector<double> times;
    WaveValues values;
};

enum class WaveLevel { Low, High, Floating, Unknown, Value };

// What is known of a bus from its text: digits with an x among them ("0x" in front aside) are Unknown, z alone Floating.
WaveLevel bus_level(std::string_view text);

// The signals of a plot, in the order of their rows. A change that is not later than the one before it, or
// that repeats its value, is left out; the shorter of times and values counts. Immutable once built.
class WaveData {
  public:
    WaveData() = default;
    // `end`: until when the last values hold, at least the last change; unset: the last change.
    explicit WaveData(std::vector<Wave> waves, std::optional<double> end = std::nullopt);

    std::size_t size() const { return waves_.size(); }
    const std::string& name(std::size_t i) const { return waves_[i].name; }
    bool is_bit(std::size_t i) const { return std::holds_alternative<std::string>(waves_[i].values); }
    std::span<const double> times(std::size_t i) const { return waves_[i].times; }
    std::string_view value(std::size_t i, std::size_t change) const;
    WaveLevel level(std::size_t i, std::size_t change) const;
    // The change that holds at `time`; nullopt before the first one.
    std::optional<std::size_t> change_at(std::size_t i, double time) const;
    // Empty before the first change.
    std::string_view value_at(std::size_t i, double time) const;
    std::optional<double> next_change(std::size_t i, double after) const;
    std::optional<double> previous_change(std::size_t i, double before) const;
    double start() const { return start_; }
    double end() const { return end_; }
    // The longest value of all rows, in letters.
    const std::string& longest_value() const { return longest_value_; }

  private:
    std::vector<Wave> waves_;
    std::string longest_value_;
    double start_ = 0.0;
    double end_ = 1.0;
};

// One value held from `from` to `to` (changes == 1), or changes too close to be told apart.
struct WaveRun {
    double from = 0.0;
    double to = 0.0;
    std::size_t change = 0;    // the last one
    std::size_t changes = 1;
};
// Appends the runs of row `i` between two times, where `pixel` is the time one pixel lasts. The cost goes with the
// pixels, not with the changes: those of one pixel are stepped over by a binary search.
void wave_runs(const WaveData& data, std::size_t i, double from, double to, double pixel, std::vector<WaveRun>& out);

struct WaveStyle {
    // Seconds a unit of time lasts, when the times count something (a simulator's ticks: 1e-12); clicks then fall
    // on whole times. 0: the times are seconds, any of them.
    double tick = 0.0;
};

// `time` with the unit that suits it: "12.5 ns". `tick` as in WaveStyle.
std::string wave_time_text(double time, double tick = 0.0);

struct WaveKind {
    std::shared_ptr<const WaveData> data;
    WaveStyle style;

    using Cache = std::vector<WaveRun>;
    std::optional<BothAxisFit> fit() const;
    void draw(DrawList& dl, const PlotMapping& map, const Theme& t, Cache& cache) const;
    std::optional<WaveHit> hit(const PlotMapping& map, Point p) const;
    // "name = value\nfrom – to"
    std::string describe(const KindHit& h) const;
    // The time meant by a pixel: that of the row's change next to it if there is one, else the pixel's own.
    double time_at(const PlotMapping& map, Point p) const;
};

// Two times marked on a plot, each by a line from top to bottom with its time under it.
struct PlotCursors {
    std::optional<double> first;
    std::optional<double> second;
    bool operator==(const PlotCursors&) const = default;
};

}   // namespace prism::plot
