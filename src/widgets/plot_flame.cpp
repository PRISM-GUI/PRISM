#include <prism/widgets/plot_flame.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <charconv>
#include <cmath>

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
};

// Depth first, siblings by name; each node is placed once its parent has an x.
FlameData place(std::span<const Stacks::Node> nodes, const std::vector<double>& total)
{
    std::vector<Span> spans;
    std::vector<FrameStat> frames;
    std::vector<Pending> stack{{0, 0.0, -1}};
    while (!stack.empty()) {
        const auto [id, start, depth] = stack.back();
        stack.pop_back();
        if (id != 0) {
            spans.push_back({start, start + total[id], depth, nodes[id].name});
            frames.push_back({total[id], nodes[id].self});
        }
        double at = start;
        const std::size_t mark = stack.size();
        for (const auto& [name, child] : nodes[id].children) {
            stack.push_back({child, at, depth + 1});
            at += total[child];
        }
        std::reverse(stack.begin() + static_cast<std::ptrdiff_t>(mark), stack.end());
    }
    return FlameData{SpanData{std::move(spans)}, std::move(frames), total[0], Orientation::Icicle};
}

constexpr std::size_t no_parent = static_cast<std::size_t>(-1);

// The innermost span one lane up that holds span i, in the same track.
std::size_t parent_of(const timeline::TimelineData& data, std::size_t i)
{
    const Span& s = data.spans.span(i);
    if (s.lane == 0) return no_parent;
    const auto up = data.spans.lane_range(s.lane - 1);
    std::size_t lo = up.first, hi = up.last;
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        (data.spans.span(mid).start <= s.start ? lo = mid + 1 : hi = mid);
    }
    if (lo == up.first) return no_parent;
    const std::size_t p = lo - 1;
    const bool holds = data.spans.span(p).end >= s.end;
    const bool same_track = data.origin(data.spans.source_index(p)).track == data.origin(data.spans.source_index(i)).track;
    return holds && same_track ? p : no_parent;
}

// Each lane's track name: the nearest label at or above it.
std::vector<std::string_view> track_names_by_lane(std::span<const std::string> lane_labels)
{
    std::vector<std::string_view> out;
    for (const std::string& l : lane_labels) out.push_back(!l.empty() || out.empty() ? std::string_view{l} : out.back());
    return out;
}

std::vector<std::string_view> path_of(const timeline::TimelineData& data, std::span<const std::size_t> parent,
                                      std::span<const std::string_view> track_names, std::size_t i)
{
    std::vector<std::string_view> path;
    for (std::size_t at = i; at != no_parent; at = parent[at]) path.push_back(data.spans.span(at).label);
    const int lane = data.spans.span(i).lane;
    path.push_back(static_cast<std::size_t>(lane) < track_names.size() ? track_names[lane] : std::string_view{});
    std::reverse(path.begin(), path.end());
    return path;
}

}   // namespace

Stacks from_timeline(const timeline::TimelineData& data)
{
    const std::size_t n = data.spans.size();
    std::vector<std::size_t> parent(n);
    std::vector<double> self(n);
    for (std::size_t i = 0; i < n; ++i) {
        parent[i] = parent_of(data, i);
        self[i] += data.spans.span(i).end - data.spans.span(i).start;
    }
    for (std::size_t i = 0; i < n; ++i)
        if (parent[i] != no_parent) self[parent[i]] -= data.spans.span(i).end - data.spans.span(i).start;
    const auto track_names = track_names_by_lane(data.lane_labels);
    Stacks stacks;
    for (std::size_t i = 0; i < n; ++i) stacks.add(path_of(data, parent, track_names, i), std::max(self[i], 0.0));
    return stacks;
}

void Stacks::add(std::span<const std::string_view> frames, double weight)
{
    if (!std::isfinite(weight) || weight <= 0.0) return;
    std::size_t at = 0;
    for (std::string_view name : frames) {
        if (name.empty()) continue;
        auto& kids = nodes_[at].children;
        auto it = kids.find(name);
        if (it == kids.end()) {
            it = kids.emplace(std::string{name}, nodes_.size()).first;
            nodes_.push_back(Node{std::string{name}, at, 0.0, {}});
        }
        at = it->second;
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

FlameData layout(const Stacks& stacks, Orientation orientation)
{
    const auto nodes = stacks.nodes();
    FlameData data = place(nodes, totals_of(nodes));
    data.orientation = orientation;
    return data;
}

std::string FlameKind::describe(const SpanHit& h) const
{
    if (h.merged > 1 || h.source_index >= frames.size()) return spans.describe(h);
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
