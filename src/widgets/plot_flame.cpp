#include <prism/widgets/plot_flame.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace prism::plot::flame {

namespace {

constexpr std::string_view blanks = " \t\r\n";

std::string_view trimmed(std::string_view s)
{
    const auto first = s.find_first_not_of(blanks);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(blanks) - first + 1);
}

std::vector<std::string_view> split_frames(std::string_view path)
{
    std::vector<std::string_view> out;
    while (!path.empty()) {
        const auto cut = path.find(';');
        out.push_back(path.substr(0, cut));
        path = cut == std::string_view::npos ? std::string_view{} : path.substr(cut + 1);
    }
    return out;
}

std::optional<double> parse_number(std::string_view text)
{
    double v = 0.0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return v;
}

void add_folded_line(Stacks& stacks, std::string_view line)
{
    line = trimmed(line);
    const auto gap = line.find_last_of(blanks);
    if (gap == std::string_view::npos) return;
    const auto weight = parse_number(line.substr(gap + 1));
    if (!weight) return;
    stacks.add(split_frames(trimmed(line.substr(0, gap))), *weight);
}

std::string plain_weight(double w) { return fmt::format("{:.6g}", w); }

// Each node's total, children before parents (a child's index is above its parent's).
std::vector<double> totals_of(std::span<const Stacks::Node> nodes)
{
    std::vector<double> total(nodes.size());
    for (std::size_t i = nodes.size(); i-- > 1;) {
        total[i] += nodes[i].self;
        total[nodes[i].parent] += total[i];
    }
    return total;
}

struct Pending {
    std::size_t node;
    double start;
    int depth;
    std::size_t parent;   // the index of the frame that holds it
};

// Depth first, siblings by name; each node is placed once its parent has an x.
FlameData place(std::span<const Stacks::Node> nodes, const std::vector<double>& total)
{
    std::vector<Span> spans;
    std::vector<FrameStat> frames;
    std::vector<Pending> stack{{0, 0.0, -1, no_frame}};
    while (!stack.empty()) {
        const auto [id, start, depth, parent] = stack.back();
        stack.pop_back();
        if (id != 0) {
            spans.push_back({start, start + total[id], depth, nodes[id].name});
            frames.push_back({total[id], nodes[id].self, nodes[id].name, parent});
        }
        const std::size_t frame = id != 0 ? frames.size() - 1 : no_frame;
        double at = start;
        const std::size_t mark = stack.size();
        for (const auto& [name, child] : nodes[id].children) {
            stack.push_back({child, at, depth + 1, frame});
            at += total[child];
        }
        std::reverse(stack.begin() + static_cast<std::ptrdiff_t>(mark), stack.end());
    }
    return FlameData{SpanData{std::move(spans)}, std::move(frames), total[0]};
}

constexpr std::size_t no_parent = static_cast<std::size_t>(-1);

// The lowest lane each track's spans sit on: where its name is.
std::vector<int> first_lane_by_track(const timeline::TimelineData& data)
{
    std::vector<int> first;
    for (std::size_t i = 0; i < data.spans.size(); ++i) {
        const std::size_t track = data.origins[data.spans.source_index(i)].track;
        if (track >= first.size()) first.resize(track + 1, std::numeric_limits<int>::max());
        first[track] = std::min(first[track], data.spans.span(i).lane);
    }
    return first;
}

std::size_t track_of(const timeline::TimelineData& data, std::size_t i)
{
    return data.origins[data.spans.source_index(i)].track;
}

// The last span of `lane` starting at or before `s` that holds it, in the same track.
std::size_t holder_in_lane(const timeline::TimelineData& data, int lane, std::size_t i)
{
    const Span& s = data.spans.span(i);
    const auto row = data.spans.lane_range(lane);
    std::size_t lo = row.first, hi = row.last;
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        (data.spans.span(mid).start <= s.start ? lo = mid + 1 : hi = mid);
    }
    if (lo == row.first) return no_parent;
    const std::size_t p = lo - 1;
    const bool holds = data.spans.span(p).end >= s.end;
    return holds && track_of(data, p) == track_of(data, i) ? p : no_parent;
}

