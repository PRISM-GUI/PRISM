#pragma once
#include <prism/widgets/plot_render.hpp>
#include <any>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Graph kinds: what a plot draws besides its line series, behind one small interface (fit,
// draw, hit, describe). Spans are the first kind: `{start, end, lane, label}` rectangles, x from
// start to end in data units and y one lane high (lane .. lane + 1).
namespace prism::plot {

struct Span {
    double start = 0.0;
    double end = 0.0;
    int lane = 0;
    std::string label;
    std::string tip{};            // what the tooltip says; empty: the label and the duration
    std::optional<Color> color{};   // none: one of the theme's, by the label
    bool operator==(const Span&) const = default;
};

// Lanes run from 0 to max_lane: a span on a higher (or negative) lane is dropped, so a lane taken
// from untrusted input (a thread id, a parsed number) cannot make lane arithmetic overflow.
inline constexpr int max_lane = (1 << 20) - 1;

// A plot reads size() once, then span(i) for every index below it, when the spans are added:
// the kind keeps its own sorted copy, so the source may change afterwards.
template <typename T>
concept SpanSource = requires(const T& src, std::size_t i) {
    { src.size() } -> std::convertible_to<std::size_t>;
    { src.span(i) } -> std::convertible_to<Span>;
};

// Indices [first, last) into a SpanData.
struct IndexRange {
    std::size_t first = 0;
    std::size_t last = 0;
    bool empty() const { return first >= last; }
    std::size_t size() const { return empty() ? 0 : last - first; }
    bool operator==(const IndexRange&) const = default;
};

// Spans sorted by (lane, start), with what drawing and hit testing search on. Bad spans
// (a non-finite time, end before start, a lane outside 0..max_lane) are dropped when it is
// built; zero-length ones are kept. Immutable once built.
class SpanData {
  public:
    SpanData() = default;
    explicit SpanData(std::vector<Span> spans);

    template <SpanSource S>
        requires(!std::same_as<std::remove_cvref_t<S>, SpanData>)
    explicit SpanData(const S& source)
        : SpanData(copy_spans(source))
    {}

    std::size_t size() const { return spans_.size(); }
    const Span& span(std::size_t i) const { return spans_[i]; }
    // The largest end among the spans of i's lane up to and including i.
    double max_end(std::size_t i) const { return max_end_[i]; }
    std::uint32_t label_hash(std::size_t i) const { return label_hash_[i]; }
    // Where span i was in the caller's input, before sorting and dropping bad spans.
    std::size_t source_index(std::size_t i) const { return source_index_[i]; }
    // One past the highest lane; 0 when empty.
    int lane_count() const { return spans_.empty() ? 0 : spans_.back().lane + 1; }
    IndexRange lane_range(int lane) const;
    // The lowest lane >= `from` that holds a span: lanes may be sparse (a thread id as lane).
    std::optional<int> next_lane(int from) const;
    // Smallest start and largest end; {0, 1} when empty.
    std::pair<double, double> x_extent() const { return x_extent_; }

  private:
    template <SpanSource S>
    static std::vector<Span> copy_spans(const S& source)
    {
        std::vector<Span> out;
        const std::size_t n = source.size();
        out.reserve(n);
        for (std::size_t i = 0; i < n; ++i) out.push_back(Span(source.span(i)));
        return out;
    }

    std::vector<Span> spans_;
    std::vector<double> max_end_;
    std::vector<std::uint32_t> label_hash_;
    std::vector<std::size_t> source_index_;
    std::pair<double, double> x_extent_{0.0, 1.0};
};

// The spans of `lane` that may show in [x0, x1]: binary searches on start and on the per-lane
// prefix max of end, so a long span that starts before x0 and ends inside the view is included.
// simplify: in a lane whose spans overlap, the range also holds short spans hidden under an
// earlier long one (they end before x0); callers skip those. Exact for lanes without overlap
// (timelines and flame graphs). The same cut costs elsewhere when one long span overlaps many
// short ones in a lane: merge_lane steps over the hidden ones one by one, its dense-run skip
// gives up (linear merging), and hit_span walks back to the long span on every hover: O(spans in
// the lane before x) per frame or hover. Upgrade: an interval tree per lane if that gets slow.
IndexRange visible_spans(const SpanData& data, int lane, double x0, double x1);

// Data x to pixel x for one draw, clamped to one pixel outside the plot so a span a million
// pixels wide stays finite in float.
struct SpanXScale {
    double data_min = 0.0;
    double px_per_unit = 0.0;
    X left{};
    X right{};

