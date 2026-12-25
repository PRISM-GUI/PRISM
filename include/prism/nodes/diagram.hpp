#pragma once

#include <prism/core/types.hpp>
#include <prism/nodes/dependency_order.hpp>
#include <prism/nodes/graph.hpp>
#include <prism/nodes/sequence.hpp>
#include <prism/nodes/tidy.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace prism::nodes {

using CardId = std::uint32_t;

using CardShape = ui::NodeShape;   // card, decision, store, terminal
enum class Emphasis { normal, flagged, muted };   // flagged: in the theme's error colour; muted: faint

// What the colours of a diagram mean, in the reader's words: the links' by their emphasis, the cards' by their
// family. Drawn in the board's corner; only what the diagram shows is listed.
struct Legend {
    std::vector<std::pair<Emphasis, std::string>> links{};
    std::vector<std::pair<std::string, std::string>> families{};
    bool operator==(const Legend&) const = default;
};

struct CardOptions {
    std::string title{};
    std::string subtitle{};
    std::string family{};   // picks the header's colour, as a node's family does
    core::Point at{};     // where the card starts; moving it by hand or tidy changes position(), not this
    std::string tooltip{};   // a resting pointer on the card shows it; empty: none
    std::vector<std::string> lines{};   // shown under the subtitle, one label each
    Emphasis emphasis = Emphasis::normal;
    GroupId group = 0;   // the group it belongs to (add_group); 0, or an unknown id: none
    CardShape shape = CardShape::card;
    bool title_only() const { return subtitle.empty() && lines.empty(); }
};

using LinkId = std::uint32_t;
using LabelSize = std::function<core::Size(const std::string&)>;   // of a link's label as the board draws it, unzoomed
enum class LinkStyle { solid, dashed, thick, hidden };   // hidden: not drawn nor clicked, tidy alone counts it
// uses, extends, owns, has; none; open: a message nobody waits for; cross: one that is lost
enum class LinkHead { arrow, triangle, diamond, open_diamond, none, open, cross };
struct LinkOptions {
    std::string label{};
    LinkStyle style = LinkStyle::solid;
    LinkHead head = LinkHead::arrow;
    int span = 1;   // tidy puts the target at least this many columns (rows, top to bottom) after the source
    Emphasis emphasis = Emphasis::normal;
    bool both_ways = false;   // a head at each end
    // The link leaves (enters) the frame of this group rather than its card, which the group must hold, and not the
    // card at the other end; ignored otherwise. tidy goes by the cards.
    GroupId from_group = 0, to_group = 0;
    bool operator==(const LinkOptions&) const = default;
};

struct GroupRecord {
    std::string title;
    GroupId parent;
    std::optional<TidyDirection> direction{};   // nothing: as its parent's, or the diagram's
};

// One link of a Diagram. `by_link`: made by link() (at most one per pair), not connect().
struct LinkRecord {
    LinkId id;
    CardId from, to;
    int weight;
    LinkOptions opt;
    bool by_link;
    bool operator==(const LinkRecord&) const = default;
};

// A read-only board (vb.diagram): cards and the links between them, as a call graph or a class
// diagram shows them. Unlike a Graph there are no ports: any number of links leave and enter a
// card, they may form cycles, and nothing is added, removed or wired by hand. The board's pan,
// zoom, fit, grid, card look and tidy glide are the node board's own: a Diagram keeps its cards
// in a Graph (without ports) for exactly that.
class Diagram {
public:
    Diagram();
    ~Diagram();
    Diagram(const Diagram&) = delete;
    Diagram& operator=(const Diagram&) = delete;

    CardId add(CardOptions);
    // A framed set of cards, titled, that tidy keeps together as one block. `parent`: a group it
    // nests in (0, or an unknown id: top level). A group with no cards draws nothing and takes no room.
    // (The painter relies on a parent's id being lower than its child's: ids count up.)
    // `direction`: the way tidy lays out what is directly inside; without it, as what holds the group.
    GroupId add_group(std::string title, GroupId parent = 0, std::optional<TidyDirection> direction = {});
    // `from` calls, uses, extends... `to`: the link runs from the right edge of `from` to the left
    // edge of `to`, with an arrowhead at `to`, so a link back to a card on its left shows its
    // direction. It is drawn thicker as its weight grows. Linking the same pair again sets its
    // weight (one link made by link(), not two); a weight under 1 is 1. A self-link is kept but not drawn; a
    // link with an unknown card is ignored.
    void link(CardId from, CardId to, int weight = 1);
    // Always adds a new link, even beside one of the same pair (link() never merges with it);
    // returns its id, or 0 (and no link) when a card is unknown.
    LinkId connect(CardId from, CardId to, LinkOptions = {});
    // An unknown id throws std::out_of_range.
    const LinkOptions& link_options(LinkId id) const;
    // The links from `from` to `to` (both kinds), in the order they were made.
    std::vector<LinkId> links_between(CardId from, CardId to) const;
    // The weight of the link from `from` to `to` that link() made (else the first one connect()
    // made), 0 when there is none (or it runs the other way).
    int weight(CardId from, CardId to) const;
    // Repaint only: no card moves and no tidy runs. An unknown id is ignored.
    void set_card_emphasis(CardId, Emphasis);
    void set_link_emphasis(LinkId, Emphasis);
    void clear();
    // `from`'s cards where they are now, its groups, links and steps, in place of this one's: another
    // board of the same diagram, whose zoom and pan are its own. A tidy() that `from` waits for is asked here
    // too. The callbacks stay as they are.
    void copy_from(const Diagram& from);
    std::vector<CardId> cards() const;
    // An unknown id (never added, or cleared) throws std::out_of_range, here and in position().
    const CardOptions& card(CardId id) const { return cards_.at(id); }
    // Where the card is now (hand moves and tidy included).
    core::Point position(CardId id) const { return graph_.position(id); }

