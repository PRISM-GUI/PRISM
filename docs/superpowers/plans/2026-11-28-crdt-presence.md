# Peer carets (presence) Implementation Plan

> **For agentic workers:** steps use checkbox (`- [ ]`) syntax. Implementer: opencode (edit only).
> Claude builds and tests on Coder, commits, reviews.

**Goal:** each peer's caret, name and selection shown in the other peers' editors, through Yjs
awareness in the shape the Yjs editor bindings use.

**Spec:** `docs/superpowers/specs/2026-11-28-crdt-presence-design.md` (the wire shape is there).

## Global constraints

- ycpp types stay in `src/crdt/`; the text module never includes crdt headers.
- The awareness state shape is exactly the spec's (`user.name`, `user.color`, `user.colorLight`,
  `cursor.anchor`, `cursor.head`, `cursor: null`); unknown fields are ignored, not dropped from
  what we relay.
- Awareness input is untrusted: a malformed state, a cursor naming another type or a missing item
  shows no mark and never throws.
- Bound objects stay at their address (the existing rule).

## Review focus

1. A peer's caret at the very end of the text (sticky position with assoc) while text is appended.
2. A remote selection whose anchor is after its head (backwards selection).
3. A peer whose cursor points into text that was deleted: the mark lands where Yjs puts it.
4. A peer that reconnects (same client id, higher clock) after being timed out.
5. Many peers (20): marks rebuilt once per change, not once per peer per keystroke.

---

### Task 1: awareness through SyncSession, Link and Room

**Files:** `src/crdt/doc.cpp` (one `ycpp::Awareness` in `Doc::Impl`), `include/prism/crdt/doc.hpp`
(the minimum the sync and Presence need, kept non-ycpp: e.g. `on_awareness()` hub of encoded
updates, `apply_awareness(bytes)`, `encode_awareness()`; names the builder's), `src/crdt/sync.cpp`,
`src/crdt/room.cpp`; tests in `tests/test_crdt_sync.cpp`, `tests/test_crdt_room.cpp`.

- [ ] Tests: a local awareness state set on A reaches B over a `Link` (start() carries it); an
  update after start reaches B; a malformed awareness message is ignored and the session keeps
  going (replace today's "an awareness message is ignored" test: it is now handled); a peer leaving
  a Room is removed from the other peers' awareness.
- [ ] Implement.

### Task 2: the editor shows peers and publishes its caret

**Files:** `include/prism/text/view.hpp` (`struct PeerMark { Range selection; render::Color color;
std::string name; };` and a `const core::Field<std::vector<PeerMark>>* peers` next to
`decorations`), the view's paint code, `include/prism/app/view_builder.hpp` (`TextHandle::caret`,
`TextHandle::peers`, shaped like `highlights`), the editor (writes `{anchor, caret}` into the caret
field when either moves); tests in `tests/test_text_editor.cpp`, `tests/test_pixels.cpp`.

- [ ] Tests: moving the caret and selecting write the field; a pixel test with one peer mark shows
  pixels of its colour at `caret_rect(head)` and tinted pixels over its selection (PRISM_PIXEL_DUMP
  works); a backwards selection is tinted the same.
- [ ] Implement. The flag: the name in a small rounded rect of the colour above the caret line,
  white or black text by contrast.

### Task 3: `crdt::Presence`

**Files:** `include/prism/crdt/presence.hpp`, `src/crdt/presence.cpp`, `src/meson.build`;
tests in `tests/test_crdt_presence.cpp` (registered next to `crdt_text`).

**Produces:**
```cpp
struct User { std::string name; render::Color color; };
class Presence {
public:
    Presence(Doc& doc, std::string_view key, text::Document& document, User user);
    core::Field<text::Range> mine;
    core::Field<std::vector<text::PeerMark>> others;
    void tick(std::uint64_t now_ms);
};
```
- [ ] Tests: over a `Link`, A sets `mine` → B's `others` has one mark with A's name/colour at the
  same positions; B types before it → the mark moves with its character; A's `mine` set to an empty
  document / cleared → `cursor: null` → mark gone; the state A writes, read back through ycpp, has
  exactly the spec's JSON shape; a hand-written y-codemirror state (relative positions as Yjs
  writes them) is read; `tick(now + 31000)` without renewal drops the peer; garbage states (cursor
  a number, anchor naming a missing item) show nothing and do not throw.
- [ ] Implement: sticky positions from the binding's UTF-16 conversion; marks rebuilt on awareness
  change and on text change.

### Task 4: the example, the browser test, the docs

**Files:** `examples/crdt_markdown/main.cpp`, `tests/web/crdt_markdown.mjs`,
`doc/integrations/crdt.md`.

- [ ] Example: each Peer gets a `Presence` (A blue, B orange) and `.caret(presence.mine)
  .peers(presence.others)` on its editor; a periodic `tick`. Each peer logs `peers <A|B> <n>
  <name>@<block>:<byte>...` when its `others` changes.
- [ ] Browser test: after typing in B, A logs a peer mark named B at B's caret position.
- [ ] Docs: a "Presence" section: the wire shape, that Yjs editors interoperate, the timeout.