    SpanXScale() = default;
    explicit SpanXScale(const PlotMapping& map);
    bool usable() const;
    X to_pixel(double data_x) const;
    double to_data(X px) const;
};

// One rectangle of a lane: a single span (count == 1) or sub-pixel spans merged into a block.
struct SpanBlock {
    X left{};
    X right{};
    std::size_t first = 0;
    std::size_t count = 0;
};

// Appends the blocks of one lane's visible spans to `out` (which the caller clears and reuses
// across frames). A span at least a pixel wide is its own block; consecutive narrower spans less
// than a pixel apart merge into one, and every block is at least a pixel wide. A run of spans
// that all start and end within the pixel after the current block is absorbed in one binary
// search, so a million spans in one pixel cost a few steps, not a million. Returns how many
// spans it looked at one by one (the cost, for tests and profiling).
std::size_t merge_lane(const SpanData& data, IndexRange visible, const SpanXScale& xs, std::vector<SpanBlock>& out);

// `label` if it fits in `max_width`, else its longest prefix (cut between code points) plus an
// ellipsis that fits, or nothing when fewer than two code points would be left.
std::string fit_label(const TextMeasurer* m, std::string_view label, Width max_width, float font_size);

// FNV-1a: the same label gets the same hash, so the same color, on every run and platform.
std::uint32_t label_hash(std::string_view label);
Color span_color(const Theme& t, std::uint32_t label_hash);
// Span i's own colour, else the one its label gives it.
Color span_color(const Theme& t, const SpanData& data, std::size_t i);
// Dark text on a light fill, light text on a dark one.
Color text_color_on(Color fill);

// A duration in seconds with an SI prefix: "4 ms", "2.5 µs", "12 ns", "1.5 s".
std::string si_duration(double seconds);

// The pixel rows of a lane (placed by map.lane_order), clamped to a pixel outside the plot; a gap
// above it, 2 px on lanes at least 8 px tall, 1 px on lanes at least 4 px tall.
struct LaneRows {
    Y top{};
    Y bottom{};
    Height height() const { return Height{(bottom - top).raw()}; }
};
LaneRows lane_rows(const PlotMapping& map, int lane);
// The lanes [first, last) of 0 .. lane_count that the y range shows.
std::pair<int, int> visible_lanes(const PlotMapping& map, int lane_count);
// The rectangle a span is drawn in (at least a pixel wide): for outlining a selected span.
Rect span_rect(const PlotMapping& map, const Span& span);

// What a hit test found: the span's index in its kind's SpanData (`index`), its index in the
// caller's input (`source_index`), a copy of it, and which kind of the plot it belongs to
// (`kind`: 0 from a kind's own hit(); the plot owning several kinds sets it to the kind's slot).
// `merged` counts the spans of the drawn block the hit is in, when the hit span is under a pixel
// wide: more than one means the pointer is on a block of merged spans, and `span` is then the
// block's drawn extent (no label), `index` and `source_index` those of one of them.
struct SpanHit {
    std::size_t index = 0;
    std::size_t source_index = 0;
    std::size_t kind = 0;
    Span span;
    std::size_t merged = 1;
    bool operator==(const SpanHit&) const = default;
};

// `y` is a lane coordinate (lane L from L to L + 1, see lane_space). The span of lane floor(y) containing x, or failing that the one within `x_slop` of x; among
// overlapping spans the last-starting one (drawn on top).
std::optional<SpanHit> hit_span(const SpanData& data, double x, double y, double x_slop);

// What a hit test on a grid kind found: the cell at (`row`, `bin`) of its kind's slot (`kind`, set
// by the plot like SpanHit::kind), its `value`, and the cell's extent in data units.
struct CellHit {
    std::size_t kind = 0;
    std::size_t row = 0;
    std::size_t bin = 0;
    double value = 0.0;
    double x0 = 0.0, x1 = 0.0, y0 = 0.0, y1 = 0.0;
    double pointer_x = 0.0, pointer_y = 0.0;   // where the pointer was, in data: the tooltip's anchor
    bool operator==(const CellHit&) const = default;
};

// What a hit test on bars (plot_bars.hpp) found: the bar's index in the caller's list, its name, value
// and interval. `lane` is its row when the bars lie in rows, else -1.
struct BarHit {
    std::size_t kind = 0;
    std::size_t index = 0;
    std::string name;
    double value = 0.0;
    double start = 0.0, end = 0.0;
    int lane = -1;
    double pointer_x = 0.0, pointer_y = 0.0;   // as in CellHit
    bool operator==(const BarHit&) const = default;
};

// What a hit test on waves (plot_waves.hpp) found: the row, its value there and how long it holds. `time` is
// the time meant: that of a change next to the pointer, else the pointer's.
struct WaveHit {
    std::size_t kind = 0;
    std::size_t index = 0;
    std::string name;
    std::string value;
    double time = 0.0;
    double start = 0.0, end = 0.0;
    double pointer_x = 0.0, pointer_y = 0.0;   // as in CellHit
    bool operator==(const WaveHit&) const = default;
};

// What any graph kind's hit test returns; a plot routes each alternative to its own field.
using KindHit = std::variant<SpanHit, CellHit, BarHit, WaveHit>;

// Buffers a kind reuses from frame to frame, one per kind in a plot (the span kinds' `Cache`).
struct KindDrawCache {
    std::vector<SpanBlock> blocks;
    std::size_t lanes_visited = 0;   // in the last draw
};

struct SpanStyle {
    bool labels = true;
    float font_size = tick_font_size;
    // Formats a span's duration (end - start) for describe(); empty: si_duration.
    std::function<std::string(double)> duration_format{};
};

// The span graph kind.
struct SpanKind {
    SpanData data;
    SpanStyle style;

