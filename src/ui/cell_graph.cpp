#include <prism/ui/cell_graph.hpp>

#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <cmath>

namespace prism::ui {
namespace {

using core::Point;
using core::Rect;
using core::Size;
using core::X;
using core::Y;

constexpr float lane_width = 14.f;
constexpr int lanes_shown = 12;   // simplify: lanes further right are cut; a table's cell scrolls no sideways
constexpr float dot_radius = 4.f, line_width = 1.75f;
constexpr float label_size = 12.f, label_pad = 6.f, label_gap = 4.f, label_longest = 160.f;

int lanes_of(const CellGraph& g) {
    int last = g.dot;
    for (const auto& line : g.lines) last = std::max({last, line.from, line.to});
    return std::min(last + 1, lanes_shown);
}

Color lane_color(const Theme& t, int color, std::optional<Tone> tone = std::nullopt) {
    if (tone) return tone_color(*tone, t);
    const auto slots = static_cast<int>(t.node_wires.size());
    return t.node_wires[static_cast<std::size_t>(((color % slots) + slots) % slots)];
}

// The halo of a pulsing dot: from the dot's edge outwards, fading as it grows.
void draw_pulse(render::DrawList& dl, Point at, Color c, double seconds) {
    constexpr float reach = 6.f, strongest = 120.f;   // px past the dot; of 255
    const float f = static_cast<float>(std::fmod(seconds, pulse_period) / pulse_period);
    dl.circle(at, dot_radius + reach * f, Color::rgba(c.r, c.g, c.b, static_cast<std::uint8_t>(strongest * (1.f - f))));
}

float lane_x(X left, int lane) { return left.raw() + (static_cast<float>(lane) + 0.5f) * lane_width; }

// Upright at both ends, so that the pieces of a lane meet smoothly from row to row.
std::vector<Point> bend(Point a, Point b) {
    constexpr int steps = 8;
    std::vector<Point> out;
    for (int i = 0; i <= steps; ++i) {
        const float f = static_cast<float>(i) / steps, s = f * f * (3.f - 2.f * f);
        out.push_back({X{a.x.raw() + (b.x.raw() - a.x.raw()) * s}, Y{a.y.raw() + (b.y.raw() - a.y.raw()) * f}});
    }
    return out;
}

void draw_line(render::DrawList& dl, const LaneLine& line, X left, float height, const Theme& t) {
    const float middle = height / 2.f;
    const Point a{X{lane_x(left, line.from)}, Y{line.span == LaneSpan::below ? middle : 0.f}};
    const Point b{X{lane_x(left, line.to)}, Y{line.span == LaneSpan::above ? middle : height}};
    const Color c = lane_color(t, line.color, line.tone);
    if (line.from == line.to) return dl.line(a, b, c, line_width);
    dl.polyline(bend(a, b), c, line_width);
}

std::string label_text(const CellLabel& label, const Theme& t) {
    return fit_text(t.measurer, label.text, label_longest, label_size);
}

float label_width(const CellLabel& label, const Theme& t) {
    return text_width(t.measurer, label_text(label, t), label_size) + 2.f * label_pad;
}

void draw_label(render::DrawList& dl, const CellLabel& label, float x, float width, float height, const Theme& t) {
    const float tall = std::min(line_height(t.measurer, label_size) + 2.f, height - 4.f), y = (height - tall) / 2.f;
    const Color c = lane_color(t, label.color, label.tone);
    const Rect pill{Point{X{x}, Y{y}}, Size{core::Width{width}, core::Height{tall}}};
    dl.rounded_rect(pill, Color::rgba(c.r, c.g, c.b, 56), tall / 2.f);
    dl.rounded_rect(pill, Color::rgba(c.r, c.g, c.b, 160), tall / 2.f, 1.f);
    dl.text(label_text(label, t), Point{X{x + label_pad}, Y{y + 1.f}}, label_size, t.text);
}

} // namespace

float cell_graph_width(const CellGraph& graph, const Theme& theme) {
    float width = static_cast<float>(lanes_of(graph)) * lane_width;
    for (const auto& label : graph.labels) width += label_width(label, theme) + label_gap;
    return width > 0.f ? width + label_gap : 0.f;
}

void draw_cell_graph(render::DrawList& dl, const CellGraph& graph, X left, core::Height row_height, const Theme& theme,
                     double seconds, float label_indent) {
    const float height = row_height.raw(), lanes = static_cast<float>(lanes_of(graph)) * lane_width;
    if (lanes > 0.f) {
        dl.clip_push(Point{X{0.f}, Y{0.f}}, Size{core::Width{left.raw() + lanes}, row_height});
        for (const auto& line : graph.lines) draw_line(dl, line, left, height, theme);
        if (graph.dot >= 0) {
            const Point at{X{lane_x(left, graph.dot)}, Y{height / 2.f}};
            const Color c = lane_color(theme, graph.color, graph.tone);
            if (graph.pulse) draw_pulse(dl, at, c, seconds);
            dl.circle(at, dot_radius, c);
            if (graph.hollow) dl.circle(at, dot_radius - line_width, theme.table_row_even);
        }
        dl.clip_pop();
    }
    float x = left.raw() + lanes + (lanes > 0.f ? label_gap : 0.f) + label_indent;
    for (const auto& label : graph.labels) {
        const float width = label_width(label, theme);
        draw_label(dl, label, x, width, height, theme);
        x += width + label_gap;
    }
}

} // namespace prism::ui
