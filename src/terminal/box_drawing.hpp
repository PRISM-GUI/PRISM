#pragma once
// Lines and blocks drawn as shapes that fill their cell, so that those of neighbouring cells join.
#include <prism/render/draw_list.hpp>

namespace prism::term {

// Draws `c` over `cell` if it is a box drawing or block character; false for any other.
bool draw_box_character(render::DrawList& dl, char32_t c, core::Rect cell, render::Color color);

} // namespace prism::term