    // nullopt when there are no spans: an empty kind has no range to fit.
    std::optional<BothAxisFit> fit() const;
    using Cache = KindDrawCache;
    void draw(DrawList& dl, const PlotMapping& map, const Theme& t, Cache& cache) const;
    std::optional<SpanHit> hit(const PlotMapping& map, Point p) const;
    // "label — duration", or "N spans" on a merged block; empty for a hit that is not a span's.
    // The duration is formatted by style.duration_format, else si_duration.
    std::string describe(const KindHit& h) const;
};

// The buffers a kind reuses between frames: its `Cache` (default-constructible, copyable), or
// nothing (std::monostate) for a kind that names none and draws with `draw(dl, map, t)`.
template <typename K>
struct kind_cache { using type = std::monostate; };
template <typename K>
    requires requires { typename K::Cache; }
struct kind_cache<K> { using type = typename K::Cache; };
template <typename K>
using kind_cache_t = typename kind_cache<K>::type;

template <typename K>
concept DrawsWithCache = requires(const K& k, DrawList& dl, const PlotMapping& map, const Theme& t,
                                  kind_cache_t<K>& cache) { k.draw(dl, map, t, cache); };
template <typename K>
concept DrawsStateless = requires(const K& k, DrawList& dl, const PlotMapping& map, const Theme& t) {
    k.draw(dl, map, t);
};

// A kind: its fit, draw, hit (whichever alternative of KindHit it produces) and describe. Optional
// members, each with a default: `static constexpr bool lanes` (false: y is data, not lanes; default
// true), `revision()` (bumped when its data changes, so the plot refits; default 0),
// `describe(h, x_axis_format)` or `describe(h, x_axis_format, y_axis_format)` (how the plot's axes write
// a number, for kinds that print an x or a y),
// `right_margin(measurer)` and `draw_margin(dl, map, t, cache)` (something beside the plot, a
// colour bar; default none).
template <typename K>
concept GraphKindModel = std::copyable<kind_cache_t<K>> && std::default_initializable<kind_cache_t<K>>
    && (DrawsWithCache<K> || DrawsStateless<K>)
    && requires(const K& k, const PlotMapping& map, Point p, const KindHit& h) {
    { k.fit() } -> std::same_as<std::optional<BothAxisFit>>;
    { k.hit(map, p) } -> std::convertible_to<std::optional<KindHit>>;
    { k.describe(h) } -> std::convertible_to<std::string>;
};

// A kind's draw cache, type-erased: made by GraphKind::make_cache, one per kind in a plot.
using KindCache = std::any;

// Formats an x value the way the plot's x axis does; empty: plain numbers.
using AxisFormat = std::function<std::string(double)>;

// A graph kind behind one interface, as plot::Series is for line series: its data range (fit,
// exact, unpadded), drawing into a plot's mapping (local coordinates, inside the plot's clip),
// hit testing a pixel and describing a hit for a tooltip. Copies share the kind.
class GraphKind {
  public:
    template <GraphKindModel K>
    explicit GraphKind(K kind)
        : model_(std::make_shared<const Model<K>>(std::move(kind)))
    {}

