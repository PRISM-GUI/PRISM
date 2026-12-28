#pragma once

// What node_board.cpp, node_board_paint.cpp and node_board_drag.cpp share. Private to src/app.

#include <prism/app/node_board.hpp>
#include <prism/nodes/sequence.hpp>
#include <prism/nodes/wire_geometry.hpp>
#include <prism/render/draw_list.hpp>
#include <prism/ui/context.hpp>

#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace prism::nodes {
// What the node board may reach in a Diagram: its graph and the callbacks. Diagram's friend.
struct DiagramBoard {
    static Graph& graph(Diagram& d) { return d.graph(); }
    static const std::vector<LinkRecord>& links(const Diagram& d) { return d.links(); }
    static const std::map<GroupId, GroupRecord>& groups(const Diagram& d) { return d.groups(); }
    static const std::vector<SequenceStep>& steps(const Diagram& d) { return d.steps_; }
    static std::uint64_t revision(const Diagram& d) { return d.revision_; }   // new at each change but the cards' places
    static TidyDirection direction_between(const Diagram& d, CardId from, CardId to) { return d.direction_between(from, to); }
    static std::vector<GroupId> groups_around(const Diagram& d, CardId id) { return d.groups_around(id); }
    static std::map<CardId, core::Point> tidy_places(const Diagram& d, const std::map<CardId, core::Size>& sizes, const LabelSize& label_size) {
        return d.tidy_places(sizes, label_size);
    }
    static void pressed(const Diagram& d, CardId id, int clicks) { d.pressed(id, clicks); }
    static std::optional<LinkId> selected_link(const Diagram& d) { return d.selected_link(); }
    static void select_link(Diagram& d, std::optional<LinkId> id) { d.selected_ = id; }
    static void select_card(Diagram& d, std::optional<CardId> id) { d.selected_card_ = id; }
    static void link_pressed(const Diagram& d, LinkId id) { d.link_pressed(id); }
    static void activate(const Diagram& d, CardId id) { d.activate(id); }
};
} // namespace prism::nodes

