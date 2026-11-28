# Peer carets in a shared text (presence)

Step 6 of `doc/design/sync.md`, the presence half.

## Why

The user wants co-editing to look like the usual tools: each other peer's caret in its own colour,
with a name flag, and its selection tinted. It must work with the Yjs editors (y-codemirror,
y-quill, y-prosemirror, y-monaco), so a browser editor and a PRISM editor see each other's carets.

## Goals

- Each peer publishes its name, colour and caret through Yjs awareness, in the Yjs editors' shape.
- A PRISM editor shows every other peer's caret, name flag and selection, and they stay on their
  characters while anyone types.
- Awareness travels through `SyncSession`, `Link` and the hub (`Room` already relays every
  message).
- A peer that goes quiet disappears after the Yjs timeout (30 s); a peer that leaves the hub is
  removed at once.

## Non-goals

- Undo per peer (the other half of step 6).
- Presence for fields (sliders): only text carets.

## Approaches

1. **Yjs awareness, the Yjs editors' state shape (picked, the user asked for compatibility).**
2. Our own presence keys in the shared document: pollutes the document and its history, and no Yjs
   editor would read it.

## The wire shape

The awareness state every Yjs editor binding writes and reads:

```json
{ "user": { "name": "A", "color": "#30bced", "colorLight": "#30bced33" },
  "cursor": { "anchor": <RelativePosition JSON>, "head": <RelativePosition JSON> } }
```

`anchor` and `head` are `Y.relativePositionToJSON` of a sticky index in the shared text (ycpp
`TextRef::sticky_index`, `relative_position_to_json`); `head` is the caret. `cursor` is `null` when
the editor has no caret to show. Unknown fields from other bindings are kept and ignored.

## Design

- **ycpp side, in `src/crdt/`.** One `ycpp::Awareness` per `crdt::Doc`, created with the Doc's
  client id.
- **Sync.** `SyncSession` handles message type 1 (awareness): it applies a received update to its
  Doc's awareness, and sends the Doc's local awareness changes out. `start()` also sends the local
  state. `Link` inherits this. The hub's `Room` already relays; when a peer leaves, the room
  removes the states that peer published and tells the others (y-websocket's server does this).
- **`crdt::Presence`** (new, `include/prism/crdt/presence.hpp`): built from a Doc, the text key,
  the bound `text::Document`, and `{name, color}`. It holds two fields:
  - `mine`: a `core::Field<text::Range>` the editor writes its selection into (anchor, caret);
    a change becomes sticky positions and a local awareness update.
  - `others`: a `core::Field<std::vector<text::PeerMark>>`, rebuilt when a peer's awareness
    changes or the text changes (a sticky position resolves to a new place).
  - `tick(now_ms)`: renews the local state and drops quiet peers (`Awareness::check_outdated`);
    the app calls it from a periodic task.
- **Text side, no CRDT dependency.** `text::PeerMark { Range selection; render::Color color;
  std::string name; }`. Two chained calls on the editor handle, in the style of `.highlights()`:
  `.caret(Field<Range>&)` (the editor writes its selection there when it moves) and
  `.peers(Field<std::vector<PeerMark>>&)` (the view draws them: a 2 px caret in the colour, a
  small flag with the name above it, the selection tinted with the colour at low alpha).
- **Positions.** PRISM `{block, byte}` to UTF-16 index through the binding's existing conversion;
  a sticky position back through `Doc::absolute_position`. The binding exposes the two conversions
  to Presence inside `src/crdt/`.

## Tests

- Two Docs over a `Link`: A's caret reaches B's `others` with A's name and colour; B types before
  it and it stays on its character; A clears its caret (`cursor: null`) and the mark goes.
- A state written the way y-codemirror writes it (fixture from node + y-protocols) is read; the
  state PRISM writes is read by node's y-protocols the same way (differential fixture).
- Timeout: after `tick(now + 31 s)` with no renewal, the peer's mark goes; a peer leaving the room
  is removed for the others.
- A pixel test: a peer's caret drawn in its colour at its position.
- The browser test: B's caret shows in A's editor (B logs its presence; the page logs marks).

## Left to the builder

- The default colour palette for peers without one; the flag's exact look.
- How the example drives `tick` (the app's periodic scheduling).