    std::optional<BothAxisFit> fit() const { return model_->fit(); }
    KindCache make_cache() const { return model_->make_cache(); }
    // `cache` comes from this kind's make_cache; an empty or foreign one is replaced by a new one.
    void draw(DrawList& dl, const PlotMapping& map, const Theme& t, KindCache& cache) const
    {
        model_->draw(dl, map, t, cache);
    }
    std::optional<KindHit> hit(const PlotMapping& map, Point p) const { return model_->hit(map, p); }
    std::string describe(const KindHit& h, const AxisFormat& x_axis_format = {}, const AxisFormat& y_axis_format = {}) const
    {
        return model_->describe(h, x_axis_format, y_axis_format);
    }
    // Whether its y is lanes (spans) or data (grids).
    bool lanes() const { return model_->lanes(); }
    std::uint64_t revision() const { return model_->revision(); }
    // Room it needs right of the plot (a colour bar); 0: none.
    Width right_margin(const TextMeasurer* m) const { return model_->right_margin(m); }
    // Draws in that room; `map` is the plot's (canvas coordinates), outside its clip.
    void draw_margin(DrawList& dl, const PlotMapping& map, const Theme& t, const KindCache& cache) const
    {
        model_->draw_margin(dl, map, t, cache);
    }

  private:
    struct Concept {
        virtual ~Concept() = default;
        virtual std::optional<BothAxisFit> fit() const = 0;
        virtual KindCache make_cache() const = 0;
        virtual void draw(DrawList&, const PlotMapping&, const Theme&, KindCache&) const = 0;
        virtual std::optional<KindHit> hit(const PlotMapping&, Point) const = 0;
        virtual std::string describe(const KindHit&, const AxisFormat&, const AxisFormat&) const = 0;
        virtual bool lanes() const = 0;
        virtual std::uint64_t revision() const = 0;
        virtual Width right_margin(const TextMeasurer*) const = 0;
        virtual void draw_margin(DrawList&, const PlotMapping&, const Theme&, const KindCache&) const = 0;
    };

    template <typename K>
    struct Model final : Concept {
        using Cache = kind_cache_t<K>;
        K kind;
        explicit Model(K k) : kind(std::move(k)) {}
        std::optional<BothAxisFit> fit() const override { return kind.fit(); }
        KindCache make_cache() const override { return Cache{}; }
        void draw(DrawList& dl, const PlotMapping& map, const Theme& t, KindCache& cache) const override
        {
            if constexpr (DrawsWithCache<K>) {
                auto* own = std::any_cast<Cache>(&cache);
                kind.draw(dl, map, t, own ? *own : cache.emplace<Cache>());
            } else {
                kind.draw(dl, map, t);
            }
        }
        std::optional<KindHit> hit(const PlotMapping& map, Point p) const override { return kind.hit(map, p); }
        std::string describe(const KindHit& h, const AxisFormat& x_axis_format, const AxisFormat& y_axis_format) const override
        {
            if constexpr (requires { kind.describe(h, x_axis_format, y_axis_format); })
                return kind.describe(h, x_axis_format, y_axis_format);
            else if constexpr (requires { kind.describe(h, x_axis_format); }) return kind.describe(h, x_axis_format);
            else return kind.describe(h);
        }
        bool lanes() const override
        {
            if constexpr (requires { K::lanes; }) return K::lanes;
            else return true;
        }
        std::uint64_t revision() const override
        {
            if constexpr (requires { kind.revision(); }) return kind.revision();
            else return 0;
        }
        Width right_margin(const TextMeasurer* m) const override
        {
            if constexpr (requires { kind.right_margin(m); }) return kind.right_margin(m);
            else return Width{0.f};
        }
        void draw_margin(DrawList& dl, const PlotMapping& map, const Theme& t, const KindCache& cache) const override
        {
            if constexpr (requires(const Cache& c) { kind.draw_margin(dl, map, t, c); })
                if (const auto* own = std::any_cast<Cache>(&cache)) kind.draw_margin(dl, map, t, *own);
        }
    };

    std::shared_ptr<const Concept> model_;
};

// The union of the lane kinds' data ranges, y turned into data y for `order`, at least `min_lanes`
// lanes tall (named lanes of a timeline's empty tracks). Kinds without data are left out; nullopt
// when none has any and `min_lanes` is 0.
std::optional<BothAxisFit> fit_lane_kinds(std::span<const GraphKind> kinds, LaneOrder order, std::size_t min_lanes = 0);
// That union with the data kinds' ranges (grids: y is data, taken as it is).
std::optional<BothAxisFit> fit_kinds(std::span<const GraphKind> kinds, LaneOrder order, std::size_t min_lanes = 0);
// Changes whenever a kind's data does (a live grid's new rows): part of the plot's fit key.
std::uint64_t kinds_revision(std::span<const GraphKind> kinds);
// The smallest ranges holding both.
BothAxisFit fit_union(const BothAxisFit& a, const BothAxisFit& b);

} // namespace prism::plot
