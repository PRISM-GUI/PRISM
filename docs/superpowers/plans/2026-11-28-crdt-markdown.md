# Shared Markdown text Implementation Plan

> **For agentic workers:** steps use checkbox (`- [ ]`) syntax. Implementer: opencode (edit only, no
> builds, no git writes). Claude builds and tests on Coder, commits, reviews.

**Goal:** one `text::Document` follows one shared Yjs text, and a two-peer Markdown editor shows it
in the browser.

**Architecture:** `crdt::Doc::bind_text` keeps a shadow of the shared text; local edits diff against
it, remote deltas replay onto the Document through a non-undoable edit.

**Tech stack:** C++26, ycpp 203c226 (`ycpp::TextRef`), doctest, playwright-core.

**Spec:** `docs/superpowers/specs/2026-11-28-crdt-markdown-design.md`

## Global constraints

- Positions in ycpp text are UTF-16 code units; PRISM's are `{block, byte}` over UTF-8.
- Binding never writes; the Document takes the shared text on bind.
- No ycpp header reaches `include/prism/`: ycpp stays in `src/crdt/`.
- A Document destroyed before its Doc: the Doc stops touching it (the `alive` token pattern of
  `Doc::bind_under`).
- `simplify:` comments where the design names one (O(n) UTF-16 counting, caret inside a changed line,
  remote edit drops undo).

## Review focus

1. A diff boundary inside a UTF-8 sequence (typing é after é): trim to a code point boundary.
2. An emoji (two UTF-16 units) before the edit point: indexes stay right both ways.
3. A remote delta with several parts (retain, delete, insert, retain, insert) in one transaction.
4. The last line, which has no trailing newline, edited on both sides at once.
5. A remote edit arriving while the Document is being changed locally (re-entrancy: the
   `on_change` handler must not send a remote edit back).

---

### Task 1: a peer's edit on the Document, and the caret that follows it

**Files:** `include/prism/text/document.hpp`, `src/text/document.cpp`, `src/text/editor.cpp`;
tests in `tests/test_text_document.cpp`, `tests/test_text_editor.cpp`.

**Produces:** `Position Document::replace_from_peer(Range r, std::string_view text);` — the same edit
as `replace`, emits `on_change` the same way, records no undo step, and clears the undo and redo
history (comment: recorded steps hold block indexes a peer's edit invalidates; `simplify:` upgrade is
an undo manager with tracked origins, doc/design/sync.md step 6).

- [ ] Tests: `replace_from_peer` changes the text like `replace`; `can_undo()` and `can_redo()` are
  false after it even when they were true before; `on_change` fires once.
- [ ] Test: an Editor with its caret on block 3; a `replace_from_peer` inserting `"x\ny\n"` at block 0
  start; the caret is now on block 5, same byte. A removal of 2 lines above moves it up by 2. A caret
  inside the changed blocks keeps the clamp behaviour.
- [ ] Implement. In `Editor`'s `on_change` follower: a caret or anchor whose block is at or after
  `first + removed` moves by `inserted - removed` blocks, then clamps (`simplify:` a caret inside a
  changed line keeps its byte; upgrade: ycpp sticky positions).

### Task 2: `crdt::Doc::bind_text`

**Files:** `include/prism/crdt/doc.hpp`, `src/crdt/doc.cpp`; tests in `tests/test_crdt_text.cpp`,
registered in `tests/meson.build` next to `crdt_doc`.

**Consumes:** `Document::replace_from_peer` (Task 1), `ycpp::TextRef` (`doc.text(key)`, `insert`,
`erase`, `observe`, `to_string`).

**Produces:** `void Doc::bind_text(std::string_view key, text::Document& document);`

- [ ] Tests (two Docs wired as in `test_crdt_doc.cpp`, each with a bound Document):
  - bind takes the shared text: B binds after A typed; B's Document equals A's text.
  - typing at the end, in the middle, a newline that splits a line, a delete that joins two lines,
    a delete across three lines: both Documents equal after each.
  - é, an emoji (U+1F600) and CJK before and after the edit point, both directions.
  - concurrent: unwire, edit both, rewire by exchanging `encode_since(state_vector())`: both
    Documents and both `to_text(key)` equal (add a `std::string Doc::text(std::string_view key) const`
    for the test and the example).
  - no echo: applying a remote update emits nothing on the receiver's `on_update`.
  - a remote edit drops the receiver's undo history.
  - the Document destroyed first, then a remote update: no crash (run under ASan by Claude).
- [ ] Implement in `src/crdt/doc.cpp` with a `TextBinding` (key, `TextRef`, shadow `std::string`,
  Document pointer, alive token, `on_change` connection, ycpp observer connection, a `busy` flag):
  - Local: on `Change`, if `busy` return; diff the whole new `document.text()` against the shadow
    (common prefix and suffix, backed off to code point starts); convert both byte offsets to UTF-16
    over the shadow; `erase` then `insert` with `busy` set; emit the update as `field_changed` does
    (state vector before, `encoded_since` after); shadow = new text.
  - Remote: in the observer, if `busy` return; walk the delta (`retain`, `delete`, `insert`) keeping
    a UTF-16 cursor and a byte cursor over the shadow; apply each delete/insert through
    `replace_from_peer` at `document.position_at(byte)` with `busy` set, updating the shadow as you
    go.
  - `simplify:` the whole-text diff and the UTF-16 count are O(n) per edit; upgrade: a UTF-16 count
    in the Document's sum tree, and diff only the changed blocks.

### Task 3: `examples/crdt_markdown` and its browser test

**Files:** `examples/crdt_markdown/{main.cpp,meson.build}`, `examples/meson.build`,
`scripts/build_web_site.sh`, `tests/web/crdt_markdown.mjs`, `doc/integrations/crdt.md` (a short
section with the example).

- [ ] Example: two peers in one window, each a source `text_editor` (mono) and a read-only rich
  preview rebuilt from the source on each change (as `examples/widget_gallery/document_tab.cpp`,
  one direction only), joined by the `Wire` of `examples/crdt_twins/main.cpp`. Peer A types a short
  sample after binding. stdout: `md ready`, and on each change `md <A|B> <length> <fnv1a-hex>` of the
  source text.
- [ ] Site: a card next to Mixer twins, as `crdt_twins` is added.
- [ ] Browser test (shape of `tests/web/crdt_twins.mjs`): click A's source, type `Hello é😀`; wait for
  B to log the same length and hash. Then type on B and on A within 100 ms; wait until the last A and
  B lines agree.
