#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>
#include <prism/ui/node_shape.hpp>
#include <prism/ui/text_metrics.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A container's look around its content: a toolbar, a status bar, a titled group
// (vb.toolbar, vb.status_bar, vb.group). The look is a name, not colours: the colours come
// from the theme in use when it is drawn, so a theme switch repaints it.
namespace prism::ui {

// Card: a raised surface on its own background (a floating panel over a dock).
// NodeCard and NodeHeader: a node board's card and the band on top of it (src/app/node_board.cpp);
// the header's colour comes from the family's name through the theme, so the look stays a name.
// Part: one of the parts of a page (ViewBuilder::part): outlined, its note in a margin on the left, a bar there while it is chosen.
// Page: a tab page's content, kept the theme's page margin from the page's edges; it draws nothing.
enum class FrameLook { Toolbar, StatusBar, Group, Card, NodeCard, NodeHeader, Page, Part };

struct Framing {
    FrameLook look = FrameLook::Group;
    std::string title{};   // a group's, drawn above its content; a part's note
    std::string family{};  // a node header's family name, for its colour
    NodeShape shape = NodeShape::card;   // a node card's, and its header's
    bool title_only = false;   // a node header with nothing under it: its lower corners are the card's too
    bool noted = false;    // a part with a margin for its note, though it has none now
    bool chosen = false;   // a part's
    bool operator==(const Framing&) const = default;
};

// Space between the container's edge and its content, per side.
struct Insets {
    float left = 0, top = 0, right = 0, bottom = 0;
};

// The corner radius a node board's card is drawn with; its border and its ring follow it.
inline constexpr float node_card_radius = 10.f;

inline constexpr float node_point = 20.f;   // how far a decision's sides point outwards
inline constexpr float node_rim = 8.f;      // half the height of a store's rim

// The dot in a family's colour: before a card's title, and before a palette row's.
inline constexpr float node_family_dot_radius = 4.f;

namespace frame_detail {
constexpr float title_h = 22.f;
constexpr float title_size = 13.f;
constexpr float node_header_mix = 0.2f;    // the family's weight over the surface, in the header
constexpr float node_label_mix = 0.6f;     // and in the family name
constexpr float node_header_left = 20.f;   // room for the family's dot, before the title
constexpr float node_header_bare = 6.f;    // without the dot
constexpr float node_dot_x = 12.f;
constexpr float node_label_size = 10.f;
constexpr float node_label_pad = 10.f;     // from the header's right edge to the name
constexpr float node_label_gap = 8.f;      // between the title and the name
constexpr float part_bar = 4.f;            // of the chosen part, on its left edge
constexpr float part_margin = 56.f;        // of a part with a note, which is drawn in it
constexpr float part_note_y = 13.f;        // level with the first line of a text in the part
}

// The header's family name, upper-cased as it is drawn.
// simplify: ASCII only (std::toupper in the C locale leaves other letters as they are); a
// Unicode case mapping is the upgrade, once family names are not words of the app's own choosing.
inline std::string node_badge_name(const Framing& f) {
    std::string name{f.family};
    for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return name;
}

// How much room the header's family name takes: the name itself plus the gap from the title.
inline float node_badge_width(const Framing& f, const TextMeasurer* measurer) {
    if (f.family.empty()) return 0.f;
    return text_width(measurer, node_badge_name(f), frame_detail::node_label_size)
         + frame_detail::node_label_gap;
}

inline Insets frame_insets(const Framing& f, const Theme* t = nullptr) {
    switch (f.look) {
    case FrameLook::Page: {
        const float m = t ? t->page_margin : 0.f;
        return {m, m, m, m};
    }
    case FrameLook::Toolbar: return {4, 4, 4, 4};
    case FrameLook::StatusBar: return {8, 2, 8, 2};
    case FrameLook::Group: return {9, f.title.empty() ? 9.f : frame_detail::title_h + 6.f, 9, 9};
    case FrameLook::Card: return {1, 1, 1, 1};
    case FrameLook::Part: return {f.noted ? frame_detail::part_margin : frame_detail::part_bar + 4.f, 4, 4, 4};
    case FrameLook::NodeCard:
        switch (f.shape) {
        case NodeShape::card: break;
        case NodeShape::decision: return {node_point, 4, node_point, 4};
        case NodeShape::store: return {4, 2.f * node_rim, 4, node_rim / 2.f};
        case NodeShape::terminal: return {12, 2, 12, 2};
        }
        return {1, 1, 1, 1};
    case FrameLook::NodeHeader: {
        const bool dot = f.shape == NodeShape::card || !f.family.empty();
        return {dot ? frame_detail::node_header_left : frame_detail::node_header_bare, 0, frame_detail::node_label_pad, 0};
    }
    }
    return {};
}

// Room a look needs beyond its insets: a node header draws its family's name over the card's right
// end, so the name widens the card without narrowing the content -- the grip takes a press there.
inline float frame_reserved_width(const Framing& f, const Theme* t = nullptr) {
    if (f.look != FrameLook::NodeHeader) return 0.f;
    return node_badge_width(f, t ? t->measurer : nullptr);
}

// The corners a card of this shape is rounded with, on a board drawn at `scale`; a decision has none.
inline float node_shape_radius(NodeShape shape, Size size, float scale = 1.f) {
    switch (shape) {
    case NodeShape::decision: return 0.f;
    case NodeShape::store: return node_rim * 1.75f * scale;
    case NodeShape::terminal: return std::min(size.h.raw() / 2.f, 22.f * scale);
    case NodeShape::card: break;
    }
    return node_card_radius * scale;
}

// A decision's corners, from its left one, clockwise.
inline std::array<Point, 6> decision_corners(Rect r, float scale = 1.f) {
    const float x0 = r.origin.x.raw(), y0 = r.origin.y.raw();
    const float x1 = x0 + r.extent.w.raw(), y1 = y0 + r.extent.h.raw(), y = (y0 + y1) / 2.f;
    const float in = std::min(node_point * scale, r.extent.w.raw() / 3.f);
    return {Point{X{x0}, Y{y}}, Point{X{x0 + in}, Y{y0}}, Point{X{x1 - in}, Y{y0}},
            Point{X{x1}, Y{y}}, Point{X{x1 - in}, Y{y1}}, Point{X{x0 + in}, Y{y1}}};
}

// `r` filled as the shape. A decision is a rectangle and two triangles, which every renderer fills alike.
inline void fill_node_shape(render::DrawList& dl, NodeShape shape, Rect r, Color c, float scale = 1.f) {
    if (shape != NodeShape::decision) return dl.rounded_rect(r, c, node_shape_radius(shape, r.extent, scale));
    const auto k = decision_corners(r, scale);
    dl.filled_rect(Rect{k[1], Size{Width{k[2].x.raw() - k[1].x.raw()}, r.extent.h}}, c);
    dl.filled_polygon({k[0], k[1], k[5]}, c);
    dl.filled_polygon({k[2], k[3], k[4]}, c);
}

// The line round it, and a store's rim.
inline void outline_node_shape(render::DrawList& dl, NodeShape shape, Rect r, Color c, float thickness, float scale = 1.f) {
    if (shape == NodeShape::decision) {
        const auto k = decision_corners(r, scale);
        return dl.polyline({k[0], k[1], k[2], k[3], k[4], k[5], k[0]}, c, thickness);
    }
    dl.rounded_rect(r, c, node_shape_radius(shape, r.extent, scale), thickness);
    if (shape != NodeShape::store) return;
    std::vector<Point> rim;
    for (int i = 0; i <= 16; ++i) {
        const float a = std::numbers::pi_v<float> * static_cast<float>(i) / 16.f;
        rim.push_back(Point{X{r.origin.x.raw() + r.extent.w.raw() * (1.f - std::cos(a)) / 2.f},
                            Y{r.origin.y.raw() + node_rim * scale * (1.f + std::sin(a) * 0.75f)}});
    }
    dl.polyline(std::move(rim), c, thickness);
}

namespace frame_detail {
inline void draw_part(render::DrawList& dl, const Framing& f, Size size, const Theme& t) {
    const float w = size.w.raw(), h = size.h.raw(), radius = std::min(t.corner_radius, 6.f);
    const Rect border{Point{X{0.5f}, Y{0.5f}}, Size{Width{w - 1.f}, Height{h - 1.f}}};
    const Color line = f.chosen ? mix(t.popup_border, t.accent, 0.6f) : t.popup_border;
    if (radius > 0.f) dl.rounded_rect(border, line, radius, 1.f);
    else dl.rect_outline(border, line, 1.f);
    if (f.chosen) {
        const Rect bar{Point{X{0}, Y{0}}, Size{Width{part_bar}, size.h}};
        if (radius > 0.f) dl.rounded_rect(bar, t.accent, part_bar / 2.f);
        else dl.filled_rect(bar, t.accent);
    }
    if (f.title.empty()) return;
    const float width = text_width(t.measurer, f.title, title_size);
    dl.text(f.title, Point{X{std::max(part_bar + 2.f, part_margin - 8.f - width)}, Y{part_note_y}}, title_size, f.chosen ? t.text : t.text_muted);
}

// A chrome bar filled across the frame, lined on the dock's side: a toolbar or a status bar.
inline void draw_bar(render::DrawList& dl, Size size, const Theme& t, float line_y) {
    dl.filled_rect(Rect{Point{X{0}, Y{0}}, size}, t.chrome_bg);
    dl.line(Point{X{0}, Y{line_y}}, Point{X{size.w.raw()}, Y{line_y}}, t.chrome_border, 1.f);
}

// A titled group: the title above, the outline under it.
inline void draw_group(render::DrawList& dl, const Framing& f, Size size, const Theme& t) {
    const float w = size.w.raw(), h = size.h.raw();
    float top = f.title.empty() ? 0.f : title_h;
    if (!f.title.empty()) dl.text(f.title, Point{X{2}, Y{3}}, title_size, t.text_muted);
    const Rect border{Point{X{0.5f}, Y{top + 0.5f}}, Size{Width{w - 1}, Height{h - top - 1}}};
    // A rounded theme rounds the frame; the classic look (radius 0) keeps its square outline.
    if (t.corner_radius > 0.f) dl.rounded_rect(border, t.popup_border, t.corner_radius, 1.f);
    else dl.rect_outline(border, t.popup_border, 1.f);
}

// A popup's card: a shadow, then the body, then the outline.
inline void draw_card(render::DrawList& dl, Size size, const Theme& t) {
    const float w = size.w.raw(), h = size.h.raw();
    dl.filled_rect(Rect{Point{X{2}, Y{3}}, size}, Color::rgba(0, 0, 0, 40));   // a soft shadow
    const Rect body{Point{X{0}, Y{0}}, size};
    const Rect border{Point{X{0.5f}, Y{0.5f}}, Size{Width{w - 1}, Height{h - 1}}};
    if (t.corner_radius > 0.f) {
        dl.rounded_rect(body, t.popup_bg, t.corner_radius);
        dl.rounded_rect(border, t.popup_border, t.corner_radius, 1.f);
    } else {
        dl.filled_rect(body, t.popup_bg);
        dl.rect_outline(border, t.popup_border, 1.f);
    }
}

// A node's body: its shape filled, then outlined.
inline void draw_node_card(render::DrawList& dl, const Framing& f, Size size, const Theme& t) {
    const float w = size.w.raw(), h = size.h.raw();
    fill_node_shape(dl, f.shape, Rect{Point{X{0}, Y{0}}, size}, t.node_surface);
    outline_node_shape(dl, f.shape, Rect{Point{X{0.5f}, Y{0.5f}}, Size{Width{w - 1}, Height{h - 1}}}, t.node_border, 1.f);
}

// A node's header: its family's band and dot, then its label.
inline void draw_node_header(render::DrawList& dl, const Framing& f, Size size, const Theme& t) {
    const float w = size.w.raw(), h = size.h.raw();
    const Color family = node_family_color(t, f.family);
    const Color band = mix(t.node_surface, family, node_header_mix);
    if (f.shape == NodeShape::card) {   // the others are one surface: a band would cut their shape
        dl.rounded_rect(Rect{Point{X{0}, Y{0}}, size}, band, node_card_radius);
        // Only the header's top corners are the card's: square the lower two.
        if (!f.title_only) dl.filled_rect(Rect{Point{X{0}, Y{h / 2.f}}, Size{Width{w}, Height{h / 2.f}}}, band);
    }
    if (f.shape == NodeShape::card || !f.family.empty()) dl.circle(Point{X{node_dot_x}, Y{h / 2.f}}, node_family_dot_radius, family);
    if (!f.family.empty()) {
        const std::string name = node_badge_name(f);
        const float width = text_width(t.measurer, name, node_label_size);
        const float x = w - node_label_pad - width;
        const float y = (h - node_label_size) / 2.f;
        dl.text(name, Point{X{x}, Y{y}}, node_label_size, mix(t.text, family, node_label_mix));
    }
}
} // namespace frame_detail

// What the frame draws behind its content, in the container's own coordinates.
inline render::DrawList frame_draws(const Framing& f, Size size, const Theme& t) {
    using namespace render;
    DrawList dl;
    const float h = size.h.raw();
    switch (f.look) {
    case FrameLook::Page: break;
    case FrameLook::Toolbar: frame_detail::draw_bar(dl, size, t, h - 0.5f); break;
    case FrameLook::StatusBar: frame_detail::draw_bar(dl, size, t, 0.5f); break;
    case FrameLook::Group: frame_detail::draw_group(dl, f, size, t); break;
    case FrameLook::Card: frame_detail::draw_card(dl, size, t); break;
    case FrameLook::Part: frame_detail::draw_part(dl, f, size, t); break;
    case FrameLook::NodeCard: frame_detail::draw_node_card(dl, f, size, t); break;
    case FrameLook::NodeHeader: frame_detail::draw_node_header(dl, f, size, t); break;
    }
    return dl;
}

} // namespace prism::ui
