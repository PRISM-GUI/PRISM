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
edge, ordered by the height of the card at their other end. A link that would cross another card
goes round it, through the nearest gap of that card's column, and its label keeps off the card,
so a link never seems to pass through a card it does not join. This holds after a card is moved
by hand too: the route is worked out each time the board is drawn. A link that goes back, to a card on
its left or in its own column, runs along a lane under the cards instead (on their right when top to bottom), and
loops within loops take lanes side by side. A `link()` from a card to itself, a
recursion, is kept but not drawn, while a `connect()` draws it as a small loop; a link naming an unknown card is ignored.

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

<img src="../../screenshots/diagram_dark.svg" alt="A class diagram of a drawing editor: an Editor core group framing the Model, Rendering and Persistence and caching adapters groups, with labelled links, a flagged card and a muted one, in the dark palette" width="760"/>

The same diagram in the light palette:

<img src="../../screenshots/diagram_light.svg" alt="The same class diagram in the light palette" width="760"/>

The code that draws it:

```{literalinclude} ../../../examples/showcase/class_diagram.hpp
:language: cpp
:start-at: inline void fill_class_diagram
```

Show it as any other diagram: `vb.diagram(diagram)`.

A board fills the space it is given. In a scroll area there is none to fill: say its height,
`vb.diagram(diagram).min_size(Height{300})` (Python: `vb.diagram(d, height=300)`); `vb.node_board(graph)` takes it too.

## Links: labels, styles and heads

`link(from, to, weight)` draws a plain arrow. `connect(from, to, LinkOptions)` adds a link with a
look, and always adds a new one, even beside one between the same pair; it returns the link's
`LinkId`, or 0 when a card is unknown.

| `LinkOptions` field | Values | Draws |
|---|---|---|
| `label` | any text | a pill on the wire in the card colour, opaque, so the text stays legible; click it to select the link |
| `style` | `solid`, `dashed`, `thick` | a plain wire, a dashed one (unconfirmed, optional), a heavier one |
| `head` | `arrow`, `triangle`, `diamond`, `open_diamond`, `none` | *uses*, *extends*, *owns*, *has*, no head |
| | `open`, `cross` | a message nobody waits for, one that is lost |
| `both_ways` | `true` | a head at each end |
| `from_group`, `to_group` | an `add_group()` id | the link leaves, or enters, the frame of the group that holds its card: an arrow of the whole group |
| `emphasis` | `normal`, `flagged`, `muted` | the usual colour, the error colour, a faint one |

A label stands beside its own link, half way. When a card, another label or another link's wire is already there, it
slides along the link to the first free place, so two labels do not cover each other where links cross. A group's title
is kept clear too. Three labelled links or more between the same two cards go apart half way, to leave each label its room.

`link_options(id)` reads a link back and `links_between(from, to)` lists the ids between two cards.
`set_link_emphasis(id, emphasis)` repaints one link without moving anything.

## Card lines

`CardOptions::lines` shows one label under the subtitle per entry: the members of a class, the
fields of a record. A card with `title` only is just its header.

## Shapes

`CardOptions::shape` tells the steps of an algorithm apart at a glance:

| Shape | Draws | For |
|---|---|---|
| `card` | a card with its header | the default |
| `decision` | sides that point outwards | a question: its links are the answers |
| `store` | a cylinder's rim | a table, a file, a queue |
| `terminal` | round ends | where something starts or ends |

In Python, `diagram.add(title="ready?", shape="decision")`.

## Emphasis

`CardOptions::emphasis` (or `set_card_emphasis(id, emphasis)` later) marks a card: `flagged` tints
its header with the theme's error colour, `muted` veils it so it recedes. Use `flagged` for what an
agent or a test found wrong, `muted` for what is deprecated or out of scope. Emphasis is paint only:
no card moves and no tidy runs.

## Legend

`set_legend` says in the reader's words what the colours mean, in the board's lower left corner:

```cpp
diagram.set_legend({.links = {{nodes::Emphasis::normal, "found in the code"}, {nodes::Emphasis::flagged, "not found"}},
                    .families = {{"function", "functions"}, {"class", "classes"}}});
```

```python
diagram.set_legend([("normal", "found in the code"), ("flagged", "not found")], [("function", "functions")])
```

Only what the diagram shows is listed: with no flagged link or card, its line is not there. A fit keeps the cards clear of
the legend. A board too small for it has none. Pictures (`png`, `svg`) have it under the cards.

## What uses what

`set_dependencies(true)` is for a map of modules, folders or packages, where the links' weights say how much one uses
another. Three things change:

- `tidy()` cuts a circle at its lightest links. The base that everything uses goes last, however the cards were added.
- A link that others imply is faint: `app` uses `ui`, `ui` uses `core`, so `app` to `core` tells little.
- A link that closes a circle is in the error colour.

`link_roles()` says which is which. A link's own emphasis, when it has one, wins. In every diagram, selecting a card
makes the links it has no part in faint; there, its implied links show in full.

## Groups

`add_group(title, parent)` returns a `GroupId`; give it to `CardOptions::group` and the cards of
that group are framed together under the title. `tidy()` keeps a group together as one block, and a
group may nest in another through `parent`. A group with no cards draws nothing.

