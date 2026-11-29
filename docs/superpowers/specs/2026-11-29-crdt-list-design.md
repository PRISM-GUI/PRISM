# Shared lists (`crdt::List<T>`)

Step 4 of `doc/design/sync.md`.

## Why

The user wants the CRDT layer finished. Lists are the model type that still does not travel: a
table's rows, a node graph's nodes, a playlist. They must merge like the rest: two peers adding,
removing, reordering and editing rows at once both keep their work.

## Goals

- `crdt::List<T>`: a `core::List<T>` with a marker (as `crdt::Field` is a `core::Field`), so every
  widget and view works unchanged. `bind(doc, model)` binds it by member name; `Doc::bind_list(key,
  list)` by hand.
- `T` a shared scalar (the types a `crdt::Field` holds), or a struct whose `crdt::Field` members
  are shared per field (reflection; without it, scalar lists only).
- Every `core::List` operation travels: `push_back`, `insert`, `erase`, `clear`, `set`, `move`,
  `replace_all`.
- Concurrent edits merge: inserts at one place both stay, in the same order on every peer; a
  concurrent move and edit of one row keep both; two peers moving one row leave it once, at one of
  the two places; an edit to a row another peer erased disappears with it.

## Non-goals

- Lists nested in list items, lists of lists (later; the shape below allows them).
- Undo (the next design).

## Approaches

1. **Items keyed by id, ordered by a sort key (picked).** A Yjs map from item id to an item map
   `{"o": <sort key>, ...}`. A move rewrites one key; identity is kept, so concurrent field edits
   survive a move, and a concurrent double move cannot duplicate the row.
2. A Yjs array (YArray) of values or maps. The natural Yjs shape, but Yjs has no move: a move is
   erase + insert, so two peers moving one row duplicate it, and a moved struct row is a new map
   that drops a concurrent field edit.
3. A whole-list `crdt::Field<std::string>` (JSON): last writer wins on the whole list. No.

## The shape in the document

- A root Yjs map per list, named `list:<key>` (dotted for a nested struct: `list:graph.nodes`).
  Root types are never created twice, so two peers that bind the same list share it.
- Each entry: key = item id (`<client>:<counter>`, unique per peer), value = a Yjs map:
  - `"o"`: the sort key, a string; the list order is (sort key, item id), so ties from concurrent
    inserts at one place resolve the same way everywhere.
  - a scalar item: `"v"`: its value, converted as a `crdt::Field` converts (`to_value`).
  - a struct item: one key per `crdt::Field` member, by member name (nested structs dotted, as
    `Doc::map` does for fields).
- Sort keys are fractional indexes: strings over a fixed alphabet, `between(a, b)` returns a key
  strictly between (empty `a` = before everything, empty `b` = after everything). Keys stay short
  for appends and prepends; a long run of inserts at one gap grows them by about one character per
  ~log2(62) halvings (`simplify:` no rebalancing; upgrade: re-key a run when a key passes 64 chars).

## Behaviour

- **Local to shared.** The binding listens to the list's own hubs (inserted, removed, updated,
  moved) and keeps a vector of item ids parallel to the list. insert → new id, key between its
  neighbours, write the item; erase → delete the entry; set (scalar) → write `"v"`; set (struct) →
  write only the fields that changed; move → new key between the new neighbours; clear and
  replace_all → their element operations.
- **Shared to local.** A deep observer on the root map; after each remote transaction the binding
  computes the order from the map and brings the list to it with the fewest `core::List`
  operations (erase removed ids, insert new ones, `move` the ones whose place changed, `set`
  changed values), with a `busy` flag so these do not travel back.
- **Struct items.** Each item's `crdt::Field` members follow their keys in the item map, as a bound
  field follows its key in the root map today: a remote field edit lands through `set()` on that
  field, a local one writes the key. The binding rebinds when rows are inserted or erased.
- **Bind never writes.** On bind, the list takes what the shared list holds (even empty); starting
  rows are local edits made after binding, by one peer (the rule of fields and text).
- **Untrusted input.** A peer may write anything: an entry that is not a map, a missing or non-string
  `"o"`, a value of the wrong type. Such an entry is skipped (scalar) or its bad fields are left at
  their defaults (struct), never a throw.

## Tests

- Two Docs over a `crdt::Link`: each operation on A reaches B (and back).
- Concurrency (unwire, edit both, exchange updates): inserts at the same index on both peers keep
  both, same order on both; a move on A and a field edit of that row on B keep both; both peers move
  one row to different places → it appears once, same place on both; A erases a row B edits → gone
  on both; A appends 3 while B prepends 3 → 6, same order.
- `between()`: strictly between for random pairs; 1000 inserts at one gap stay ordered.
- Hostile entries from a raw ycpp peer: skipped, no throw.
- Reflection: `bind(doc, model)` binds a `crdt::List<Row>` member; without reflection, scalar lists
  by hand compile and pass.
- The example: a list in `crdt_twins` (a shared playlist or a row of named markers) and the browser
  test adding a row on one side and seeing it on the other.

## Left to the builder

- The sort key alphabet and `between()` algorithm (any correct fractional indexing).
- How the list's own hubs are reached for each operation (read `core/list.hpp`).