namespace prism::app::node_board_detail {

constexpr float dot_side = 12.f;
constexpr float dot_ring = 3.f;     // of the board's own colour, around a dot
// How far a dot reaches into its card, from the edge: a port's label starts clear of it.
constexpr float dot_clearance = dot_side / 2.f + dot_ring + 2.f;

// Every conversion between the graph's positions, the board's coordinates and the window's (a
// widget's own goes through ui::place_of): a zoom changes this one place.
namespace board_coords {
core::Point on_board(const nodes::Graph& graph, core::Point at);
core::Point dragged(const nodes::Graph& graph, const ui::WidgetNode& n, core::Point from, core::Offset d);
core::Point to_graph(const nodes::Graph& graph, core::Point on_board);
std::optional<core::Point> board_to_window(const NodeBoardParts& parts, core::Point on_board);
std::optional<core::Offset> from_board_origin(const NodeBoardParts& parts, const ui::WidgetNode& n, core::Point local);
ui::BoardRectOf window_rects(const NodeBoardParts& parts);
std::optional<core::Point> window_to_graph(const NodeBoardParts& parts, core::Point window);
} // namespace board_coords

// Where each card with a size lies, in graph units: those the graph still has, in id order.
std::map<nodes::NodeId, core::Rect> card_rects(const NodeBoardParts& parts);

// The curve of `edge`'s wire, in `rect_of`'s coordinates: the one a press finds and the one drawn.
// None when an end of it was not placed.
std::optional<nodes::WireCurve> graph_wire_curve(const NodeBoardParts& parts, nodes::EdgeId edge,
                                                 const ui::BoardRectOf& rect_of, float scale);

// A fit or a tidy gives up waiting for the sizes to settle after this many passes: a layout that never
// settles must not keep asking for publishes.
constexpr int fit_waits_limit = 3;

// A tidy asked for starts its glide once the card sizes settle; returns whether it started.
bool tidy_as_asked(nodes::Graph& graph, NodeBoardParts& parts, std::size_t cards, bool stable);
// One frame of a tidy's glide, if one is under way.
void glide_on(nodes::Graph& graph, NodeBoardParts& parts);

// Where dragging node `dragged` to `to` puts it once it snaps to its neighbours and levels its wires.
nodes::Snapped snapped_drag(const NodeBoardParts& parts, nodes::NodeId dragged, core::Point to);

// The probe, while the pointer is still on the board's background and its wire is still there.
const Probe* shown_probe(const NodeBoardParts& parts);

// The cards as they lie over each other: a later node's card covers an earlier one's.
class CardStack {
public:
    CardStack(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of);
    std::optional<nodes::NodeId> front_at(core::Point p) const;
    bool cover(nodes::NodeId id, core::Point p) const;   // a card in front of `id`'s hides `p`

private:
    std::vector<std::pair<nodes::NodeId, core::Rect>> cards_;   // back to front
};

// The port whose dot, not hidden by a card, is within reach of `p` (window coordinates) and that `wanted` takes.
std::optional<nodes::PortRef> dot_near(const NodeBoardParts& parts, core::Point p,
                                       const std::function<bool(nodes::PortRef)>& wanted);
bool any_port(nodes::PortRef);

// How far, in window pixels, a press may be from a link's curve to select it.
constexpr float link_reach = 5.f;
// The diagram's link nearest `p` (in `rect_of`'s coordinates) within link_reach, if any.
// The frames of a diagram's groups where its cards lie in `card_rects` (graph units); none for a plain graph.
std::vector<core::Rect> group_frame_rects(const NodeBoardParts& parts, const std::map<nodes::NodeId, core::Rect>& card_rects);

// A sequence diagram (Diagram::set_sequence) between its heads, in `rect_of`'s coordinates.
struct SequenceShape {
    struct Message { nodes::LinkId link; std::vector<core::Point> path; bool self; };
    struct Note { core::Rect box; std::vector<std::string> lines; };
    struct Frame { core::Rect box; std::string title; std::vector<std::pair<float, std::string>> sections; };   // a section: its y, its title
    std::vector<std::pair<core::Point, core::Point>> lifelines;
    std::vector<Message> messages;
    std::vector<Note> notes;
    std::vector<Frame> frames;   // an outer one before those inside it
};
SequenceShape sequence_shape(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale, const ui::TextMeasurer* measurer);
std::vector<core::Rect> sequence_rects(const SequenceShape& shape);   // what a fit has to show of it
void draw_sequence_back(render::DrawList& dl, const SequenceShape& shape, float scale, const ui::Theme& t);
void draw_sequence_front(render::DrawList& dl, const SequenceShape& shape, float scale, const ui::Theme& t);

// How a link stands out whatever is selected: as its emphasis says, or by its part in a map of dependencies.
nodes::Emphasis own_emphasis(const nodes::Diagram& diagram, const nodes::LinkRecord& l);
render::Color link_color(nodes::Emphasis emphasis, const ui::Theme& t);
// The diagram's legend in the board's lower left corner; none on a board too small for it. A fit keeps its strip,
// legend_strip high, free of cards.
float legend_strip(const NodeBoardParts& parts, core::Size board);
void draw_board_legend(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, const ui::Theme& t);

std::optional<nodes::LinkId> link_at(const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, core::Point p);

void draw_grid(render::DrawList& dl, core::Size extent, const ui::Theme& t, const nodes::BoardView& view);
void draw_wires(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale,
                const ui::Theme& t);
void draw_dots(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of, float scale,
               const ui::Theme& t);
void mark_emphasised_cards(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of,
                           float scale, const ui::Theme& t);
void outline_selected_node(render::DrawList& dl, const NodeBoardParts& parts, const ui::BoardRectOf& rect_of,
                           float scale, const ui::Theme& t);
void draw_guides(render::DrawList& dl, const NodeBoardParts& parts, const ui::Theme& t);
void draw_probe(render::DrawList& dl, const NodeBoardParts& parts, const ui::Theme& t);
void draw_trail(render::DrawList& dl, const NodeBoardParts& parts, nodes::PortRef from, core::Point pointer,
                const ui::Theme& t);

ui::DragRole port_source(NodeBoardParts& parts, nodes::PortRef at);
ui::DragRole port_target(nodes::Graph& graph, nodes::PortRef at);
ui::DragRole dot_drag(NodeBoardParts& parts);
ui::DragRole dot_target(NodeBoardParts& parts);

} // namespace prism::app::node_board_detail
