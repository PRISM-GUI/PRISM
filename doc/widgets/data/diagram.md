# Diagram

A diagram is a read-only board of cards and the links between them: a call graph, a class
diagram, a dependency map. It is the [node board](node-board.md) without the editing. Cards have
no ports, so any number of links leave and enter a card, and they may form cycles. Nothing is
added, removed or wired by hand; your code changes the diagram and the board follows.

It borrows the node board's pan, zoom, fit, grid, card look and tidy glide. A drag on the empty
board pans, Ctrl+wheel or a trackpad pinch zooms, a header drags its card (the move stays until the next tidy).

```cpp
#include <prism/app/model_app.hpp>
#include <prism/nodes/diagram.hpp>

#include <string>

namespace nodes = prism::nodes;
```

## A call graph

Add the cards, then link them. A link runs left to right: from the right edge of the caller to the
left edge of the callee, with an arrowhead at the callee, so a link back to a card on its left
still shows which way it points. When several links meet at one card they arrive spread down its
edge, ordered by the height of the card at their other end. A link from a card to itself, a
recursion, is kept but not drawn; a link naming an unknown card is ignored.

```cpp
struct CallGraph {
    nodes::Diagram calls;
    prism::core::Field<prism::ui::Label<>> status{{.value = "click a function"}};

    CallGraph() {
        const auto main = calls.add({.title = "main", .subtitle = "app.py", .family = "source"});
        const auto parse = calls.add({.title = "parse", .subtitle = "parser.py", .family = "math"});
        const auto walk = calls.add({.title = "walk", .subtitle = "tree.py", .family = "math"});
        const auto emit = calls.add({.title = "emit", .subtitle = "out.py", .family = "display"});
        calls.link(main, parse);
        calls.link(main, emit);
        calls.link(parse, walk);
        calls.link(walk, walk);   // recursion
        calls.link(walk, emit);
        calls.on_click = [this](nodes::CardId id) {
            status.set({.value = "clicked " + calls.card(id).title});
        };
        calls.on_activate = [this](nodes::CardId id) {
            status.set({.value = "opened " + calls.card(id).title});
        };
        calls.tidy();
        calls.request_fit();
    }

    void view(prism::app::ViewBuilder& vb) {
        vb.widget(status);
        vb.diagram(calls);
    }
};
```

## Reference

`nodes::Diagram` (`prism/nodes/diagram.hpp`):

| Call | Does |
|---|---|
| `add(CardOptions)` | adds a card (`title`, `subtitle`, `family`, `tooltip`, `at`) and returns its `CardId`; with no `subtitle` the card is its header only, and `tooltip` shows when the pointer rests on it |
| `link(from, to)` | adds a link; the same pair twice changes nothing |
| `clear()` | removes every card and link |
| `cards()`, `card(id)`, `position(id)` | what is there, and where a card is now |
| `tidy(pinned_column)` | glides the cards to columns, callers left of callees; a card in `pinned_column` keeps that column, relative to the others; cards with no links go to a grid under the drawing |
| `request_fit()` | shows every card at the board's next layout |
| `on_click`, `on_activate` | a click on a card's header; a double click, or Enter on the selected card |

`family` picks the header's colour, as it does for a node: `ui::set_family_color(name, dark, light)` registers one (from Python, `prism.set_family_color(name, "#rrggbb")`), and a family with no colour is grey. Delete removes nothing: a diagram has
no cards the user may remove.