`add_group(title, parent, TidyDirection::left_to_right)` gives a group its own direction: what is directly
inside runs that way, and so do the links between its cards. Without one, a group runs as what holds it.
A row of steps in a top-to-bottom diagram is a left-to-right group.

Nested groups are drawn as nested frames: the inner frame lies inside the outer one, below its title.

A title wider than the cards widens its frame to the right so it is never cut. Tidy does not know
a title's width, so a very long title can run into the block beside it; keep titles short when
blocks sit side by side.

## Direction

`set_direction(TidyDirection::top_to_bottom)` puts callees below their callers at the next `tidy()`,
and links leave a card's bottom edge and enter the target's top edge (`left_to_right` is the
default). Class and dependency diagrams usually read better top to bottom.

## Ranks

`tidy()` puts a card one rank (a column, or a row from top to bottom) after the last card that links to it.
Two options of `connect` move it:

- `LinkOptions::span`: the target goes at least that many ranks after the source. With it, two cards at
  different depths come to one rank.
- `LinkStyle::hidden`: a link that is not drawn, and that a click does not find. It only puts its target after its source.

## Sequence diagrams

`set_sequence(true)` draws who says what to whom, in order. The cards become the heads, in the order you
added them, with a lifeline under each. Every `connect()` is a message on a row of its own, from the top down;
a message from a card to itself loops back beside its lifeline.

```cpp
nodes::Diagram login;
login.set_sequence(true);
const auto user = login.add({.title = "User"});
const auto app = login.add({.title = "App"});
const auto store = login.add({.title = "Store"});
login.connect(user, app, {.label = "name, password"});
login.connect(app, store, {.label = "find the user"});
login.open_frame("alt found");
login.connect(app, user, {.label = "welcome", .style = nodes::LinkStyle::dashed});
login.add_section("else");
login.add_note("Never say which\nof the two is wrong", user, app);
login.connect(app, user, {.label = "try again", .style = nodes::LinkStyle::dashed});
login.close_frame();
login.tidy();
login.request_fit();
```

`tidy()` puts the heads far enough apart for the labels between them. Messages are links like the others:
they have the same looks, and a click selects them. The direction and the plain links of `link()` do not count.

## Link clicks and the selection

`on_link_click` runs when the pointer presses within a few pixels of a link, or on a link's label,
on the board's background (a card's own click goes to `on_click`). The clicked link is drawn in
the accent colour.

The diagram keeps one selection, a card or a link. `selected_card()` and `selected_link()` read
it: a click on a card selects the card, a click on a link selects the link, and a click on the
background clears both. The background click calls neither `on_click` nor `on_link_click`, so read
the selection (or poll it) to know it was cleared. `clear()` clears it too. `select(id)` selects a card from
the program, as when a search finds it: `on_click` does not run.

```cpp
diagram.on_link_click = [&](nodes::LinkId id) {
    status.set({.value = "link: " + diagram.link_options(id).label});
};
```

## Reference

`nodes::Diagram` (`prism/nodes/diagram.hpp`):

| Call | Does |
|---|---|
| `add(CardOptions)` | adds a card (`title`, `subtitle`, `family`, `tooltip`, `at`, `lines`, `emphasis`, `group`, `shape`) and returns its `CardId`; with no `subtitle` the card is its header only, and `tooltip` shows when the pointer rests on it |
| `link(from, to, weight)` | adds a plain link; the same pair again only sets its weight |
| `connect(from, to, LinkOptions)` | adds a link with a label, style, head and emphasis; returns its `LinkId` |
| `add_group(title, parent)` | a framed set of cards; see [groups](#groups) |
| `set_card_emphasis`, `set_link_emphasis` | repaint a card or link as flagged or muted |
| `set_direction(dir)` | left to right (default) or top to bottom |
| `set_sequence(on)` | a [sequence diagram](#sequence-diagrams) |
| `add_note(text, from, to, side)` | there, a note over lifelines, or `NoteSide::left` or `right` of one |
| `open_frame(title)`, `add_section(title)`, `close_frame()` | there, a frame round the steps between: a loop, an alternative and its other cases |
| `on_link_click`, `selected_link()`, `selected_card()` | a press near a link or on a label; the link last clicked; the card last clicked |
| `select(id)` | selects a card as a click would, without calling `on_click` |
| `set_legend(Legend)` | what the colours mean; see [legend](#legend) |
| `clear()` | removes every card and link; the legend stays |
| `copy_from(diagram)` | becomes a copy of it, for another board |
| `cards()`, `card(id)`, `position(id)` | what is there, and where a card is now |
| `tidy(pinned_column)` | glides the cards to columns, callers left of callees; a card in `pinned_column` keeps that column, relative to the others; cards with no links go to a grid under the drawing |
| `request_fit()` | shows every card at the board's next layout, and again as the board's size changes until the user moves or zooms the view |
| `fitted_size()`, `view()` | what the last fit showed, at natural size; the board's zoom and pan now |
| `on_click`, `on_activate` | a click on a card's header; a double click, or Enter on the selected card |

`family` picks the header's colour, as it does for a node: `ui::set_family_color(name, dark, light)` registers one (from Python, `prism.set_family_color(name, "#rrggbb")`), and a family with no colour is grey. Delete removes nothing: a diagram has
no cards the user may remove.
