#pragma once

#include <prism/input/hit_test.hpp>
#include <prism/input/input_event.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/popup_place.hpp>

#include <variant>

namespace prism::app::widget_detail {
using namespace prism::core;
using namespace prism::input;
using namespace prism::ui;

// `ev` in widget `id`'s own coordinates: from where it is drawn, at its zoom.
InputEvent local_to(const SceneSnapshot& snap, WidgetId id, const InputEvent& ev);

// --- popup layer: while a popup is open it gets all input first ---

// The open popup's area in window coordinates (its owner stores it in its popup coordinates:
// from its origin, at natural size even in a zoomed card; WidgetNode's in_popup).
std::optional<Rect> popup_area(const WidgetTree& tree, const SceneSnapshot& snap);

// Where the popup's owner has its popup coordinates in the window, read from the popup's `area`
// (window coordinates) and its own popup_area.
inline Placed popup_owner_place(const WidgetNode& owner, Rect area) {
    return {Rect{area.origin - (owner.popup_area->origin - Point{}), Size{}}};
}

// Whether `pos` (window coordinates) is on the open popup: its area, or more of it outside
// (a menu's open submenus, WidgetNode::popup_more).
bool on_popup(const WidgetTree& tree, const SceneSnapshot& snap, Point pos);

void dispatch_to_popup(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev);

// Returns true if the popup took the event. A press outside closes a plain popup and is
// swallowed either way, so it never activates what is underneath.
// A popup holding widgets (ui::Popup): inside its card, ordinary routing (the content's widgets
// are hit-tested first, in the overlay). Outside, a modal popup swallows the press; a
// non-modal one is told to close (Escape: it clears its `open`). A drag that started inside
// keeps going outside.
bool route_content_popup_mouse(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev,
                               Point pos, bool is_press);

bool route_popup_mouse(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev, Point pos,
                       bool is_press);

// --- dragging inside the app (doc/design/drag-and-docking.md) ---

// The widget under `p` that takes the dragged value: the one hit, or the nearest container
// above it that does.
WidgetId drop_target_at(const WidgetTree& tree, const SceneSnapshot& snap, Point p, const std::any& value);

// True if the move belongs to a drag: one starting now, or running.
bool route_drag_move(WidgetTree& tree, const SceneSnapshot& snap, Point p);

bool route_drag_release(WidgetTree& tree, const SceneSnapshot& snap, Point p);

void route_mouse_move(WidgetTree& tree, const SceneSnapshot& snap,
                      const MouseMove& mm);

// A right press opens the context menu of the enclosing container, if one is declared,
// instead of reaching the widget under the pointer.
bool open_context_menu(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev,
                       const MouseButton& mb);

Rect clamp_into(Rect r, Size window);

using ui::place_popup;

void keep_popup_in_window(WidgetTree& tree, const SceneSnapshot& snap);

// While the left button holds a widget (a drag), another button's press or release goes to that
// widget and leaves the capture alone: a right click mid-drag must not end the drag. Only a left
// capture is kept so: a right press whose release is lost (the pointer went to another window)
// must not take every later left click.
bool route_other_button(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev,
                        const MouseButton& mb);

// A middle press on a widget inside a container claiming it (WidgetNode::claims, a node board
// panning) goes to the widget the container names, which takes the capture: the moves and the
// release follow it there.
bool route_claimed_press(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev,
                         const MouseButton& mb);

void route_mouse_button_to(WidgetTree& tree, const SceneSnapshot& snap,
                           const InputEvent& ev, const MouseButton& mb);

// A press with no popup open also tells the containers it lands outside of (light dismiss),
// after reaching its target: a side tab's own press decides first whether its panel stays open.
void route_mouse_button(WidgetTree& tree, const SceneSnapshot& snap,
                        const InputEvent& ev, const MouseButton& mb);

void route_mouse_scroll(WidgetTree& tree, const SceneSnapshot& snap,
                        const MouseScroll& ms);

// Alt+letter opens the menu marked with that letter (or switches to it from another open
// menu); not while a modal popup has the keyboard. Shift+Alt+letter is left to the shortcuts
// (Shift+Alt+F formats in most editors, and &File would take it), and one that types a character
// in the focused text is the text's: AltGr+E is a euro sign on many keyboards, Option+F an f with a hook.
bool open_menu_by_mnemonic(WidgetTree& tree, const KeyPress& kp);

// Whether the window sends the clipboard after this key.
inline bool brings_paste(const KeyPress& kp) { return kp.key == keys::v && mods::shortcut(kp.mods); }

void route_key_press(WidgetTree& tree, const InputEvent& ev,
                     const KeyPress& kp);

void route_text_input(WidgetTree& tree, const InputEvent& ev);

// Releases go to the focused widget only. Tab and page keys act on press; their release is
// delivered like any other key, never acted on twice.
void route_key_release(WidgetTree& tree, const InputEvent& ev);

// Top-level dispatcher: switches on the event variant and routes to the
// per-kind handlers above. `snap` may be null — mouse routing hit-tests
// against a snapshot; key/text routing doesn't need one.
void route_tooltip(WidgetTree& tree, const InputEvent& ev);

// A drop goes to the widget under it (WidgetTree::drop_text for text). Dropped files reach the
// widget too; the app sees them through AppContext::on_file_drop.
void route_drop(WidgetTree& tree, const SceneSnapshot& snap, const InputEvent& ev);

void route_event(WidgetTree& tree, const SceneSnapshot* snap,
                 const InputEvent& ev);

} // namespace prism::app::widget_detail
