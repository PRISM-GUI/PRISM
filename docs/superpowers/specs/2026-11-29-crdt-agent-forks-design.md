# Agent forks

The last part of step 6 in `doc/design/sync.md`: review an agent's edits before they land.

## Why

An agent is a peer like any other (`examples/crdt_pair/agent.py`): its edits show up live in the
user's document. For text the user cares about, that is too direct. The user wants to let an agent
work on a copy, see what it changed, and keep only what they agree with, as with suggestions in
Google Docs or an AI edit in Cursor.

## Goals

- `Doc::fork()`: a second Doc holding this one's state. The agent joins the fork (a `crdt::Link`,
  or a hub room) and edits it; the user keeps editing the original meanwhile.
- Review in the editor itself, the common way: the agent's insertions in green, its deletions in
  red strikethrough, its formatting changes marked, at their place in the text. Read only.
- Accept or reject each change, or all of them. Accepting is a local edit of the original: it
  reaches the other peers, and Ctrl+Z undoes it.
- Works on plain texts (`bind_text`) and rich texts (`bind_rich_text`).

## Non-goals

- Reviewing fields and lists: a fork carries them, the review shows texts only.
- Suggestions shared with the other peers (Google Docs' suggestion mode): the review is this
  replica's own view.
- Several agents on one fork told apart.

## Approaches

1. **Yjs's own change marking (picked).** Yjs computes, for a text between two snapshots, a delta
   where each run carries `ychange: {type: "added" | "removed"}` (`YText.toDelta(snapshot,
   prevSnapshot, computeYChange)`; y-prosemirror shows versions with it). Port it to ycpp, run it on
   a scratch Doc holding the original plus the fork. Exact: a character is the agent's because the
   agent's transaction wrote it, not because a diff guessed so; concurrent user edits never show as
   the agent's.
2. A text diff between the original and the merged text. No ycpp work, but a diff guesses: the user
   typing the same word elsewhere, or moving a paragraph while the agent edits it, gives wrong marks.
3. Merging the fork's update on accept (CRDT merge). Fine for "accept all", but a partial accept
   followed by the merge writes the accepted text twice. Accepting by local edits (below) avoids
   that and gives undo for free.

## Design

### ycpp: the delta between two snapshots

- `TextRef::to_delta(const Snapshot* snapshot, const Snapshot* prev_snapshot,
  std::function<Any(std::string_view type, ID id)> compute_ychange = {})`: a port of Yjs's
  `toDelta(snapshot, prevSnapshot, computeYChange)`, with Yjs's default (`{type: "added" |
  "removed"}`) when no callback is given. It splits the structs a snapshot cuts through
  (`splitSnapshotAffectedStructs`), so it is not const and runs in a transaction, as in Yjs.
- `TextRef::runs(const Snapshot* snapshot, const Snapshot* prev_snapshot)`: the same walk as
  `runs()`, the `ychange` mark in the run's attributes, and `TextRun` gains `ID id`, the run's
  first item, so PRISM can name a change across rebuilds.
- Needs the text's Doc built with gc disabled, as `create_doc_from_snapshot` already does. Tested
  against Yjs's own cases, in ycpp's repo, before PRISM uses it.
- Yjs marks content only: a formatting change between two snapshots carries no `ychange`. PRISM
  finds those itself (below).

### PRISM

- `Doc Doc::fork() const`: a new Doc, gc disabled, a fresh client id, seeded with this Doc's state
  (`encode_state_as_update`). Nothing bound; the fork is a peer to wire to the agent.
- `Review Doc::review(const Doc& fork, std::string_view key) const`, for the text at `key`:
  1. a scratch Doc, gc disabled, gets the original's state, then the fork's;
  2. the delta from the original's snapshot to the scratch's, with `ychange` marks;
  3. a `Review` holds a read-only `text::Document` built from it, and the list of changes.
  A change is one run of added or removed characters, or one run whose rich attributes differ.
  Format changes: the characters that are neither added nor removed appear, in the same order, in
  the original's own runs (`runs()` at the original's snapshot); a run whose inline or block
  attributes differ between the two is a format change, keyed by its first item's id.
- Two new decoration styles in `text::Style`: `inserted` and `deleted` (decorations, like `match`:
  never shared). The review Document holds the merged text, with the removed runs put back and
  styled `deleted`, the added runs styled `inserted`, and a format change styled `inserted` over
  its run.
- `Review::accept(i)` / `reject(i)` / `accept_all()` / `reject_all()`:
  - accept applies the change to the original's bound `text::Document` as a local edit (insert,
    delete, or the new formatting); it reaches the peers like typing, and Ctrl+Z undoes it;
  - reject drops the change from the review;
  - either way the change is settled: the review keeps its id (the agent's item id) in a set, and
    a rebuild leaves settled changes out, an added run as if absent, a removed run as if still
    there. Needed because an accepted insertion is a new copy written by the user: the agent's own
    copy is still in the scratch Doc and would show again;
  - after either, the review Document and the change positions are rebuilt (`simplify:` rebuild
    the whole review per action, O(n); fine for one document).
- The original keeps changing while the user reviews (peers, the user in another view). A review
  is rebuilt from the current original on each action, so positions never go stale. A deletion
  the user already made by hand no longer shows, since the original's snapshot has it deleted.
- Discarding the fork is dropping it; nothing was written to the original.

### The example

`examples/crdt_review`: one rich editor bound to a Doc, and a fake agent in the same program that
edits a fork (a few insertions, a deletion, a bolded word). A "Review" button opens the review in
the editor's place with Accept / Reject per change (next/previous) and Accept all / Reject all.
`tests/web/crdt_review.mjs` presses Accept all and checks the original's hash.

## Tests

- ycpp: Yjs's snapshot delta tests (added, removed, both, with formatting).
- `Doc::fork`: the fork has the original's fields, lists and texts; an edit in either does not
  reach the other until wired.
- Review: the agent inserts a word, deletes one, bolds one → three changes, the review Document's
  text and styles as expected.
- Concurrency: the user types in the original after the fork → the user's text is not a change.
- Accept one → the original has it, and a peer wired to the original gets it; Ctrl+Z undoes it.
  Reject one → the original is unchanged and the change is gone from the review. Accept all /
  reject all.
- Accept an insertion, then accept another → the first is not shown again and not written twice.
- A deletion the user already made by hand no longer shows.

## Left to the builder

- The `Review` type's exact shape (where it lives: `include/prism/crdt/review.hpp` is natural).
- How the example swaps the editor for the review (two documents on one `text_editor`, or two
  editors in a stack).
