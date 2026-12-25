#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>

#include <string_view>

namespace prism::ui {

// The sentence a list, a table or a text with nothing in it shows (vb.when_empty): muted, wrapped in `room`.
void draw_when_empty(render::DrawList& dl, std::string_view words, core::Rect room, const Theme& theme);

} // namespace prism::ui
