#pragma once

#include <prism/core/types.hpp>
#include <prism/nodes/graph.hpp>
#include <prism/nodes/tidy.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace prism::nodes {

using CardId = std::uint32_t;

struct CardOptions {
    std::string title{};
    std::string subtitle{};
    std::string family{};   // picks the header's colour, as a node's family does
    core::Point at{};     // where the card starts; moving it by hand or tidy changes position(), not this
    std::string tooltip{};   // a resting pointer on the card shows it; empty: none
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
    // `from` calls, uses, extends... `to`: the link runs from the right edge of `from` to the left
    // edge of `to`, with an arrowhead at `to`, so a link back to a card on its left shows its
    // direction. It is drawn thicker as its weight grows. Linking the same pair again sets its
    // weight (one link, not two); a weight under 1 is 1. A self-link is kept but not drawn; a
    // link with an unknown card is ignored.
    void link(CardId from, CardId to, int weight = 1);
    // The weight of the link from `from` to `to`, 0 when there is none (or it runs the other way).
    int weight(CardId from, CardId to) const;
    void clear();
    std::vector<CardId> cards() const;
    // An unknown id (never added, or cleared) throws std::out_of_range, here and in position().
    const CardOptions& card(CardId id) const { return cards_.at(id); }
    // Where the card is now (hand moves and tidy included).
    core::Point position(CardId id) const { return graph_.position(id); }

    // Glides the cards to a layered drawing (tidy_layout) at the board's next layout. A card in
    // `pinned_column` keeps that column relative to the others: its callers land to its left.
    void tidy(std::map<CardId, int> pinned_column = {});
    void request_fit() { graph_.request_fit(); }

    std::function<void(CardId)> on_click, on_activate;   // activate: a double click, or Enter on the selected card

private:
    friend struct DiagramBoard;   // the node board's view of it (src/app/node_board_parts.hpp)

    Graph& graph() { return graph_; }
    const std::vector<TidyLink>& links() const { return links_; }
    std::map<CardId, core::Point> tidy_places(const std::map<CardId, core::Size>& sizes) const;
    void pressed(CardId id, int clicks) const;
    void activate(CardId id) const;

    Graph graph_;
    std::map<CardId, CardOptions> cards_;
    std::vector<TidyLink> links_;
    std::map<CardId, int> pinned_;
};

} // namespace prism::nodes
