# Shared rich text

Step 5 of `doc/design/sync.md`: `crdt::Document`, rich text that merges.

## Why

`Doc::bind_text` shares the characters only. In the rich editor (`text::Editor` with `rich = true`)
bold, links, headings and list items stay on the peer that made them. Two people editing one
document in WYSIWYG mode must see each other's formatting, and merge it like the text.

## Goals

- `Doc::bind_rich_text(key, document)`: the text, its rich spans and its block kinds travel and merge.
- Compatible with the others: the shared text has the shape y-quill writes (Quill's delta), so a
  Quill page on the same Yjs document shows and edits the same formatting.
- Concurrent edits merge as Yjs merges formatting (Peritext-like): A bolds a word while B types
  inside it → B's letters come out bold on both; A bolds a word B deletes → gone on both.
- Undo (step 6) and presence work on a rich text as on a plain one.

## Non-goals

- Changing `bind_text`. A code editor or a Markdown source stays plain text (y-codemirror's shape),
  with no trailing newline added.
- Quill's other formats (color, font, align, images): kept in the shared text, not shown.
- Tables in Quill's table format.

## Approaches

1. **Quill's delta in one Y.Text (picked).** Inline formats as attributes on the characters, block
   formats as attributes on the newline that ends each line, a final newline always present. What
   y-quill does, so the "compatible with the others" rule holds; ycpp has `format()`, attributed
   `insert()` and `to_delta()` already.
2. A Y.XmlFragment of blocks (y-prosemirror's shape). Richer structure, but it means mapping a tree
   onto `Document`'s flat blocks, and ycpp's xml has no rich-text helpers.
3. Formatting in a side map of ranges. Not Yjs-compatible, and ranges drift under concurrent edits:
   the reason Peritext exists.

## The shape in the shared text

- The text is the Document's text (blocks joined by `\n`) followed by one final `\n`. Each block
  ends at a newline, so the last block has one to carry its kind.
- Inline attributes, on the characters:

  | Style | Attribute |
  |---|---|
  | strong | `bold: true` |
  | emphasis | `italic: true` |
  | code | `code: true` |
  | strike | `strike: true` |
  | link | `link: "<target>"` |

- Block attributes, on the newline ending the block (absent for a paragraph):

  | BlockKind | Attributes |
  |---|---|
  | heading | `header: <level 1-6>` |
  | quote | `blockquote: true` |
  | bullet | `list: "bullet"`, `indent: <level>` when level > 0 |
  | ordered | `list: "ordered"`, `indent` as above |
  | bullet with a task marker (■ / □) | `list: "checked"` / `list: "unchecked"`, `indent` |
  | code | `code-block: "<info>"` (`true` when info is empty) |
  | rule | `hr: true` (PRISM's own; Quill has none) |
  | table_row | `table-row: "header"` (level 1) / `"body"` (PRISM's own) |

- Only the five rich styles travel. Code highlighting is computed by the view and never sits in
  the Document; any other Style in a span stays local.
- A block's `info` that is display only is rebuilt on arrival, not sent: a bullet's glyph (the one
  the Markdown parser picks for that depth), an ordered item's number (counted over the consecutive
  ordered items at that depth), a task's ■ / □.

## Behaviour

- **Local to shared.** As `bind_text` does today (a diff against a shadow, one transaction per
  Document change), plus:
  - inserted characters are written with their attributes given explicitly (the spans covering
    them in the Document after the edit; an absent style is `null`), so the editor's rule for
    typing at a span's end (`grows_at_end`: bold grows, a link does not) is what peers get, and Yjs
    writes format markers only where the attributes differ from those in force;
  - for each block the change touched, the shared attributes are brought to the Document's with
    `format()` over the runs that differ, and the block's newline gets its kind.
- **Shared to local.** The delta's inserts and deletes land as today (`replace_from_peer`). Then
  every block whose characters or newline the delta touched (an insert, a delete, a retain with
  attributes) takes its spans, kind, level and info from the shared text, through a new
  `Document::format_from_peer(std::size_t block, std::vector<Span> spans, BlockKind kind, int
  level, std::string info)`: no undo step, the history kept, one Change for that block.
- **Bind never writes**, as fields, text and lists: the Document takes what the shared text holds.
  An empty shared text (no final newline yet) reads as one empty paragraph; the first local edit
  writes the final newline with it.
- **Untrusted input.** A peer may write anything: `header: "x"` or 9, `link: 3`, an attribute on a
  character that is not a newline, no final newline at all. A value of the wrong type or out of
  range is ignored (a paragraph, no link), never a throw. Unknown attributes are left alone: never
  shown, never formatted away, and text typed inside them takes them (as a Quill page would).
- **Undo** needs nothing new: the text's UndoManager tracks format items with the characters.
- **Presence** needs nothing new: byte offsets are the Document's, the final newline lies after them.

## Tests

- Each style and each block kind: set on A, seen on B over a `crdt::Link`; removed on A, gone on B.
- The wire shape: after A bolds "world" in "hello world", the shared `to_delta()` equals
  `[{insert:"hello "},{insert:"world",attributes:{bold:true}},{insert:"\n"}]`; a heading line's
  newline carries `{header:2}`. A raw ycpp peer writing that shape is read back as the spans and
  kinds (what a y-quill page writes).
- Concurrency (unwire, edit both, exchange): A bolds a word while B types inside it → bold on both,
  same text; A makes a line a heading while B types in it → a heading with both edits; A links a
  word while B types right after it → both peers agree (whether the typing joins the link is
  Yjs's call: it and the link's end marker sit at one place, ordered by client id).
- Typing at the end of a bold span on A stays bold on B; after a link, not linked.
- Undo: A bolds, undoes → plain on both.
- Hostile attributes from a raw ycpp peer: ignored, no throw; an unknown attribute survives a local
  edit next to it.
- `bind_text` is unchanged (the existing crdt_text tests).
- Example and browser test (below).

## The example

`examples/crdt_rich`: `crdt_markdown`'s layout with two rich editors (`text_editor` with
`rich = true`) bound by `bind_rich_text`, with presence, starting from a short Markdown sample
(`text::markdown`) typed in by peer A after binding. It logs `rich <A|B> <hash of the blocks' text,
kinds and spans>` on every change. `tests/web/crdt_rich.mjs`: type on A, press Ctrl+B over a word,
check both peers log the same hash.

## Left to the builder

- How the touched blocks are found from a delta, and how their attributes are read (a `to_delta()`
  of the whole text is fine at first, with a `simplify:` comment: O(n) per remote change).
- The run comparison on the local side (a shadow of the formatted blocks is one way).
- Whether `bind_text` and `bind_rich_text` share one binding type with a flag.
