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

inline std::string fmt_float(float v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return buf;
}

inline std::string fmt_color(Color c) {
    return "rgba(" + std::to_string(c.r) + "," + std::to_string(c.g) + ","
         + std::to_string(c.b) + "," + fmt_float(c.a / 255.0f) + ")";
}

// The four attributes a <rect> or an <image> is placed with: x, y, width and height.
inline void rect_box(std::ostringstream& out, Rect r) {
    out << "x=\"" << fmt_float(r.origin.x.raw())
        << "\" y=\"" << fmt_float(r.origin.y.raw())
        << "\" width=\"" << fmt_float(r.extent.w.raw())
        << "\" height=\"" << fmt_float(r.extent.h.raw()) << "\"";
}

// A document's opening tag with its viewBox, and its closing one.
inline void svg_start(std::ostringstream& out, float x, float y, float w, float h) {
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
        << fmt_float(x) << " " << fmt_float(y) << " " << fmt_float(w) << " " << fmt_float(h) << "\">\n";
}

inline void svg_end(std::ostringstream& out) { out << "</svg>\n"; }

inline std::string xml_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        switch (ch) {
        case '&':  out += "&amp;"; break;
        case '<':  out += "&lt;"; break;
        case '>':  out += "&gt;"; break;
        case '"':  out += "&quot;"; break;
        default:   out += ch; break;
        }
    }
    return out;
}

struct SvgEmitter {
    std::ostringstream out;
    int clip_id = 0;
    int gradient_id = 0;

    void emit(const FilledRect& c) {
        out << "<rect ";
        rect_box(out, c.rect);
        out << " fill=\"" << fmt_color(c.color) << "\"/>\n";
    }

    void emit(const RectOutline& c) {
        out << "<rect ";
        rect_box(out, c.rect);
        out << " stroke=\"" << fmt_color(c.color)
            << "\" fill=\"none\""
            << " stroke-width=\"" << fmt_float(c.thickness) << "\"/>\n";
    }

    void emit(const RoundedRect& c) {
        out << "<rect ";
        rect_box(out, c.rect);
        out << " rx=\"" << fmt_float(c.radius) << "\"";
        if (c.thickness > 0.f) {
            out << " stroke=\"" << fmt_color(c.color)
                << "\" fill=\"none\""
                << " stroke-width=\"" << fmt_float(c.thickness) << "\"";
        } else {
            out << " fill=\"" << fmt_color(c.color) << "\"";
        }
        out << "/>\n";
    }

    // A gradient is a <linearGradient> in a <defs> beside the rect that references it: the
    // gradient box runs from one edge to the other (objectBoundingBox, the SVG default). Two
    // equal stops are a solid fill, so the classic look stays one plain <rect>.
    void emit(const GradientRect& c) {
        const bool horizontal = c.axis == Gradient::Axis::horizontal;
        const int id = gradient_id++;
        if (c.from != c.to) {
            out << "<defs><linearGradient id=\"g-" << id
                << "\" x1=\"0\" y1=\"0\" x2=\"" << (horizontal ? "1" : "0")
                << "\" y2=\"" << (horizontal ? "0" : "1") << "\">\n"
                << "<stop offset=\"0\" stop-color=\"" << fmt_color(c.from) << "\"/>\n"
                << "<stop offset=\"1\" stop-color=\"" << fmt_color(c.to) << "\"/>\n"
                << "</linearGradient></defs>\n";
        }
        out << "<rect ";
        rect_box(out, c.rect);
        if (c.radius > 0.f) out << " rx=\"" << fmt_float(c.radius) << "\"";
        if (c.from == c.to) out << " fill=\"" << fmt_color(c.from) << "\"";
        else out << " fill=\"url(#g-" << id << ")\"";
        out << "/>\n";
    }

    // The pixels multiplied by the tint, as the renderers draw them.
    static std::vector<std::uint8_t> tinted(std::span<const std::uint8_t> px, Color tint) {
        std::vector<std::uint8_t> out(px.begin(), px.end());
        if (tint == Color::rgba(255, 255, 255)) return out;
        const std::uint8_t t[3] = {tint.r, tint.g, tint.b};
        for (std::size_t i = 0; i + 3 < out.size(); i += 4)
            for (int k = 0; k < 3; ++k) out[i + k] = static_cast<std::uint8_t>(out[i + k] * t[k] / 255);
        return out;
    }

    // The pixels themselves, as an embedded PNG (render/png_encode.hpp). PNG is 8-bit rgba, so an
    // rgb565 image is converted once here rather than making tint() format-aware.
    void emit(const ImageCmd& c) {
        if (!c.image) return;
        const auto image = converted(c.image, PixelFormat::rgba8888);
        auto png = encode_png(image->width(), image->height(), tinted(image->pixels(), c.tint));
        out << "<image ";
        rect_box(out, c.rect);
        out << " preserveAspectRatio=\"none\"";
        if (c.alpha < 255) out << " opacity=\"" << fmt_float(c.alpha / 255.f) << "\"";
        out << " href=\"data:image/png;base64,"
            << base64(std::as_bytes(std::span{png})) << "\"/>\n";
    }

