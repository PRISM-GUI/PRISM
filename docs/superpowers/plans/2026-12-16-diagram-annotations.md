# Diagram annotations Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give `nodes::Diagram` what a design diagram needs: several labelled, styled links per card pair, link selection, card body lines, an ok/flagged/muted look, titled groups and a top-to-bottom layout.

**Architecture:** `Diagram` keeps its links as records (`connect()` → `LinkId`) beside today's one-per-pair `link()`. The board's painter draws styles, heads, labels, emphasis and group frames; tidy gains groups (each laid out as a block, innermost first) and a transpose for top-to-bottom. The Python handle `prism.Diagram` exposes all of it.

**Tech Stack:** C++26, Meson, doctest; nanobind for `python/src/diagram_bound.hpp`; pytest.

**Spec:** `/home/jeandet/Documents/prog/candide/docs/superpowers/specs/2026-12-16-agent-diagrams-design.md` (section "The look" and "PRISM needs"). This plan is part 1 of 2; the Candide plan follows once the screenshots of Task 8 are approved.

## Global Constraints

- The look is PRISM's: same cards, wires and tidy as today, colours from `ui::Theme` (no new hard-coded colours). The user finds Mermaid's look ugly: judge on screenshots.
- Broken/unconfirmed must never look like checked: `Emphasis::flagged` uses `theme.error`, `Emphasis::muted` uses `theme.text_muted` at reduced alpha.
- `link(from, to, weight)` and `weight(from, to)` keep their exact meaning (one link per pair, the module map and symbol graph rely on it).
- A deliberate cut gets a `simplify:` comment naming the ceiling and the upgrade path.
- Builds and tests on Coder workspace `prism`, one `ninja`/`meson test` at a time, foreground. Before pushing: `-O3 -Werror` on touched `.cpp`, the no-reflection and clang/libc++ syntax checks (`~/syncheck.py`).
- Commits on `main`, explicit pathspecs, ending `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Never push without the user's go.

## Review Focus

1. Two links between the same pair, opposite or parallel: both drawn, apart, each clickable separately (Task 1 and Task 4 tests).
2. A label on a short link between adjacent cards: the label must not sit under a card (Task 2 test: label rect does not intersect either card).
3. `clear()` and rebuilding inside `on_link_click`: no use of a gone link (Task 4 test, as the card callbacks' tests do).
4. A card in a group linked to a card outside it, and an empty group: tidy ends, the frame encloses its members only, an empty group draws nothing (Task 6 tests).
5. Top-to-bottom with a cycle and a pinned card: tidy ends, a link still has its arrowhead at the target (Task 7 test).

---

### Task 1: Links as records

**Files:**
- Modify: `include/prism/nodes/diagram.hpp`, `src/nodes/diagram.cpp`, `src/app/node_board_parts.hpp`, `src/app/node_board_paint.cpp` (`link_ends`)
- Test: `tests/test_diagram.cpp`

**Interfaces:**
- Produces:
  ```cpp
  using LinkId = std::uint32_t;
  enum class LinkStyle { solid, dashed, thick };
  enum class LinkHead { arrow, triangle, diamond, open_diamond, none };   // uses, extends, owns, has
  enum class Emphasis { normal, flagged, muted };
  struct LinkOptions { std::string label{}; LinkStyle style = LinkStyle::solid;
                       LinkHead head = LinkHead::arrow; Emphasis emphasis = Emphasis::normal; };
  LinkId Diagram::connect(CardId from, CardId to, LinkOptions = {});   // always a new link; unknown card -> 0 (no link)
  const LinkOptions& Diagram::link_options(LinkId) const;              // unknown id: std::out_of_range
  std::vector<LinkId> Diagram::links_between(CardId from, CardId to) const;   // in connect order
  ```
  Internally a link record is `{LinkId id; CardId from, to; int weight; LinkOptions opt;}`; `link()` finds/sets the first record of the pair made by `link()` (a record from `connect()` is never merged). `TidyLink` stays what tidy sees.

- [ ] **Step 1: Write the failing tests** in `tests/test_diagram.cpp`:
  - `"connect adds a new link each time, even for the same pair"`: two `connect(a, b)` and one `connect(b, a)` → `links_between(a, b).size() == 2`, `links_between(b, a).size() == 1`, ids distinct and non-zero; `connect(a, 999) == 0`.
  - `"link keeps one link per pair beside connected ones"`: `connect(a, b, {.label = "x"})`, then `link(a, b, 3)` twice → `weight(a, b) == 3` and `links_between(a, b).size() == 2`.
  - `"parallel links draw as separate wires that do not overlap"`: two `connect(a, b)` → 2 `Polyline`s whose middle points differ by more than 4 px.
- [ ] **Step 2: Run** `meson test -C builddir diagram --print-errorlogs` → FAIL (no `connect`).
- [ ] **Step 3: Implement.** `link_ends` spreads parallel links of one pair like several links entering one edge (reuse `spread`).
- [ ] **Step 4: Run** the same → PASS, and `meson test -C builddir node_board node_tidy` still PASS.
- [ ] **Step 5: Commit** `feat(nodes): diagram links as records, several per card pair`.

### Task 2: Link styles, heads and labels

**Files:**
- Modify: `src/app/node_board_paint.cpp` (`draw_links`, `arrowhead`), `src/app/node_board_parts.hpp`
- Test: `tests/test_diagram.cpp`

**Interfaces:**
- Consumes: Task 1's `LinkOptions`.
- Produces: painting only. Dashed = the curve split into dashes (`simplify:` the DrawList has no dash primitive; one polyline per dash, 6 px on / 4 px off at scale 1). Thick = `link_width(weight) * 2`. `triangle` and `open_diamond` heads are outlines filled with the board's background; `diamond` filled; `none` draws no head. A label is text on a pill of `theme.surface`-like background at the curve's middle, offset off the wire.

- [ ] **Step 1: Write the failing tests:**
  - `"a dashed link draws as several short polylines"`: one dashed `connect` → more than 3 `Polyline`s, each shorter than 12 px.
  - `"a triangle head draws an outline whose tip is the target end"`; `"a none head draws no polygon"`.
  - `"a label draws its text near the middle of its wire, clear of both cards"`: text command with the label's string; its rect does not intersect either card's rect (adjacent cards 120 px apart).
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `diagram` → PASS.
- [ ] **Step 5: Commit** `feat(nodes): diagram link styles, heads and labels`.

### Task 3: Card body lines and emphasis

**Files:**
- Modify: `include/prism/nodes/diagram.hpp` (`CardOptions`), `src/nodes/diagram.cpp` (`CardBody`), `src/app/node_board_paint.cpp`
- Test: `tests/test_diagram.cpp`

**Interfaces:**
- Produces: `CardOptions::lines` (`std::vector<std::string>`, shown under the subtitle, one label each, monospace not required), `CardOptions::emphasis` (`Emphasis`), `void Diagram::set_card_emphasis(CardId, Emphasis)`, `void Diagram::set_link_emphasis(LinkId, Emphasis)` (unknown ids ignored; a change requests a repaint, not a tidy). Flagged card: header tinted with `theme.error`; flagged link: `theme.error`; muted card or link: drawn at about 45 % alpha.

- [ ] **Step 1: Write the failing tests:**
  - `"a card's lines show under its subtitle and make it taller"`.
  - `"a flagged link draws in the theme's error colour; a muted one fainter than a normal one"`.
  - `"set_card_emphasis repaints without moving cards"`: positions equal before and after.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `diagram` → PASS.
- [ ] **Step 5: Commit** `feat(nodes): diagram card lines and emphasis`.

### Task 4: Link selection

**Files:**
- Modify: `include/prism/nodes/diagram.hpp`, `src/nodes/diagram.cpp`, `src/app/node_board.cpp` (press handling), `src/app/node_board_parts.hpp`, `src/app/node_board_paint.cpp`
- Test: `tests/test_diagram.cpp`

**Interfaces:**
- Produces: `std::function<void(LinkId)> Diagram::on_link_click;` A press within 5 px (window units) of a link's curve, on the board background, selects that link (drawn with `theme.accent`, the selected card's outline cleared) and calls `on_link_click` with a copied callback; the nearest link wins. `std::optional<LinkId> Diagram::selected_link() const`. Links made by `link()` are clickable too.

- [ ] **Step 1: Write the failing tests:**
  - `"a click on a wire calls on_link_click with its id"`; `"of two parallel links the click picks the one under the pointer"`.
  - `"a click on the background away from wires selects no link and still pans"`.
  - `"clear inside on_link_click does not touch the gone link"`.
- [ ] **Step 2: Run** → FAIL.
- [ ] **Step 3: Implement** (hit-test the same flattened curves `draw_links` uses; keep one helper for both).
- [ ] **Step 4: Run** `diagram node_board` → PASS.
- [ ] **Step 5: Commit** `feat(nodes): a diagram link can be clicked and selected`.

### Task 5: Top-to-bottom direction

**Files:**
- Modify: `include/prism/nodes/tidy.hpp`, `src/nodes/tidy.cpp`, `include/prism/nodes/diagram.hpp`, `src/nodes/diagram.cpp`, `src/app/node_board_paint.cpp` (`link_ends`)
- Test: `tests/test_node_tidy.cpp`, `tests/test_diagram.cpp`

**Interfaces:**
- Produces: `enum class TidyDirection { left_to_right, top_to_bottom };` `TidyInput::direction` (default `left_to_right`); `void Diagram::set_direction(TidyDirection)` (then the next `tidy()` uses it). Top-to-bottom is the transpose: swap each size's width/height, lay out, swap each place's x/y. Links then leave a card's bottom edge and enter the target's top edge.

- [ ] **Step 1: Write the failing tests:**
  - tidy: `"top_to_bottom puts a callee below its caller"`; `"top_to_bottom with a cycle and a pin ends"`.
  - diagram: `"in top_to_bottom a link leaves the bottom edge and its arrowhead tip is on the target's top edge"`.
- [ ] **Step 2: Run** `node_tidy diagram` → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → PASS.
- [ ] **Step 5: Commit** `feat(nodes): tidy and the diagram lay out top to bottom`.

### Task 6: Groups

**Files:**
- Modify: `include/prism/nodes/tidy.hpp`, `src/nodes/tidy.cpp`, `include/prism/nodes/diagram.hpp`, `src/nodes/diagram.cpp`, `src/app/node_board_paint.cpp`
- Test: `tests/test_node_tidy.cpp`, `tests/test_diagram.cpp`

**Interfaces:**
- Produces: `using GroupId = std::uint32_t;` `GroupId Diagram::add_group(std::string title, GroupId parent = 0);` `CardOptions::group` (`GroupId`, 0 = none). `TidyInput::group_of` (`std::map<NodeId, GroupId>`) and `TidyInput::parent_of` (`std::map<GroupId, GroupId>`). Layout (`simplify:` blocks, no crossing minimisation across groups; upgrade path: a compound-graph layout): innermost groups first, each laid out alone from its members (cards and child blocks as sized nodes, links lifted to the member level), giving a block; then the parent level the same way; places are composed back to cards. A frame is painted from the members' current rects (so a hand move stretches it): padding 16 px, a title band in the theme's muted text, nested frames inside their parent. An empty group draws nothing.

- [ ] **Step 1: Write the failing tests:**
  - tidy: `"the cards of a group lie together, no outsider inside their bounding box"` (5 cards, 2 in a group, links across); `"a nested group's block lies inside its parent's"`; `"a link from a grouped card to an outside one still orders columns"`.
  - diagram: `"a group draws a frame around its cards with its title"`; `"an empty group draws nothing"`.
- [ ] **Step 2: Run** `node_tidy diagram` → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → PASS, and `node_board` still PASS.
- [ ] **Step 5: Commit** `feat(nodes): diagram groups, laid out as blocks and framed`.

### Task 7: Python handle

**Files:**
- Modify: `python/src/diagram_bound.hpp`, `python/prism/__init__.py` (if names are re-exported there), `doc/integrations/python-reference.md`
- Test: `python/tests/test_prism_python.py`

**Interfaces:**
- Consumes: Tasks 1-6.
- Produces on `prism.Diagram`: `add(title, subtitle="", family="", at=(0,0), tooltip="", lines=[], group=0, emphasis="normal") -> int`; `connect(from_, to, label="", style="solid", head="arrow", emphasis="normal") -> int`; `links_between(from_, to) -> list[int]`; `set_card_emphasis(id, emphasis)`; `set_link_emphasis(id, emphasis)`; `add_group(title, parent=0) -> int`; `set_direction("left_to_right" | "top_to_bottom")`; `on_link_click(callable)`. Strings for the enums; an unknown string raises `ValueError` naming the allowed values. `on_link_click` is visited/cleared in `traverse`/`clear` like the other callbacks.

- [ ] **Step 1: Write the failing tests:** `test_diagram_connect_and_links_between`, `test_diagram_unknown_style_raises_value_error`, `test_diagram_link_click_reaches_python` (headless, a click on the wire's middle), `test_diagram_groups_and_direction`.
- [ ] **Step 2: Run** `meson test -C builddir python_bindings --print-errorlogs` → FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → PASS.
- [ ] **Step 5: Commit** `feat(python): prism.Diagram links, groups, emphasis and direction`.

### Task 8: Showcase, docs and screenshots

**Files:**
- Create: `examples/showcase/showcase_diagram.cpp` (a class diagram: 3 groups, member lines, extends/owns/uses heads, one labelled call, one flagged card, one dashed unconfirmed link, one muted card; top-to-bottom)
- Modify: `examples/showcase/meson.build`, `examples/widget_gallery/nodes_tab.cpp` (same diagram in the gallery), `doc/widgets/data/diagram.md` (sections: links with labels and styles, card lines, emphasis, groups, direction, link clicks; complete example from the showcase struct; the screenshot)

- [ ] **Step 1:** Build and run the showcase on Coder with the offscreen driver to produce the PNG as the other showcase pages do; copy it back.
- [ ] **Step 2:** Show the screenshot (light and dark) to the user. Fix what they find ugly before the Candide plan starts — this is the spec's gate.
- [ ] **Step 3:** Full suite on Coder: `meson test -C builddir` → all pass; `sphinx-build doc <out>` with no warnings.
- [ ] **Step 4: Commit** `docs(nodes): diagram links, groups and emphasis, with a showcase`.
