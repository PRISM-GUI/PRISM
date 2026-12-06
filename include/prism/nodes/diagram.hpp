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
    // `from` calls, uses, extends... `to`: the link is drawn from the right edge of one card to the
    // left edge of the other. Linking the same pair again changes nothing; a self-link is kept
    // but not drawn; a link to a card that is not there is not drawn.
    void link(CardId from, CardId to);
    void clear();
    std::vector<CardId> cards() const;
    const CardOptions& card(CardId id) const { return cards_.at(id); }
    // Where the card is now (hand moves and tidy included).
    core::Point position(CardId id) const { return graph_.position(id); }

    // Glides the cards to a layered drawing (tidy_layout) at the board's next layout. A card in
    // `pinned_column` keeps that column relative to the others: its callers land to its left.
    void tidy(std::map<CardId, int> pinned_column = {});
    void request_fit() { graph_.request_fit(); }

    std::function<void(CardId)> on_click, on_activate;   // activate: a double click, or Enter on the selected card

    // For the board that draws it.
    Graph& graph() { return graph_; }
    const Graph& graph() const { return graph_; }
    const std::vector<TidyLink>& links() const { return links_; }
    std::map<CardId, core::Point> tidy_places(const std::map<CardId, core::Size>& sizes) const;
    void pressed(CardId id, int clicks) const;
    void activate(CardId id) const;

private:
    Graph graph_;
    std::map<CardId, CardOptions> cards_;
    std::vector<TidyLink> links_;
    std::map<CardId, int> pinned_;
};

} // namespace prism::nodes
