#include "box_drawing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace prism::term {
namespace {

using namespace core;

// U+2500 to U+257F: the weight of each arm, two bits each from the lowest (left, right, up, down):
// 0 none, 1 light, 2 heavy, 3 double. Made from the characters' Unicode names; the diagonals are 0.
// simplify: dashed lines come out solid, and the rounded corners square.
constexpr std::array<std::uint8_t, 128> arms = {
      5,  10,  80, 160,   5,  10,  80, 160,   5,  10,  80, 160,  68,  72, 132, 136,
     65,  66, 129, 130,  20,  24,  36,  40,  17,  18,  33,  34,  84,  88, 100, 148,
    164, 104, 152, 168,  81,  82,  97, 145, 161,  98, 146, 162,  69,  70,  73,  74,
    133, 134, 137, 138,  21,  22,  25,  26,  37,  38,  41,  42,  85,  86,  89,  90,
    101, 149, 165, 102, 105, 150, 153, 106, 154, 166, 169, 170,   5,  10,  80, 160,
     15, 240,  76, 196, 204,  67, 193, 195,  28,  52,  60,  19,  49,  51,  92, 244,
    252,  83, 241, 243,  79, 197, 207,  31,  53,  63,  95, 245, 255,  68,  65,  17,
     20,   0,   0,   0,   1,  16,   4,  64,   2,  32,   8, 128,   9, 144,   6,  96,
};

struct Weight {
    float thickness;
    bool two_lines;
};

Weight weight_of(unsigned arm, float light) {
    switch (arm) {
        case 2: return {2.f * light, false};
        case 3: return {light, true};
        default: return {light, false};
    }
}

void fill(render::DrawList& dl, float left, float top, float right, float bottom, render::Color color) {
    dl.filled_rect({Point{X{left}, Y{top}}, Size{Width{right - left}, Height{bottom - top}}}, color);
}

// An arm from the cell's edge to its middle, and over it: arms that meet leave no notch.
void draw_arm(render::DrawList& dl, unsigned arm, bool sideways, bool to_start, Rect cell, float light, render::Color color) {
    if (arm == 0) return;
    const auto [thick, two] = weight_of(arm, light);
    const float x = cell.origin.x.raw(), y = cell.origin.y.raw(), w = cell.extent.w.raw(), h = cell.extent.h.raw();
    const float along0 = sideways ? x : y, length = sideways ? w : h;
    const float across = sideways ? y + 0.5f * h : x + 0.5f * w;
    const float over = 0.5f * thick + (two ? light : 0.f);
    const float from = to_start ? along0 : along0 + 0.5f * length - over;
    const float to = to_start ? along0 + 0.5f * length + over : along0 + length;
    const auto stroke = [&](float at) {
        if (sideways) fill(dl, from, at - 0.5f * thick, to, at + 0.5f * thick, color);
        else fill(dl, at - 0.5f * thick, from, at + 0.5f * thick, to, color);
    };
    if (!two) return stroke(across);
    stroke(across - light);
    stroke(across + light);
}

bool draw_lines(render::DrawList& dl, char32_t c, Rect cell, render::Color color) {
    const unsigned a = arms[c - 0x2500];
    if (a == 0) return false;
    const float light = std::max(1.f, std::floor(cell.extent.w.raw() / 8.f + 0.5f));
    draw_arm(dl, a & 3u, true, true, cell, light, color);
    draw_arm(dl, (a >> 2) & 3u, true, false, cell, light, color);
    draw_arm(dl, (a >> 4) & 3u, false, true, cell, light, color);
    draw_arm(dl, (a >> 6) & 3u, false, false, cell, light, color);
    return true;
}

// The quadrants U+2596 to U+259F fill, one bit each: upper left, upper right, lower left, lower right.
constexpr std::array<std::uint8_t, 10> quadrants = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14};

bool draw_blocks(render::DrawList& dl, char32_t c, Rect cell, render::Color color) {
    const float x = cell.origin.x.raw(), y = cell.origin.y.raw(), w = cell.extent.w.raw(), h = cell.extent.h.raw();
    const auto part = [&](float l, float t, float r, float b) { fill(dl, x + l * w, y + t * h, x + r * w, y + b * h, color); };
    if (c == 0x2580) part(0, 0, 1, 0.5f);                                             // upper half
    else if (c <= 0x2588) part(0, 1.f - static_cast<float>(c - 0x2580) / 8.f, 1, 1);   // eighths, from the bottom
    else if (c <= 0x258F) part(0, 0, static_cast<float>(0x2590 - c) / 8.f, 1);         // eighths, from the left
    else if (c == 0x2590) part(0.5f, 0, 1, 1);
    else if (c <= 0x2593) {                                                            // shades
        color.a = static_cast<std::uint8_t>(color.a * static_cast<unsigned>(c - 0x2590) / 4);
        part(0, 0, 1, 1);
    } else if (c == 0x2594) part(0, 0, 1, 0.125f);
    else if (c == 0x2595) part(0.875f, 0, 1, 1);
    else {
        const unsigned q = quadrants[c - 0x2596];
        if (q & 1u) part(0, 0, 0.5f, 0.5f);
        if (q & 2u) part(0.5f, 0, 1, 0.5f);
        if (q & 4u) part(0, 0.5f, 0.5f, 1);
        if (q & 8u) part(0.5f, 0.5f, 1, 1);
    }
    return true;
}

} // namespace

bool draw_box_character(render::DrawList& dl, char32_t c, core::Rect cell, render::Color color) {
    if (c >= 0x2500 && c <= 0x257F) return draw_lines(dl, c, cell, color);
    if (c >= 0x2580 && c <= 0x259F) return draw_blocks(dl, c, cell, color);
    return false;
}

} // namespace prism::term
