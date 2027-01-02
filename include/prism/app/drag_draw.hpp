#pragma once

#include <prism/render/draw_list.hpp>
#include <prism/ui/dock.hpp>
#include <prism/ui/layout.hpp>
#include <prism/ui/node.hpp>

#include <optional>

// What a drag inside the app draws on top of the window (doc/design/drag-and-docking.md): the
// marker on the target under the pointer, and the dragged widget following it. Pure geometry;
// WidgetTree::draw_drag calls these with its drag state.
namespace prism::app::drag_draw {
using namespace prism::render;
using namespace prism::ui;

// The part of a draw command inside `area`: a rectangle cut to it, text whose origin is in it;
// nothing for the rest (lines, clips, what lies outside).
std::optional<DrawCmd> cut_to(const DrawCmd& cmd, Rect area);

// The dragged widget as it follows the pointer: its draws (only those in `area`, the part
// dragged, if there is one), moved so they start at `at`, and faded.
DrawList ghost(const DrawList& source, std::optional<Rect> area, Point at);

// The part of `r` a panel dropped on `zone` would take (half of it for an edge).
Rect zone_area(Rect r, DockZone zone);

// Where `pointer` (window coordinates) is in a target drawn at `r`: a drop's place there.
inline DropPlace place_in(Rect r, Point pointer) {
    return {Point{X{pointer.x.raw() - r.origin.x.raw()}, Y{pointer.y.raw() - r.origin.y.raw()}}, r.extent};
}

// The face of a guide button: a light plate, lit in the accent when the pointer is on it, and the
// window inside it, outlined. Returns that window, which the caller fills.
Rect button_face(DrawList& dl, Rect r, bool lit, Color accent);

// One button of a guide: a rounded square, the side it docks to filled; lit (in the accent) when
// the pointer is on it.
void guide_button(DrawList& dl, Rect r, DockZone zone, bool lit, Color accent);

// The cross's bounds grown by a margin: a light plate behind the buttons, so they read over
// whatever the group shows.
void guide_plate(DrawList& dl, Rect r, Size group, Color accent);

// A group's guide: a plate, and the five buttons on it (ui::dock_guide), the one the pointer
// is on lit.
// `buttons_only`: a button is lit only under the pointer (a floating card docks on a button and
// nowhere else); otherwise the zone a drop there would take is.
void guide(DrawList& dl, Rect r, DropPlace at, Color accent, bool buttons_only = false);

// A side bar button: a guide button whose window has a thin strip on that edge with a small tab
// out of it, where an edge button fills half the window.
void side_bar_button(DrawList& dl, Rect r, ui::DockSide side, bool lit, Color accent);

// A dock's edge guide: the four edge buttons (ui::dock_edge_guide) and the four side bar ones
// beside them (ui::dock_side_bar_guide), the one under the pointer lit.
void edge_guide(DrawList& dl, Rect r, Point pointer, Color accent);

// The area a drop would take: shaded in the accent, outlined.
void preview(DrawList& dl, Rect area, Color accent);

// A dock group under a dragged panel: the area the panel would take (ui/dock.hpp).
inline void dock_zone(DrawList& dl, Rect r, Point pointer, Color accent) {
    preview(dl, zone_area(r, ui::dock_zone(place_in(r, pointer))), accent);
}

// The thin strip along `side` of `r` where a side bar would sit.
Rect side_strip(Rect r, ui::DockSide side);

// A dock under a dragged panel: the whole side an edge button would give it, or an outline while
// the pointer is between the buttons (nothing there is a drop of its own).
void dock_edge_marker(DrawList& dl, Rect r, Point pointer, Color accent);

// The guide of a dock group under the pointer, drawn last, over the dragged panel, as docking
// libraries do: the button under the pointer stays in sight.
inline void drop_guide(DrawList& dl, Rect r, Point pointer, const DragRole& role, Color accent, bool buttons_only = false) {
    if (role.zones) guide(dl, r, place_in(r, pointer), accent, buttons_only);
}

// A target that would take what is dragged (DragRole::hint_targets): a faint wash of the accent.
void hint(DrawList& dl, Rect r, Color accent);

// Where a drop on target `r` would land: a dock group's zone, a line on the nearer edge of a
// list or tree row (an outline on a tree folder's middle), or an outline around anything else.
void drop_marker(DrawList& dl, Rect r, Point pointer, const DragRole& role, Color accent);

} // namespace prism::app::drag_draw
