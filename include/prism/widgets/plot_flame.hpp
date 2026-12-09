#pragma once
#include <prism/widgets/plot_spans.hpp>
#include <prism/widgets/plot_timeline.hpp>
#include <cstddef>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Flame graphs: call stacks with weights (samples, bytes, time), merged by call path and laid
// out as spans. A frame's x is the weight before it among its siblings (siblings by name, from
// the parent's left edge), its width its total weight, its lane its depth.
namespace prism::plot::flame {

// Icicle: roots on top (lane 0 at the top). Flame: roots at the bottom. Only the plot's lane
// order differs (add_flame_graph sets it); the lanes in the data are the depth either way.
enum class Orientation { Icicle, Flame };

// Weights by call path. A frame's self weight is what its own path received; its total adds
// everything below it.
class Stacks {
  public:
    struct Node {
        std::string name;
        std::size_t parent = 0;
        double self = 0.0;
        std::map<std::string, std::size_t, std::less<>> children;   // by name: the layout order
    };

    // Root-first frames. Empty frame names are dropped; a call with no frame left, or a
    // weight that is not finite and positive, adds nothing.
    void add(std::span<const std::string_view> frames, double weight);
    std::span<const Node> nodes() const { return nodes_; }   // [0] is the unnamed root

  private:
    std::vector<Node> nodes_ = std::vector<Node>(1);
};

// The folded format of flamegraph.pl and perf script collapsers: "a;b;c 12" per line, frames
// root-first, weight after the last space. Blank lines, lines without a number at the end, and
// non-positive weights are skipped; CR LF is fine; empty frames (";;") are dropped.
Stacks parse_folded(std::string_view text);

// Nested spans become call paths (track name, then enclosing spans, then the span); a span's
// weight is its duration minus its children's, so totals come out as the durations.
Stacks from_timeline(const timeline::TimelineData& data);

struct FrameStat {
    double total = 0.0;
    double self = 0.0;
};

struct FlameData {
    SpanData spans;                 // x = weight, lane = depth
    std::vector<FrameStat> frames;  // indexed by SpanHit::source_index
    double total = 0.0;             // all weight: 100 %
    Orientation orientation = Orientation::Icicle;

    const FrameStat& frame(std::size_t source_index) const { return frames[source_index]; }
};

FlameData layout(const Stacks& stacks, Orientation orientation = Orientation::Icicle);

// The graph kind behind add_flame_graph: spans that describe themselves as
// "name — total (p%), self weight". Weights print with style.duration_format, else as plain numbers.
struct FlameKind {
    SpanKind spans;
    std::vector<FrameStat> frames;
    double total = 0.0;

    BothAxisFit fit() const { return spans.fit(); }
    void draw(DrawList& dl, const PlotMapping& map, const Theme& t, KindDrawCache& cache) const
    {
        spans.draw(dl, map, t, cache);
    }
    std::optional<SpanHit> hit(const PlotMapping& map, Point p) const { return spans.hit(map, p); }
    std::string describe(const SpanHit& h) const;
};

FlameKind make_kind(FlameData data, SpanStyle style = {});

}   // namespace prism::plot::flame
