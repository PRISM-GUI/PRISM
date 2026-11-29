# Undo per peer

The undo half of step 6 in `doc/design/sync.md`.

## Why

In a shared document, Ctrl+Z must undo *my* last edit, not the other peer's. Today a bound
`text::Document` keeps PRISM's own undo stack, and a peer's edit clears it (its steps hold block
indexes the peer's edit moved). Fields and lists have no undo at all.

## Goals

- In a bound text editor, Ctrl+Z and Ctrl+Shift+Z undo and redo this peer's edits only; a peer's
  edit in between neither clears the history nor gets undone. The caret lands where the undone or
  redone edit was.
- `crdt::Doc` offers app-level undo for fields and lists: `undo()`, `redo()`, `can_undo()`,
  `can_redo()`, `stop_capturing()` (an Edit menu, a toolbar button). Edits within 500 ms group into
  one step, as Yjs does (captureTimeout).
- An undo is a local edit: it reaches the peers like any other.

## Non-goals

- Undo of another peer's edits; a shared history.
- Undo for presence.

## Approach

ycpp's `UndoManager` (Yjs's), tracking this Doc's local transactions only (the default: transactions
with no origin are local; a peer's applied update is not tracked).

- **One manager per bound text**, scoped to that text: Ctrl+Z in an editor undoes that text only, as
  y-codemirror and y-prosemirror do. **One manager for the Doc**, scoped to the `model` map and every
  bound list's root map: app-level undo for fields and lists.
- **The text editor reaches the CRDT undo through the Document.** `text::Document` gains a history
  delegate (undo, redo, can_undo, can_redo, break group): when one is installed, `Document::undo()`
  and friends call it instead of PRISM's own stack, and `replace_from_peer` keeps the history (it
  drops it only without a delegate, as today). `bind_text` installs one; the editor needs no change.
- **An undo lands in the model like a peer's edit.** Undo and redo run local ycpp transactions; the
  text binding's observer replays the delta onto the Document (as for a peer, without the `busy`
  skip, since this change did not come from the Document), and fields and lists reconcile as after
  `apply_update`. `Document::replayed_at()` is the end of the last part the delta changed, so the
  editor's caret goes there.

## Tests

- Text: A types "a", B types "b" elsewhere, A undoes → A's "a" gone on both, B's "b" stays; A redoes
  → back on both. A peer's edit between A's edit and A's undo keeps A's history. Ctrl+Z in an
  editor bound to a Doc goes through the CRDT undo (the editor test rig).
- Edits within the capture timeout undo as one step; `stop_capturing()` splits them (an injected
  clock, as ycpp's UndoManager takes one).
- Fields: A sets gain, undoes → the old value on both. Lists: A inserts a row, undoes → gone on both;
  A moves a row, undoes → back in place on both.
- An unbound Document's undo is unchanged (the existing text tests).

## Left to the builder

- How the ycpp UndoManager's clock is injected for the tests.
- The exact delegate type on `text::Document` (a small struct of `std::function`s is enough).