    void set_legend(Legend legend);
    const Legend& legend() const { return legend_; }

    // Glides the cards to a layered drawing (tidy_layout) at the board's next layout. A card in
    // `pinned_column` keeps that column relative to the others: its callers land to its left.
    void tidy(std::map<CardId, int> pinned_column = {});
    void request_fit() { graph_.request_fit(); }
    // The extent of the cards and group frames the last fit showed, at natural size; and the board's
    // zoom and pan now.
    core::Size fitted_size() const { return graph_.fitted_size(); }
    BoardView view() const { return graph_.view(); }
    // top_to_bottom: the next tidy() puts callees below their callers, and links leave a card's
    // bottom edge and enter the target's top edge (repainted now, cards move at the next tidy).
    void set_direction(TidyDirection);
    TidyDirection direction() const { return direction_; }

    // A map of what uses what: tidy() cuts a circle at its lightest links, so that the heavy ones all run
    // forward. A link that others imply (a uses b, b uses c, a uses c) is faint, one that closes a circle is in
    // the error colour, unless its own emphasis says otherwise.
    void set_dependencies(bool on);
    bool dependencies() const { return dependencies_; }
    // By link; empty when set_dependencies is off.
    const std::map<LinkId, LinkRole>& link_roles() const;

    // A sequence diagram: the cards are its heads, in the order they were added, with a lifeline
    // under each; the links made by connect(), self-links too, are its messages, one row each in
    // that order, and what follows goes between them. The direction does not count. A tidy() places the heads.
    void set_sequence(bool on);
    bool sequence() const { return sequence_; }
    // Over the lifelines from `from` to `to`, or beside one (`from` == `to`); "\n" ends a line.
    void add_note(std::string text, CardId from, CardId to, NoteSide side = NoteSide::over);
    // A frame round the steps until close_frame() (a loop, say); it may hold others. A section cuts
    // the innermost one in two (an alternative's "else"). A frame never closed runs to the end.
    void open_frame(std::string title);
    void add_section(std::string title);
    void close_frame();

    // The card last clicked, outlined, its links in full and the others faint, until a link or the background is clicked or the diagram is
    // cleared; nullopt when none. At most one of selected_card() and selected_link() is set.
    std::optional<CardId> selected_card() const { return selected_card_; }
    // As if the card had been clicked, without on_click; an unknown id does nothing.
    void select(CardId);
    // The link last clicked, drawn in the accent colour until a card or the background is clicked
    // or the diagram is cleared.
    std::optional<LinkId> selected_link() const { return selected_; }

    std::function<void(CardId)> on_click, on_activate;   // activate: a double click, or Enter on the selected card
    std::function<void(LinkId)> on_link_click;   // a press within a few pixels of a link, on the board's background

private:
    friend struct DiagramBoard;   // the node board's view of it (src/app/node_board_parts.hpp)

    Graph& graph() { return graph_; }
    const std::vector<LinkRecord>& links() const { return links_; }
    const std::map<GroupId, GroupRecord>& groups() const { return groups_; }
    // The way the innermost group that holds both cards runs: the edges their links leave and enter.
    TidyDirection direction_between(CardId from, CardId to) const;
    std::vector<GroupId> groups_around(CardId id) const;   // innermost first
    std::vector<TidyLink> tidy_links(const LabelSize& label_size) const;
    std::map<CardId, core::Point> tidy_places(const std::map<CardId, core::Size>& sizes, const LabelSize& label_size) const;
    void add_step(SequenceStep step);
    void changed();   // drawn again, its links routed again
    void pressed(CardId id, int clicks) const;
    void activate(CardId id) const;
    void link_pressed(LinkId id) const;

    Graph graph_;
    std::map<CardId, CardOptions> cards_;
    std::vector<LinkRecord> links_;
    std::map<GroupId, GroupRecord> groups_;
    bool dependencies_ = false;
    mutable std::optional<std::map<LinkId, LinkRole>> roles_;   // of the links as they are; nothing: not worked out yet
    std::vector<SequenceStep> steps_;   // what a sequence diagram shows, top to bottom
    bool sequence_ = false;
    LinkId next_link_ = 1;
    std::uint64_t revision_ = 0;
    std::optional<LinkId> selected_;
    std::optional<CardId> selected_card_;
    std::map<CardId, int> pinned_;
    Legend legend_;
    TidyDirection direction_ = TidyDirection::left_to_right;
};

} // namespace prism::nodes
