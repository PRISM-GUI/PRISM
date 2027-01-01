#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <prism/widgets/wave_values.hpp>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Digital signals over time, one a row (add_waves), as a logic analyser or a simulator shows them:
// a line up or down for a bit, a box with its value for a bus. Unknown values (X) are red, the floating
// ones (Z) a line half way up.
namespace prism::plot {

// One letter a change for a bit ("01x1"), one text a change for a bus ({"00", "A5"}), as it is to be
// written. A bit's letters: 0 1 l h, z for floating, any other is unknown.
using WaveValues = std::variant<std::string, std::vector<std::string>>;

// At times[i] the signal became values[i], and it stays so until the next change. A change that is not later than the
// one before it, or that repeats its value, is left out; the shorter of times and values counts. Immutable, and copied
// for nothing: read the millions of a simulation once, on any thread, and show them in as many ways as you want.
class WaveChanges {
  public:
    WaveChanges() = default;
    WaveChanges(std::vector<double> times, WaveValues values);

    std::size_t size() const { return times().size(); }
    std::span<const double> times() const { return kept_ ? std::span<const double>{kept_->times} : std::span<const double>{}; }
    bool is_bit() const { return !kept_ || std::holds_alternative<std::string>(kept_->values); }
    std::string_view value(std::size_t change) const;
    // In letters; 0 when nothing changes.
    std::size_t longest_value() const { return kept_ ? kept_->longest : 0; }

  private:
    struct Kept {
        std::vector<double> times;
        WaveValues values;
        std::size_t longest = 0;
    };
    std::shared_ptr<const Kept> kept_;
};

struct Wave {
    std::string name;
    WaveChanges changes{};
    // How a bus's values are written; `width`: of the bus, in bits. The text is made when it is drawn, not before.
    WaveRadix radix = WaveRadix::Text;
    std::size_t width = 0;
    std::optional<Color> color{};   // of its line; unknown and floating values keep theirs
    bool curve = false;             // a bus drawn as a line as high as its value, from its least to its greatest
    int rows = 1;                   // how many it takes, one below the other: a curve needs some height
    std::vector<std::pair<double, double>> marks{};   // from, to: shaded in red
    bool heading = false;           // no signal: its name above those that follow
};

enum class WaveLevel { Low, High, Floating, Unknown, Value };

// What is known of a bus from its text: digits with an x among them ("0x" in front aside) are Unknown, z alone Floating.
WaveLevel bus_level(std::string_view text);

// The signals of a plot, in the order of their rows. Immutable once built.
class WaveData {
  public:
    WaveData() = default;
    // `end`: until when the last values hold, at least the last change; unset: the last change.
    explicit WaveData(std::vector<Wave> waves, std::optional<double> end = std::nullopt);

    std::size_t size() const { return waves_.size(); }
    const std::string& name(std::size_t i) const { return waves_[i].name; }
    bool is_bit(std::size_t i) const { return waves_[i].changes.is_bit(); }
    std::span<const double> times(std::size_t i) const { return waves_[i].changes.times(); }
    // As it was given, and as it is written.
    std::string_view value(std::size_t i, std::size_t change) const { return waves_[i].changes.value(change); }
    std::string text(std::size_t i, std::size_t change) const;
    WaveLevel level(std::size_t i, std::size_t change) const;
    // The change that holds at `time`; nullopt before the first one.
    std::optional<std::size_t> change_at(std::size_t i, double time) const;
    // Empty before the first change.
    std::string value_at(std::size_t i, double time) const;
    std::optional<double> next_change(std::size_t i, double after) const;
    std::optional<double> previous_change(std::size_t i, double before) const;
    double start() const { return start_; }
    double end() const { return end_; }
    const Wave& wave(std::size_t i) const { return waves_[i]; }
    // The rows of the plot: those of signal i start at first_row(i), row_count() in all.
    std::size_t row_count() const { return signal_of_row_.size(); }
    std::size_t first_row(std::size_t i) const { return first_rows_[i]; }
    std::size_t signal_of_row(std::size_t row) const { return signal_of_row_[row]; }
    // Of a curve: the height of a change from 0 to 1, NaN when its value is not known.
    double height(std::size_t i, std::size_t change) const { return heights_[i][change]; }
    // As many letters as the longest value of all rows has.
    const std::string& longest_value() const { return longest_value_; }

  private:
    std::vector<Wave> waves_;
    std::vector<std::vector<float>> heights_;       // by signal; empty but for a curve
    std::vector<std::size_t> first_rows_, signal_of_row_;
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
// pixels, not with the changes: those of one pixel are stepped over by a binary search. Columns of such changes side by
// side are one run, a block; of a curve each is its own, as their heights differ.
void wave_runs(const WaveData& data, std::size_t i, double from, double to, double pixel, std::vector<WaveRun>& out);

struct WaveStyle {
    // Seconds a unit of time lasts, when the times count something (a simulator's ticks: 1e-12); clicks then fall
    // on whole times. 0: the times are seconds, any of them.
    double tick = 0.0;
    // Pixels between a signal and the next, 2 at least: they are taken from the rows, at most half of one.
    float gap = 2.f;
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
    // Where signal i is, top and bottom.
    LaneRows rows_of(const PlotMapping& map, std::size_t i) const;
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
