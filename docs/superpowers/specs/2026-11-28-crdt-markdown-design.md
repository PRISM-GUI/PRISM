# Shared text and a collaborative Markdown editor

Step 5 of `doc/design/sync.md`, cut down to plain text.

## Why

The user asked for a Markdown editor in the browser, edited by two peers kept in sync by ycpp. It is
the text counterpart of `crdt_twins` (two Mixers on one page). It shows that PRISM's text stack can
take part in a Yjs session, which is what a pycrdt agent or any Yjs editor would join.

## Goals

- `crdt::Doc::bind_text(key, text::Document&)`: one `text::Document` follows one shared Yjs text.
- Local edits go out as small inserts and deletes, not a whole-text replace.
- Remote edits land in the Document without echoing back.
- Concurrent typing on both peers converges, with multi-byte text (é, emoji, CJK).
- `examples/crdt_markdown`: two peers on one page, each with a source editor and a rendered preview,
  joined by the same two-session link `crdt_twins` uses. It builds for the web and joins the site.
- A browser test types on each side and checks both sides end with the same text.

## Non-goals

- Formatting stored in the shared text (Peritext spans). Only the Markdown source is shared; each peer
  renders its own preview from it.
- Undo per peer, carets of the other peer (awareness). Both are step 6.

## Approaches

1. **Plain Markdown source in a Yjs text (picked).** Markdown is plain text, so the shared text is
   just the source. A Yjs or pycrdt peer reads and edits it with no special handling.
2. Rich text with formatting attributes. Needs a mapping from PRISM spans to Yjs attributes and back.
   Much bigger; no use for a Markdown editor.
3. A `crdt::Field<std::string>` holding the whole text. Each edit replaces everything, so two peers
   typing at once lose one side's text. That is the opposite of what the demo should show.

## Design

- **Where the text lives.** A root Yjs text named by `key` (Yjs `doc.getText(key)`), next to the
  `model` map the fields use.
- **Binding never writes.** On bind, the Document takes what the shared text holds, with no undo
  step, even when it is empty. Starting content is a local edit made after binding, by one peer.
  This is the fields' rule: no peer pushes its defaults over another's.
- **A shadow.** The binding keeps the text as last synced. The Document and the shadow agree outside
  an edit under way.
- **Local edit.** `Document::on_change` reports the blocks that changed. The binding compares those
  blocks with the shadow, trims the common start and end, and sends one delete and one insert in one
  update. Byte offsets become UTF-16 indexes, the unit Yjs counts in.
- **Remote edit.** The text's observer gives a delta (retain, delete, insert, in UTF-16 units). Our
  own writes are skipped. Each part becomes a replace on the Document at the matching byte position.
- **Undo.** A remote edit is not undoable, and it drops the local undo history. A recorded step holds
  block indexes that a remote edit invalidates, so replaying it would corrupt the text. The Document
  gets one call for such an edit. Upgrade: ycpp's undo manager with tracked origins (step 6).
- **Caret.** An edit from elsewhere today only clamps the caret. The editor will move a caret that is
  after the changed blocks by the number of lines added or removed. A caret inside a changed line
  keeps its byte offset (`simplify:`; upgrade: ycpp sticky positions).
- **Cost.** The UTF-16 conversion counts from the start of the text: O(n) per edit (`simplify:`;
  upgrade: a UTF-16 count in the Document's sum tree). Fine for documents of a few hundred lines.
- **ycpp.** The wrap moves to the commit with parity (203c226). `bind_text` needs ycpp's text type,
  which PRISM's crdt build already compiles.

## Tests

- Two Docs, each with a bound Document, synced: edits either way, newlines that split and join
  blocks, a delete across lines, é, emoji and CJK.
- Concurrent edits on both sides, then sync: both Documents and both shared texts are equal.
- No echo: applying a remote update sends nothing back.
- Bind takes the shared text; the Document's undo history is dropped by a remote edit.
- The editor's caret below a remote line insert moves down with its line.
- The browser test on the site page.

## Left to the builder

- The name of the Document call for a peer's edit.
- The example's layout and its stdout log format for the browser test.
