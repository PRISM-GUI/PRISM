#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/render/image_ops.hpp>
#include <prism/render/png_encode.hpp>
#include <prism/render/scene_snapshot.hpp>

#include <cstdio>
#include <sstream>
#include <string>

namespace prism::render {
namespace svg_detail {

std::string fmt_float(float v);

std::string fmt_color(Color c);

// The four attributes a <rect> or an <image> is placed with: x, y, width and height.
void rect_box(std::ostringstream& out, Rect r);

// A document's opening tag with its viewBox, and its closing one.
void svg_start(std::ostringstream& out, float x, float y, float w, float h);

inline void svg_end(std::ostringstream& out) { out << "</svg>\n"; }

std::string xml_escape(const std::string& s);

struct SvgEmitter {
    std::ostringstream out;
    int clip_id = 0;
    int gradient_id = 0;

    void emit(const FilledRect& c);

    void emit(const RectOutline& c);

    void emit(const RoundedRect& c);

    // A gradient is a <linearGradient> in a <defs> beside the rect that references it: the
    // gradient box runs from one edge to the other (objectBoundingBox, the SVG default). Two
    // equal stops are a solid fill, so the classic look stays one plain <rect>.
    void emit(const GradientRect& c);

    // The pixels multiplied by the tint, as the renderers draw them.
    static std::vector<std::uint8_t> tinted(std::span<const std::uint8_t> px, Color tint);

    // The pixels themselves, as an embedded PNG (render/png_encode.hpp). PNG is 8-bit rgba, so an
    // rgb565 image is converted once here rather than making tint() format-aware.
    void emit(const ImageCmd& c);

    void emit(const TextCmd& c);

    void emit(const Line& c);

    void emit(const Polyline& c);

    void emit(const Circle& c);

    void emit(const FilledPolygon& c);

    void emit(const ClipPush& c);

    void emit(const ClipPop&) {
        out << "</g>\n";
    }

    void emit_commands(const DrawList& dl);
};

// z-ordered draw lists, then the overlay on top -- shared by both
// to_svg(SceneSnapshot) overloads.
void emit_scene(SvgEmitter& e, const SceneSnapshot& snap);

} // namespace svg_detail

std::string to_svg(const DrawList& dl);

std::string to_svg(const SceneSnapshot& snap);

// Viewport-aware overload: uses explicit width/height for viewBox and adds
// a background rect, the window's own (from the theme), so the SVG matches the window.
std::string to_svg(const SceneSnapshot& snap, float width, float height);

} // namespace prism::render
