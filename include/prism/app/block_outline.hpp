#pragma once

#include <prism/render/scene_snapshot.hpp>
#include <prism/ui/widget_node.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_map>

// Block outlines (WidgetTree::show_blocks): a frame around everything each vb.block() laid out,
// with the block's name on a tab at its top-left corner. Drawn into the snapshot's overlay, so it
// sits on top of the widgets and changes none of them.
namespace prism::app {

namespace block_outline_detail {

inline constexpr core::Color kColour = core::Color::rgba(124, 60, 245);   // the block logo's purple
inline constexpr float kLabelSize = 11.f;
inline constexpr float kLabelPad = 4.f;
// simplify: the label's tab is sized from an average glyph width, not measured; a measured
// width needs the window's text measurer here. Good enough for type names.
inline constexpr float kAverageGlyph = 6.4f;

core::Rect united(core::Rect a, core::Rect b);

// What `node` and everything under it cover on the screen. Nothing when none of it was laid out
// (a tab page not shown).
std::optional<core::Rect> extent(const ui::WidgetNode& node,
                                 const std::unordered_map<ui::WidgetId, core::Rect>& placed);

// The name hangs above the frame's top edge, at its right end: over a panel's title bar rather
// than over the block's own first widget.
void draw_one(render::DrawList& dl, core::Rect around, const std::string& name);

// `visible`: what the enclosing scroll views leave on screen. A scroll view's own rectangle in
// the snapshot is its viewport, while its children keep their full extent.
void draw_all(const ui::WidgetNode& node, const std::unordered_map<ui::WidgetId, core::Rect>& placed,
              std::optional<core::Rect> visible, render::DrawList& dl);

} // namespace block_outline_detail

void draw_block_outlines(const ui::WidgetNode& root, render::SceneSnapshot& snap);

} // namespace prism::app
