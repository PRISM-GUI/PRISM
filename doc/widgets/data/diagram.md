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

Add the cards, then link them. A link runs left to right (see [direction](#direction) for top to bottom): from the right edge of the caller to the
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


## A class diagram

The same board draws a design: cards with member lines, grouped, with labelled links whose heads say
*extends*, *owns* or *uses*. This is the diagram an AI agent writes when you ask it to sketch an
architecture; every call below is plain data, so it is easy to generate.

<img src="../../screenshots/diagram_dark.svg" alt="A class diagram of a drawing editor in three groups: Model, Rendering, and Persistence and caching adapters, with labelled links, a flagged card and a muted one, in the dark palette" width="760"/>

The same diagram in the light palette:

<img src="../../screenshots/diagram_light.svg" alt="The same class diagram in the light palette" width="760"/>

The code that draws it:

```cpp
void fill_class_diagram(nodes::Diagram& diagram) {
    using nodes::LinkHead;
    using nodes::LinkStyle;
    diagram.set_direction(nodes::TidyDirection::top_to_bottom);
    const auto model = diagram.add_group("Model");
    const auto render = diagram.add_group("Rendering");
    const auto storage = diagram.add_group("Persistence and caching adapters");

    const auto circle = diagram.add({.title = "Circle", .family = "math", .lines = {"- radius: float"}, .group = model});
    const auto rect = diagram.add({.title = "Rect", .family = "math", .lines = {"- size: Size"}, .group = model});
    const auto shape = diagram.add({.title = "Shape", .subtitle = "abstract", .family = "source",
                                    .lines = {"+ bounds(): Rect", "+ accept(Renderer&)"}, .group = model});
    const auto document = diagram.add({.title = "Document", .family = "source",
                                       .lines = {"- shapes: vector", "+ save()"}, .group = model});

    const auto renderer = diagram.add({.title = "Renderer", .family = "display",
                                       .lines = {"+ visit(Shape&)"}, .group = render});
    const auto legacy = diagram.add({.title = "GdiCanvas", .subtitle = "deprecated", .family = "display",
                                     .emphasis = nodes::Emphasis::muted, .group = render});
    const auto canvas = diagram.add({.title = "Canvas", .family = "display", .lines = {"+ line(), fill()"}, .group = render});

    const auto store = diagram.add({.title = "Store", .family = "source", .lines = {"+ write(bytes)"}, .group = storage});
    const auto exporter = diagram.add({.title = "SvgExporter", .subtitle = "fails on gradients", .family = "display",
                                       .emphasis = nodes::Emphasis::flagged});

    diagram.connect(circle, shape, {.head = LinkHead::triangle});
    diagram.connect(rect, shape, {.head = LinkHead::triangle});
    diagram.connect(document, shape, {.label = "shapes 1..*"});
    diagram.connect(shape, renderer, {.label = "accept()"});
    diagram.connect(renderer, canvas, {.label = "owns", .head = LinkHead::diamond});
    diagram.connect(legacy, canvas, {.head = LinkHead::triangle});
    diagram.connect(document, store, {.label = "save()", .style = LinkStyle::thick});
    diagram.connect(exporter, document, {.label = "maybe", .style = LinkStyle::dashed});
    diagram.tidy();
    diagram.request_fit();
}
```

Show it as any other diagram: `vb.diagram(diagram)`.

## Links: labels, styles and heads

`link(from, to, weight)` draws a plain arrow. `connect(from, to, LinkOptions)` adds a link with a
look, and always adds a new one, even beside one between the same pair; it returns the link's
`LinkId`, or 0 when a card is unknown.

| `LinkOptions` field | Values | Draws |
|---|---|---|
| `label` | any text | a pill on the wire, in the board's colour so it never hides the line for good |
| `style` | `solid`, `dashed`, `thick` | a plain wire, a dashed one (unconfirmed, optional), a heavier one |
| `head` | `arrow`, `triangle`, `diamond`, `open_diamond`, `none` | *uses*, *extends*, *owns*, *has*, no head |
| `emphasis` | `normal`, `flagged`, `muted` | the usual colour, the error colour, a faint one |

`link_options(id)` reads a link back and `links_between(from, to)` lists the ids between two cards.
`set_link_emphasis(id, emphasis)` repaints one link without moving anything.

## Card lines

`CardOptions::lines` shows one label under the subtitle per entry: the members of a class, the
fields of a record. A card with `title` only is just its header.

## Emphasis

`CardOptions::emphasis` (or `set_card_emphasis(id, emphasis)` later) marks a card: `flagged` tints
its header with the theme's error colour, `muted` veils it so it recedes. Use `flagged` for what an
agent or a test found wrong, `muted` for what is deprecated or out of scope. Emphasis is paint only:
no card moves and no tidy runs.

## Groups

`add_group(title, parent)` returns a `GroupId`; give it to `CardOptions::group` and the cards of
that group are framed together under the title. `tidy()` keeps a group together as one block, and a
group may nest in another through `parent`. A group with no cards draws nothing.

A title wider than the cards widens its frame to the right so it is never cut. Tidy does not know
a title's width, so a very long title can run into the block beside it; keep titles short when
blocks sit side by side.

## Direction

`set_direction(TidyDirection::top_to_bottom)` puts callees below their callers at the next `tidy()`,
and links leave a card's bottom edge and enter the target's top edge (`left_to_right` is the
default). Class and dependency diagrams usually read better top to bottom.

## Link clicks

`on_link_click` runs when the pointer presses within a few pixels of a link, on the board's
background (a card's own click goes to `on_click`). The clicked link is drawn in the accent colour
and stays `selected_link()` until a card or the background is clicked, or the diagram is cleared.

```cpp
diagram.on_link_click = [&](nodes::LinkId id) {
    status.set({.value = "link: " + diagram.link_options(id).label});
};
```

## Reference

`nodes::Diagram` (`prism/nodes/diagram.hpp`):

| Call | Does |
|---|---|
| `add(CardOptions)` | adds a card (`title`, `subtitle`, `family`, `tooltip`, `at`, `lines`, `emphasis`, `group`) and returns its `CardId`; with no `subtitle` the card is its header only, and `tooltip` shows when the pointer rests on it |
| `link(from, to, weight)` | adds a plain link; the same pair twice changes nothing |
| `connect(from, to, LinkOptions)` | adds a link with a label, style, head and emphasis; returns its `LinkId` |
| `add_group(title, parent)` | a framed set of cards; see [groups](#groups) |
| `set_card_emphasis`, `set_link_emphasis` | repaint a card or link as flagged or muted |
| `set_direction(dir)` | left to right (default) or top to bottom |
| `on_link_click`, `selected_link()` | a press near a link; the link last clicked |
| `clear()` | removes every card and link |
| `cards()`, `card(id)`, `position(id)` | what is there, and where a card is now |
| `tidy(pinned_column)` | glides the cards to columns, callers left of callees; a card in `pinned_column` keeps that column, relative to the others; cards with no links go to a grid under the drawing |
| `request_fit()` | shows every card at the board's next layout |
| `on_click`, `on_activate` | a click on a card's header; a double click, or Enter on the selected card |

`family` picks the header's colour, as it does for a node: `ui::set_family_color(name, dark, light)` registers one (from Python, `prism.set_family_color(name, "#rrggbb")`), and a family with no colour is grey. Delete removes nothing: a diagram has
no cards the user may remove.