    void emit(const TextCmd& c) {
        // xml:space="preserve": SVG would otherwise collapse runs of spaces and drop indentation.
        out << "<text xml:space=\"preserve\" x=\"" << fmt_float(c.origin.x.raw())
            << "\" y=\"" << fmt_float(c.origin.y.raw())
            << "\" font-family=\"" << (c.font.family == FontRole::Mono ? "monospace" : "Noto Sans, sans-serif") << "\""
            << " font-size=\"" << fmt_float(c.size)
            << "\" fill=\"" << fmt_color(c.color) << "\"";
        if (c.font.bold) out << " font-weight=\"bold\"";
        if (c.font.italic) out << " font-style=\"italic\"";
        if (c.anchor == TextAnchor::Center)
            out << " text-anchor=\"middle\" dominant-baseline=\"central\"";
        else
            out << " dominant-baseline=\"hanging\"";
        if (c.angle != 0.f)
            out << " transform=\"rotate(" << fmt_float(-c.angle)
                << " " << fmt_float(c.origin.x.raw())
                << " " << fmt_float(c.origin.y.raw()) << ")\"";
        out << ">" << xml_escape(c.text) << "</text>\n";
    }

    void emit(const Line& c) {
        out << "<line x1=\"" << fmt_float(c.from.x.raw())
            << "\" y1=\"" << fmt_float(c.from.y.raw())
            << "\" x2=\"" << fmt_float(c.to.x.raw())
            << "\" y2=\"" << fmt_float(c.to.y.raw())
            << "\" stroke=\"" << fmt_color(c.color)
            << "\" stroke-width=\"" << fmt_float(c.thickness) << "\"/>\n";
    }

    void emit(const Polyline& c) {
        out << "<polyline points=\"";
        for (std::size_t i = 0; i < c.points.size(); ++i) {
            if (i > 0) out << " ";
            out << fmt_float(c.points[i].x.raw()) << "," << fmt_float(c.points[i].y.raw());
        }
        out << "\" stroke=\"" << fmt_color(c.color)
            << "\" fill=\"none\""
            << " stroke-width=\"" << fmt_float(c.thickness) << "\"/>\n";
    }

    void emit(const Circle& c) {
        out << "<circle cx=\"" << fmt_float(c.center.x.raw())
            << "\" cy=\"" << fmt_float(c.center.y.raw())
            << "\" r=\"" << fmt_float(c.radius) << "\"";
        if (c.thickness > 0.f) {
            out << " stroke=\"" << fmt_color(c.color)
                << "\" fill=\"none\""
                << " stroke-width=\"" << fmt_float(c.thickness) << "\"";
        } else {
            out << " fill=\"" << fmt_color(c.color) << "\"";
        }
        out << "/>\n";
    }

    void emit(const FilledPolygon& c) {
        for (std::size_t i = 0; i + 2 < c.points.size(); ++i) {
            out << "<polygon points=\""
                << fmt_float(c.points[i].x.raw()) << "," << fmt_float(c.points[i].y.raw()) << " "
                << fmt_float(c.points[i + 1].x.raw()) << "," << fmt_float(c.points[i + 1].y.raw()) << " "
                << fmt_float(c.points[i + 2].x.raw()) << "," << fmt_float(c.points[i + 2].y.raw())
                << "\" fill=\"" << fmt_color(c.color) << "\"/>\n";
        }
    }

    void emit(const ClipPush& c) {
        int id = clip_id++;
        out << "<clipPath id=\"clip-" << id << "\">"
            << "<rect ";
        rect_box(out, c.rect);
        out << "/></clipPath>\n"
            << "<g clip-path=\"url(#clip-" << id << ")\">\n";
    }

    void emit(const ClipPop&) {
        out << "</g>\n";
    }

    void emit_commands(const DrawList& dl) {
        for (const auto& cmd : dl.commands) {
            std::visit([this](const auto& c) { emit(c); }, cmd);
        }
    }
};

// z-ordered draw lists, then the overlay on top -- shared by both
// to_svg(SceneSnapshot) overloads.
inline void emit_scene(SvgEmitter& e, const SceneSnapshot& snap) {
    for (uint32_t idx : snap.z_order)
        e.emit_commands(*snap.draw_lists[idx]);

    if (!snap.overlay.empty())
        e.emit_commands(snap.overlay);
}

} // namespace svg_detail

inline std::string to_svg(const DrawList& dl) {
    auto bb = dl.bounding_box();
    svg_detail::SvgEmitter e;
    svg_detail::svg_start(e.out, bb.origin.x.raw(), bb.origin.y.raw(), bb.extent.w.raw(), bb.extent.h.raw());
    e.emit_commands(dl);
    svg_detail::svg_end(e.out);
    return e.out.str();
}

inline std::string to_svg(const SceneSnapshot& snap) {
    // The viewBox is the union of all geometry rects
    RectBounds bounds;
    for (const auto& [id, rect] : snap.geometry)
        bounds.expand(rect);
    for (const auto& [id, rect] : snap.overlay_geometry)
        bounds.expand(rect);
    const Rect view = bounds.rect();

    svg_detail::SvgEmitter e;
    svg_detail::svg_start(e.out, view.origin.x.raw(), view.origin.y.raw(), view.extent.w.raw(), view.extent.h.raw());

    svg_detail::emit_scene(e, snap);

    svg_detail::svg_end(e.out);
    return e.out.str();
}

// Viewport-aware overload: uses explicit width/height for viewBox and adds
// a background rect, the window's own (from the theme), so the SVG matches the window.
inline std::string to_svg(const SceneSnapshot& snap, float width, float height) {
    Color bg = snap.window.background;
    svg_detail::SvgEmitter e;
    svg_detail::svg_start(e.out, 0.f, 0.f, width, height);

    e.out << "<rect width=\"" << svg_detail::fmt_float(width)
          << "\" height=\"" << svg_detail::fmt_float(height)
          << "\" fill=\"" << svg_detail::fmt_color(bg) << "\"/>\n";

    svg_detail::emit_scene(e, snap);

    svg_detail::svg_end(e.out);
    return e.out.str();
}

} // namespace prism::render