// The innermost span above span i that holds it, in the same track: a partial overlap can push
// a span more than one lane below its parent, so this walks up the lanes.
std::size_t parent_of(const timeline::TimelineData& data, std::span<const int> first_lane, std::size_t i)
{
    const int stop = first_lane[track_of(data, i)];
    for (int lane = data.spans.span(i).lane - 1; lane >= stop; --lane)
        if (const std::size_t p = holder_in_lane(data, lane, i); p != no_parent) return p;
    return no_parent;
}

std::vector<std::string_view> path_of(const timeline::TimelineData& data, std::span<const std::size_t> parent,
                                      std::string_view track_name, std::size_t i)
{
    std::vector<std::string_view> path{track_name};
    for (std::size_t at = i; at != no_parent; at = parent[at]) path.push_back(data.spans.span(at).label);
    std::reverse(path.begin() + 1, path.end());
    return path;
}

std::string_view track_name(const timeline::TimelineData& data, std::span<const int> first_lane, std::size_t i)
{
    const auto lane = static_cast<std::size_t>(first_lane[track_of(data, i)]);
    return lane < data.lane_labels.size() ? std::string_view{data.lane_labels[lane]} : std::string_view{};
}

}   // namespace

Stacks from_timeline(const timeline::TimelineData& data)
{
    const std::size_t n = data.spans.size();
    const auto first_lane = first_lane_by_track(data);
    std::vector<std::size_t> parent(n);
    std::vector<double> self(n);
    for (std::size_t i = 0; i < n; ++i) {
        parent[i] = parent_of(data, first_lane, i);
        self[i] += data.spans.span(i).end - data.spans.span(i).start;
    }
    for (std::size_t i = 0; i < n; ++i)
        if (parent[i] != no_parent) self[parent[i]] -= data.spans.span(i).end - data.spans.span(i).start;
    Stacks stacks;
    for (std::size_t i = 0; i < n; ++i)
        stacks.add(path_of(data, parent, track_name(data, first_lane, i), i), std::max(self[i], 0.0));
    return stacks;
}

void Stacks::add(std::span<const std::string_view> frames, double weight)
{
    if (!std::isfinite(weight) || weight <= 0.0) return;
    std::size_t at = 0;
    for (std::string_view name : frames) {
        if (name.empty()) continue;
        auto& kids = nodes_[at].children;
        const auto it = kids.find(name);
        const std::size_t child = it != kids.end() ? it->second : nodes_.size();
        // The push may move every node: nothing that points into nodes_ is read after it.
        if (it == kids.end()) {
            kids.emplace(std::string{name}, child);
            nodes_.push_back(Node{std::string{name}, at, 0.0, {}});
        }
        at = child;
    }
    if (at != 0) nodes_[at].self += weight;
}

Stacks parse_folded(std::string_view text)
{
    Stacks stacks;
    while (!text.empty()) {
        const auto eol = text.find('\n');
        add_folded_line(stacks, text.substr(0, eol));
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
    }
    return stacks;
}

FlameData layout(const Stacks& stacks)
{
    const auto nodes = stacks.nodes();
    FlameData data = place(nodes, totals_of(nodes));
    return data;
}

std::vector<std::string> path_to(std::span<const FrameStat> frames, std::size_t i)
{
    std::vector<std::string> path;
    for (; i < frames.size() && path.size() < frames.size(); i = frames[i].parent) path.push_back(frames[i].name);
    std::ranges::reverse(path);
    return path;
}

std::string FlameKind::describe(const KindHit& hit) const
{
    const auto* span_hit = std::get_if<SpanHit>(&hit);
    if (!span_hit) return {};
    const SpanHit& h = *span_hit;
    if (h.merged > 1 || h.source_index >= frames.size()) return spans.describe(hit);
    const auto& f = frames[h.source_index];
    const auto weight = [&](double w) { return spans.style.duration_format ? spans.style.duration_format(w) : plain_weight(w); };
    const double percent = total > 0.0 ? 100.0 * f.total / total : 0.0;
    return fmt::format("{} — {} ({:.1f}%), self {}", h.span.label, weight(f.total), percent, weight(f.self));
}

FlameKind make_kind(FlameData data, SpanStyle style)
{
    return FlameKind{SpanKind{std::move(data.spans), std::move(style)}, std::move(data.frames), data.total};
}

}   // namespace prism::plot::flame
