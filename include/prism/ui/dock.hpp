#pragma once

#include <prism/ui/node.hpp>
#include <prism/ui/tone.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Docking (doc/design/drag-and-docking.md, part 2): the layout is a value the app owns, saved
// with its settings, built into splits and tab groups by ViewBuilder::dock.
namespace prism::ui {

// One part of a dock: a group of panels shown as tabs, or a split of two or more parts.
struct DockNode {
    std::vector<std::string> panels{};   // a group: its panels' names, in tab order (empty: a split)
    std::size_t active = 0;              // a group: the panel shown
    bool vertical = false;               // a split: parts above one another (otherwise side by side)
    std::vector<float> sizes{};          // a split: the parts' sizes along its axis (empty: equal)
    std::vector<DockNode> parts{};       // a split's parts
    bool operator==(const DockNode&) const = default;
};

// Where a floating panel's card sits over the dock, where no window can open (the browser): in
// the dock's coordinates.
struct PanelPlace {
    std::string name;
    float x = 0.f, y = 0.f;
    float width = 320.f, height = 240.f;
    bool operator==(const PanelPlace&) const = default;
};

// An edge of the dock, where auto-hidden panels wait as tabs on a side bar.
enum class DockSide : std::uint8_t { Left, Right, Top, Bottom };

// A panel out of the dock, a tab on the side bar of `side`; shown over the dock when opened, `size`
// across (0: the default for its side). `mates` shared its group: it docks back beside them.
// Alone in its group, it docks back on its side of `beside`, a panel of the group next to it.
struct AutoHidden {
    std::string name;
    DockSide side = DockSide::Left;
    float size = 0.f;
    std::vector<std::string> mates{};
    std::string beside{};
    bool operator==(const AutoHidden&) const = default;
};

struct DockLayout {
    DockNode root{};
    std::vector<std::string> floating{};   // panels in windows of their own (cards in the browser)
    std::vector<std::string> closed{};     // panels the user closed: shown again with show_panel
    std::vector<PanelPlace> places{};      // floating panels' cards, once moved
    std::vector<AutoHidden> auto_hidden{}; // panels on the side bars
    std::string auto_open{};               // the auto-hidden panel shown over the dock, if any
    std::vector<std::string> news{};       // panels with something the user has not seen: a dot on their tab
    std::map<std::string, std::string> news_says{};   // by panel: what the pointer resting on its tab reads while it has the dot
    std::map<std::string, std::string> tooltips{};    // by panel: what it reads otherwise; without one, the panel's own tooltip
    std::vector<std::string> busy{};       // panels where something is at work, as a build: a ring turns on their tab until the app takes it off
    std::vector<std::string> marked{};     // panels with a dot on their tab until the app takes it off: a file not saved
    // By panel, its tab as the app changes it often (an agent's state): only the tab is drawn again, not the panel.
    std::map<std::string, std::string> titles{};   // instead of the panel's title
    std::map<std::string, std::string> icons{};    // a glyph before the title
    std::map<std::string, Tone> tones{};           // the icon's colour, or the title's without one
    bool operator==(const DockLayout&) const = default;
};

DockNode dock_group(std::vector<std::string> panels);

DockNode dock_split(bool vertical, std::vector<DockNode> parts, std::vector<float> sizes = {});

inline bool is_group(const DockNode& n) { return n.parts.empty(); }

// The same parts with the same panels in the same order: only sizes or shown tabs differ, which
// the built dock follows without being rebuilt.
bool same_structure(const DockNode& a, const DockNode& b);

namespace dock_detail {
// Drops panels not in `names` (and remembers the ones seen); then empty groups disappear and a
// split left with one part becomes that part.
bool prune(DockNode& n, const std::vector<std::string>& names, std::vector<std::string>& seen);

inline DockNode& first_group(DockNode& n) { return is_group(n) ? n : first_group(n.parts.front()); }
} // namespace dock_detail

// The panel is in the user's sight: its group's tab shown, open over the dock, or in its own window.
bool shows(const DockNode& n, const std::string& name);
bool shows(const DockLayout& layout, const std::string& name);

namespace dock_detail {
void add_shown(const DockNode& n, std::vector<std::string>& out);
} // namespace dock_detail

// Every panel shows() is true of.
std::vector<std::string> shown_panels(const DockLayout& layout);

// What a panel shown had to tell is no news any more.
void forget_seen(DockLayout& layout);

namespace dock_detail {
// The panels of `list` the app has, not already in `taken`, once each; each kept is taken.
std::vector<std::string> known(const std::vector<std::string>& list, const std::vector<std::string>& names,
                               std::vector<std::string>& taken);
} // namespace dock_detail

// The layout fitted to the panels the app has now (`names`, in its order): a saved layout from
// another version always gives a working dock. Unknown panels are dropped; missing ones (not
// docked, floating or closed) join the first group.
DockLayout fitted(DockLayout layout, const std::vector<std::string>& names);

// Where a panel dropped on a group goes: into it (the middle), or beside it (an edge).
enum class DockZone { Middle, Left, Right, Top, Bottom };

namespace dock_detail {
Rect square(Point center, float side);

// The side of a guide button: about 32 px, and smaller in an area too small for the cross.
inline float button_side(Size area) { return std::min({32.f, area.w.raw() / 3.5f, area.h.raw() / 3.5f}); }

// The middle, or the edge the drop is nearest to within a quarter of the group's size.
DockZone nearest_edge(DropPlace at);
} // namespace dock_detail

// The guide a group shows while a panel is dragged over it: five buttons in a cross at its centre
// (the middle, then Left, Right, Top and Bottom), in the group's own coordinates. Dropping on one
// does what dropping on that zone of the group does.
std::array<std::pair<DockZone, Rect>, 5> dock_guide(Size group);

// The guide a dock shows on its outer edges: four buttons at the middle of each side, inset from
// it, in the dock's own coordinates. A drop there docks the panel along that whole side.
std::array<std::pair<DockZone, Rect>, 4> dock_edge_guide(Size dock);

// Next to each edge button, one step in from it (along the edge, the top one would lie on tab
// bars), one sending the panel to that edge's side bar, auto-hidden: the way to start a side bar
// on an edge that has none.
std::array<std::pair<DockSide, Rect>, 4> dock_side_bar_guide(Size dock);

// The side bar button of a dock at `at`, if any.
std::optional<DockSide> dock_side_bar_zone(DropPlace at);

// The edge button of a dock at `at` (a drop anywhere else on the dock is not one).
std::optional<DockZone> dock_edge_zone(DropPlace at);

// Where the drop takes the panel: a guide button under it, otherwise the group's nearest edge.
DockZone dock_zone(DropPlace at);

namespace dock_detail {
DockNode* group_of(DockNode& n, const std::string& panel);

void names_in(const DockNode& n, std::vector<std::string>& out);

// Panel `name` out of its group: the emptied group goes and a split left with one part becomes
// that part, as prune does; the root too, once nothing is docked.
void detach(DockLayout& layout, const std::string& name);

// Panel `name` off its side bar (and closed if it was open); false if it was not auto-hidden.
bool drop_auto_hidden(DockLayout& layout, const std::string& name);

// Auto-hidden panel `name` put back at the end of the group holding `anchor` (else the first),
// that group's shown tab unchanged; the group, or null if it was not auto-hidden.
DockNode* unhide(DockLayout& layout, const std::string& name, const std::string& anchor);
} // namespace dock_detail

// The layout with panel `name` moved next to panel `anchor`: into anchor's group (Middle,
// shown there), or into a new group on one side of it (an edge). Groups left empty go, and
// splits left with one part become that part.
DockLayout move_panel(DockLayout layout, const std::string& name, std::string anchor, DockZone zone);

// The layout with panel `name` put into the group holding `anchor`, before its tab `index` (its
// tab count or more: after the last), and shown there: a reorder within its own group, a move
// from another. Groups left empty go, as in move_panel.
DockLayout insert_panel(DockLayout layout, const std::string& name, const std::string& anchor, std::size_t index);

// The layout with panel `name` docked along the whole side `side` of the dock: out of its group
// (pruned, as a move does), into a group of its own that the root is split with.
DockLayout dock_panel_at_edge(DockLayout layout, const std::string& name, DockZone side);

// The layout with panel `name` taken out of its group and floating, in a window of its own.
DockLayout float_panel(DockLayout layout, const std::string& name);

// The layout with panel `name` closed: out of its group or its window, kept in `closed`.
DockLayout close_panel(DockLayout layout, const std::string& name);

// The layout with closed panel `name` shown again, in the first group.
DockLayout show_panel(DockLayout layout, const std::string& name);

// The layout with the documents of `opened` it does not hold yet (not docked, floating or
// auto-hidden)
// placed: into the group holding panel `home` (the document used last, or the start panel), else
// the first group, each shown as it joins. One kept as closed (a saved layout) opens again.
DockLayout open_documents(DockLayout layout, const std::vector<std::string>& opened,
                          const std::string& home);

// The layout with docked panel `name` shown in its group; unchanged if it is not docked.
DockLayout show_docked(DockLayout layout, const std::string& name);

// Where floating panel `name`'s card sits: where it was moved, else stepped down from the
// dock's corner by its place among the floating panels, so cards do not hide one another.
PanelPlace card_place(const DockLayout& layout, const std::string& name);

// The layout with `name`'s card moved to (x, y).
DockLayout place_card(DockLayout layout, const std::string& name, float x, float y);

namespace dock_detail {
// Floating panel `name` into the group holding `anchor` (else the first), shown there; false if
// it was not floating.
bool unfloat(DockLayout& layout, const std::string& name, const std::string& anchor);
} // namespace dock_detail

// The layout with floating panel `name` docked by `anchor`'s group: into it (Middle) or beside
// it (an edge), as move_panel puts a panel.
DockLayout dock_floating(DockLayout layout, const std::string& name, const std::string& anchor, DockZone zone);

// The layout with floating panel `name` docked along the whole side `side` of the dock.
DockLayout dock_floating_at_edge(DockLayout layout, const std::string& name, DockZone side);

// The layout with panel `name` back in the dock (in its first group).
DockLayout dock_panel(DockLayout layout, const std::string& name);

// --- auto-hidden panels: tabs on the dock's side bars, shown over the dock when opened ---------

namespace dock_detail {
bool holds(const DockNode& n, const std::string& name);

DockZone zone_of(DockSide side);
} // namespace dock_detail

namespace dock_detail {
// A panel of the group next to panel `name`'s group, on the far side from `side`, when both are
// parts of one split along that side; else none.
std::string beside_of(const DockNode& root, const std::string& name, DockSide side);
} // namespace dock_detail

// The dock edge panel `name`'s group lies along: the edges it touches (first part of every
// side-by-side split on its way: the left; last: the right; likewise top and bottom for stacked
// splits), leaving out a direction it spans end to end; the left or right first, where side
// panels go. A group touching none, or no such panel: the left.
DockSide nearest_side(const DockNode& root, const std::string& name);

// How far an opened auto-hidden panel reaches over the dock: its own size, else 280 px from the
// left or right edge, 200 px from the top or bottom.
float auto_hide_size(const AutoHidden& a);

// Every auto-hidden panel of `side` reaching as far: the user sizes the side, not one panel of it.
DockLayout with_side_size(DockLayout layout, DockSide side, float size);

// The auto-hidden panels on side `side`, in tab order.
std::vector<std::string> auto_hidden_on(const DockLayout& layout, DockSide side);

// The layout with panel `name` on a side bar: out of its group (its mates remembered), its window
// or the closed panels; on `side` (else its group's nearest edge, or the left), before that side's
// tab `index` (else last). An auto-hidden one moves there. An unknown panel: unchanged.
DockLayout auto_hide_panel(DockLayout layout, const std::string& name, std::optional<DockSide> side = {},
                           std::size_t index = std::string::npos);

// The layout with auto-hidden panel `name` docked again: shown beside the first of its mates
// still docked, else on its side of the group holding `beside`, else along the whole side of the
// dock its side bar is on.
DockLayout dock_auto_hidden(DockLayout layout, const std::string& name);

// The layout with auto-hidden panel `name` shown over the dock, or hidden if it is the one shown.
DockLayout toggle_auto_open(DockLayout layout, const std::string& name);

DockLayout close_auto_open(DockLayout layout);

} // namespace prism::ui
