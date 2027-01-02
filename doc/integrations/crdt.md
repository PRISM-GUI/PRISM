# Shared models

`prism::crdt` is a second flavor of the model types. Two peers hold the same struct, edit their own copy, and merge. The names and the API are the ones you already know: that is the whole trick.

It is opt-in, and nothing in `prism::core` changes for apps that do not use it. The engine is [ycpp](https://github.com/PRISM-GUI/ycpp), a Yjs-compatible CRDT in plain C++, so the build needs no extra toolchain. The design and its trade-offs are in `doc/design/sync.md` in the repository.

## The one-line swap

```cpp
namespace model = prism::core;   // a local app
namespace model = prism::crdt;   // the same app, shared: one line changes

struct Experiment {
    model::Field<double> gain;   // shared, because the flavor is crdt
    model::Field<Mode>   mode;
    core::Field<int>     tab;    // always local: spelled out, so the exception is visible
};
```

`crdt` re-exports the model vocabulary (`State`, `Derived`, `Shared`, `Channel`, `List`, `Latest`) and replaces `Field`. A `crdt::Field<T>` is a `core::Field<T>` with a marker: same storage, same operators, same deferred notifications, so every widget and every `view()` works unchanged. A `crdt::Field` that no `Doc` binds behaves exactly like a local field.

What a `crdt::Field` holds is a plain value: an integer, a floating point number, a `bool`, a `std::string`, or a scoped enum. It also takes a widget type: one with a public `value` member of one of those shares that member only, so a slider's number travels while its range and caption stay local. Anything else is a compile error naming the supported ones.

## A Doc is one replica

```cpp
model::Doc doc;                          // this peer's document

doc.bind("gain", experiment.gain);       // manual tier: works without reflection
model::bind(doc, experiment);            // reflection tier: every crdt::Field member, by its name
```

The manual tier is one line per field, and `doc.map("in").bind("on", on)` binds under a prefix. The reflection tier walks the struct; a nested struct contributes a dotted prefix (`in.on`, `in.deeper.x`), and a `core::Field` member is skipped and stays local.

A widget-typed field binds like any other: its `value` member is what the map holds, and the rest of the widget never enters the document. A window whose UI comes from reflection (no `view()`) can annotate a number with `[[=core::range<min, max, step>]]` instead, and get a slider bound straight to the shared field.

Binding never writes. A key the map already holds replaces the field's value, so joining a session loads its state. An absent one leaves the field alone: defaults live in the code, every peer starts from the same ones, and a peer that binds before catching up can never push its default over a value somebody edited.

A `Doc` that dies first releases its connections; a field that dies first is left untouched (the `Doc` holds only a token for it).

## Wiring two peers

```cpp
model::Doc a, b;
core::Connection ab = a.on_update().connect(
    [&b](std::span<const std::byte> update) { b.apply_update(update); });
core::Connection ba = b.on_update().connect(
    [&a](std::span<const std::byte> update) { a.apply_update(update); });
```

`on_update()` carries local edits only: applying a peer's update sets the fields with `set()`, so views and `Derived` follow, and nothing is sent back out. Updates are Yjs v1, so a `yjs` or `pycrdt` program joins the same document with an off-the-shelf library.

Catching up on a session you were not part of: send your `state_vector()` to the peer, get back `encode_since(that)`, apply it. `to_json()` shows the document as a flat JSON object, dotted keys included, which is what another language sees of it.

Handing updates to `apply_update` is the short way; a network peer does more. `crdt::SyncSession` is one Doc's half of the y-protocols sync: `start()` asks the peer for its state vector, `receive()` handles one message, and a local edit leaves through the `send` you gave it as an update. Give each Doc a session, point each session's `send` at the other's `receive()`, and a transport has nothing left to do but carry the bytes. `examples/crdt_twins` wires a pair that way (two mixers in one window, side by side, each its own `Doc`), and `tests/web/crdt_twins.mjs` drives both halves of it in a browser.

Bytes from a network thread are applied on the logic thread, like every other model change.

## Shared text

A `text::Document` syncs the same way a field does: `bind_text` names a root Yjs text next to the
`model` map, and each side follows the other.

```cpp
model::Doc doc;
prism::text::Document source;
doc.bind_text("markdown", source);
```

- Binding never writes. The document takes what the shared text holds, even when it is empty, so the
  starting content of a shared editor is a local edit like any other. That is how
  `examples/crdt_markdown` seeds its sample, and why the other peer receives it through the sync.
- A local edit goes out as one delete and one insert, whatever the edit was.
- A peer's edit lands as a replacement with no undo step, and leaves the local history alone: that
  history belongs to the shared text, so Ctrl+Z in a bound editor takes back this peer's writing and
  nothing of anyone else's (see [Undo](#undo)).
- A caret in a block the change did not touch moves by the lines added or removed; a caret inside a
  changed line keeps its byte.
- An embed (an image or a map in the text) shows as U+FFFC, one character wide. Erasing that
  character locally erases the embed.

`examples/crdt_markdown` is the running version: two peers in one window, each a mono source editor
and a read-only preview rebuilt on every change, and `tests/web/crdt_markdown.mjs` types on both
sides in a browser to check they converge.

## Shared rich text

`bind_rich_text` shares the formatting too, in the shape a [Quill](https://quilljs.com) page writes
on the same Yjs document: inline formats as attributes of the characters, block formats as
attributes of the newline that ends each line, and one final newline so that every line has one. A
y-quill page and a PRISM editor on one Yjs document therefore show and edit the same text, and two
peers' formatting merges the way Yjs merges it.

```cpp
model::Doc doc;
prism::text::Document text;
doc.bind_rich_text("rich", text);   // spans and block kinds travel as well as the characters
```

| `text::Style` | attribute | on |
| --- | --- | --- |
| `strong` | `bold: true` | the characters |
| `emphasis` | `italic: true` | the characters |
| `code` | `code: true` | the characters |
| `strike` | `strike: true` | the characters |
| `link` | `link: "<target>"` | the characters |

| `text::BlockKind` | attribute | on |
| --- | --- | --- |
| `heading` | `header: <level>` (1-6) | the line's newline |
| `quote` | `blockquote: true` | the line's newline |
| `bullet` | `list: "bullet"`, `indent: <level>` when nested | the line's newline |
| `bullet`, a task | `list: "checked"` or `"unchecked"`, `indent` | the line's newline |
| `ordered` | `list: "ordered"`, `indent` when nested | the line's newline |
| `code` | `code-block: "<language>"`, or `true` when it has none | the line's newline |
| `rule` | `hr: true` | the line's newline |
| `table_row` | `table-row: "header"` (header) or `"body"` | the line's newline |

The difference from `bind_text`, in one line: `bind_text` sends the characters alone, so a code
editor or a Markdown source keeps y-codemirror's plain shape; `bind_rich_text` sends the five styles
above and the block kinds, so a WYSIWYG editor shows what the other peer formatted. The two never
share a key.

- A block's marker is display only and is rebuilt on arrival, not sent: a bullet's glyph by depth,
  an ordered item's number counted over the consecutive items at that depth, a task's ■ or □.
- Typing at the end of a bold span stays bold, and after a link stays out of it, because the insert
  carries the styles of the bytes it lands on, as the editor draws them.
- A peer's formatting that changes only the styles reaches the other peer as formatting, not as a
  rewritten text, so a caret does not move and an undo still takes back whole words.
- A style this code does not share (`keyword`, `comment`, a highlighter's decoration) stays local: a
  peer's formatting never takes it away.
- Anything else a peer wrote is ignored rather than refused: an attribute of the wrong type, a
  heading of level 9 or a link that is a number reads as a plain paragraph or as no link. An
  attribute this code does not know (`color`, `font`, an image's alignment) is kept in the shared
  text and carried along untouched, and text typed inside it takes it, as Quill does.
- An embed a Quill page wrote (an image) shows as U+FFFC, one character, as in a plain text.
- Undo and presence work as they do for a plain text: the history and the caret offsets are the
  shared text's own.

`examples/crdt_rich` is the running version: two rich editors in one window over one text, and
`tests/web/crdt_rich.mjs` types on one and bolds a word with Ctrl+B, checking both peers end on the
same blocks.

## Undo

Ctrl+Z undoes this replica's own last edit, wherever the editor is, and a peer's edit never takes
it away. A bound `text::Document` hands its undo and redo to the shared text itself, so nothing in
an editor had to change:

```cpp
model::Doc doc;
prism::text::Document text;
doc.bind_text("markdown", text);   // Ctrl+Z in an editor showing `text` undoes this peer's typing
```

What an undo was is the shared text's own record, not a copy of the old blocks: an undo deletes the
characters this replica inserted and puts back the ones it replaced, so it reaches the peers as one
more edit and leaves their text alone. Edits less than 500 ms apart undo as one step, as Yjs groups
them; anything that breaks a group in the editor (a new line, a caret jump, a word boundary) starts
the next step.

Fields and lists undo through the `Doc` instead, since only a text has a `Document` to reach:

```cpp
gain.set(0.9);            // shared field
markers.push_back({...}); // shared list
doc.undo();               // both go back on every peer
doc.redo();
doc.can_undo();
doc.stop_capturing();     // the next edit starts a new step
```

One history covers the `model` map and every bound list, in the order the edits were made, so a
`doc.undo()` after a field change and a row insert takes the row back first. The capture timeout
is 500 ms, and `stop_capturing()` closes the current step the way a caret jump does in an editor.

Not undone: a peer's edits (they are not this replica's to take back), presence, and anything that
was written before binding.

## Shared lists

A list syncs item by item. `bind_list` names a root map next to `model`, the way `bind_text` names a
root text, and `model::bind(doc, mixer)` walks a `crdt::List` member like any shared field:

```cpp
model::List<Marker> markers;
doc.bind_list("markers", markers);
```

An item is a value the engine can encode: a shared scalar, or a struct whose members are
`crdt::Field`s. A struct item travels as one key per field, so a row added on one peer and moved on
the other keeps both edits.

- **Binding never writes.** The list takes what the shared map holds, even when that is nothing, so
  a starter list is a local edit like any other and reaches the other peer as one.
- **Every operation travels**: `push_back`, `insert`, `erase`, `set`, `move`, `clear`,
  `replace_all`. A peer's copy arrives in the shared order, whichever peer made the change.
- **Two inserts at one place both survive.** Every peer orders them the same way: by the row's sort
  key, then by its item id. A removal does not renumber another peer's rows: an item is its id, not
  its index.
- **A row's fields merge separately.** Two peers editing the name and the position of one marker
  both keep their edit.
- **A bound list stays at its address**, like a bound field: the Doc holds the list, not a copy.
- **Rows are values, not widgets.** A row's look is a `Widget<T>` specialization for the item type;
  `vb.list(items, on_row_click)` shows the list, and a click on a row is how a per-row control (the
  cross that removes it, in the example) is reached. The handle `vb.list` returns also offers
  `follow_tail()`, `reorderable()` (drags become `move`) and `selection(...)`.
- **A struct item names its fields with reflection or with `share()`.** Without `-freflection` (the
  browser build), the struct lists its shared fields itself, as a model without reflection writes its
  `view()`; `share()` also wins when both are there:

  ```cpp
  struct Marker {
      model::Field<std::string> name;
      model::Field<double> position;
      void share(auto&& field) { field("name", name); field("position", position); }
  };
  ```

### The list on the wire

Each bound list is one root Yjs map named `list:<key>`: `list:markers`, or `list:in.markers` for a
list inside a struct member. Each entry is one item:

| Part | What it holds |
|---|---|
| key | the item id, `<client>:<counter>` |
| `o` | the sort key, a string (a fractional index), which is what places the row |
| `v` | the value of a scalar item, converted as a field converts it |
| other keys | one per `crdt::Field` member of a struct item, by name, dotted when nested |

```json
{
  "list:markers": {
    "1234:1": { "o": "V", "name": "Marker 1", "position": 0 },
    "1234:2": { "o": "k", "name": "Marker 2", "position": 1 }
  }
}
```

An entry that does not read like a row (not a map, no `o`, an `o` that is not a string, an absurd
sort key) is skipped, never thrown on: a peer of another version can add what this code does not
know. A field it cannot read leaves that member at its default, and an unknown field on a known row
is left alone rather than stripped.

`examples/crdt_twins` is the running version: its Add marker button appends a complete row on one
peer, both log `twin <A|B> markers=<n> <names>`, and `tests/web/crdt_twins.mjs` presses it in a
browser and reads the line the other replica prints.

## Presence

Each peer can publish its caret and selection, and draw the other peers' over the text. One
`Presence` per shared text does it, next to the editor that writes the local selection:

```cpp
crdt::Presence presence(doc, "markdown", source,
                        crdt::User{"A", core::Color::rgba(0x30, 0xbc, 0xed)});

vb.text_editor(source).caret(presence.mine).peers(presence.others);
```

`caret` hands the editor `presence.mine`, the selection as `{anchor, caret}` in the order they stand
(a backwards selection keeps its direction); `peers` draws `presence.others`, one `text::PeerMark`
per peer with the name and colour that peer published. Nothing is published until the editor first
moves the caret, and a peer with no caret publishes `cursor: null`.

The state travels in Yjs awareness, in the shape the Yjs editor bindings write, so a `y-codemirror`
peer on the other side of a hub reads the same carets and its own show up here:

```json
{"user": {"name": "A", "color": "#30bced", "colorLight": "#30bced33"},
 "cursor": {"anchor": {"tname": "markdown", "item": {"client": 12, "clock": 3}, "assoc": 0},
            "head":   {"tname": "markdown", "item": {"client": 12, "clock": 3}, "assoc": 0}}}
```

`anchor` and `head` are Yjs relative positions (`relativePositionToJSON`), as objects rather than
strings, so a mark stays on the character it was on when a peer types before it or deletes around
it. A state with no `user.name` or `user.color`, a cursor that is not an object, or a position that
no longer resolves shows nothing and never throws; fields this code does not know travel on
untouched.

Call `tick(now_ms)` from the app's periodic work, with the clock the `Doc` stamps its awareness
with (steady-clock milliseconds, so a frame-clock callback that fires once a second is the natural
place): it renews this replica's state, which keeps the peers from timing it out, and drops peers
quiet for 30 s, the Yjs default. A peer that comes back with a higher clock is shown again.

`examples/crdt_markdown` wires it: each editor draws the other's caret, and each peer logs
`peers <A|B> <count> <name>@<block>:<byte>...` whenever the peers it sees change, which
`tests/web/crdt_markdown.mjs` reads after typing on the other side.

## Reviewing an agent's edits

An agent that edits a shared text should not write into the user's copy directly. Give it a fork
instead: a second `Doc` holding this one's state, which nothing is wired to.

```cpp
crdt::Doc fork = doc.fork();          // its own client id, gc off, nothing bound
fork.bind_rich_text("text", draft);   // the agent edits `draft` like any peer
```

`fork()` copies through `encode_state_as_update`, so the fork starts from what this replica holds
now, keeps its deleted content (a review has to show what the agent removed), and tells nobody: no
update goes out, and the original does not change until one side's update is applied to the other.
An edit on either side stays there.

`doc.review(fork, key)` then says what the agent changed, for a key bound with `bind_text` or
`bind_rich_text`:

```cpp
crdt::Review review = doc.review(fork, "text");

vb.text_view(review.document());   // added text green, removed text struck through
review.size();                     // how many changes are left
review.changes()[i].kind;          // inserted, deleted or formatted
review.changes()[i].range;         // where it is in review.document()
review.accept(i);                  // or reject(i), accept_all(), reject_all()
```

- `document()` is the text both would read: the original's, with the agent's additions marked
  `Style::inserted` and its removals put back marked `Style::deleted`; a change to a word's
  formatting is marked too, and keeps the formatting the agent gave it.
- The user keeps the original the whole time. A review is built from the original's state now, and
  rebuilt on every action, so what the user typed in the meantime is not a change, and a deletion
  the user already made by hand no longer shows.
- Accepting a change edits the original as the user could have: a local edit of the bound
  `Document`, which reaches the peers and which Ctrl+Z takes back. Rejecting one only drops it.
- A settled change stays settled: it is remembered by the ids of the items the agent wrote there, so
  it neither shows again nor gets written twice. One insertion is one change even when it arrives as
  several runs.
- Keep both `Doc`s alive while the review lives: every action rebuilds it from the original and the
  fork. Drop the fork after the review, to discard whatever is left.

The review is a snapshot, not a widget. Show `review.document()` where the editor was, and call
`accept` or `reject` from the buttons around it; a text `View` draws the marks, and the
`Style::inserted` and `Style::deleted` colors come from the theme (`text_inserted`, `text_deleted`).

`examples/crdt_review` is the whole loop: an agent that bolds a word, deletes another and adds a
line in a fork, one button per change with previous and next, accept all and reject all, and the
log lines `review agent`, `review open` and `review original` that `tests/web/crdt_review.mjs`
reads as it accepts every change and checks the original hashes like the agent's copy.

## Over the network

These classes carry a `Doc` over a network. They are
`crdt::Hub` and `crdt::Client`: both speak the y-protocols sync messages, so the other end can be
any Yjs implementation. `Hub` comes with `prism-net`; `Client` exists both natively and in the
browser.

`crdt::Room` is the relay underneath both: a `Doc`, and peers that are each an id and a
`send(bytes)` function. `join` makes the room speak first, `receive` applies the sender's message
and relays it to the other peers, `leave` forgets one. When your transport is not cpp-httplib — a
board's `esp_https_server`, a socket library of your own — drive a `Room` yourself, on the logic
thread.

A hub serves one `Doc` on one port: a WebSocket route that answers every path, so every connection
shares that `Doc`, and, when `static_dir` is set, the directory the page that joins it was built
into. That directory is relative to the working directory, so a desktop run serves `./web`: copy or
symlink the browser build there (a board's hub ignores it and serves its embedded page).

```cpp
crdt::Hub hub(experiment.doc, {.port = 8000, .static_dir = "web"});
std::printf("ws://127.0.0.1:%d/room\n", hub.port());   // port 0 picks a free one
```

A peer joins with a `Client`:

```cpp
crdt::Client client(experiment.doc, "ws://127.0.0.1:8000/room");
```

Both carry bytes across threads: socket threads only enqueue what arrived, the `Doc` stays on the
logic thread. So both need draining there, and `set_waker` is how the logic thread learns it has
something to do:

```cpp
const auto drain = [&client] { client.drain(); };
client.set_waker([poster = ctx.poster(), drain] { poster(drain); });
ctx.post_deferred(drain);   // covers what arrived before the waker existed
```

`examples/crdt_pair/model.hpp` has exactly that as `drain_on_logic_thread()`, used by every main
that owns a peer: the in-process pair (`examples/crdt_pair`), a hub (`examples/crdt_hub`), and the
browser page. A `Hub` works the same way: `hub.drain()` applies what clients sent and relays it, and
a hub's own edits leave from that same call.

The other end does not have to be PRISM. `examples/crdt_pair/agent.py` is a short pycrdt program
that joins a room, prints the document as one line of JSON, and can edit one key:

```console
$ python3 examples/crdt_pair/agent.py ws://127.0.0.1:8000/room 0.75
{}
SET gain=0.75
```

The map starts empty because binding never writes, and the agent is a peer like any other: there is
no PRISM code in it.

### What a hub refuses, and what it does not

- It binds `127.0.0.1` unless `Options::host` says otherwise: serving the network is an explicit
  opt-in.
- A browser upgrade must carry an `Origin` the hub knows. An `Origin` equal to the request's own
  `Host` counts only when that host is an IP literal or `localhost`: a DNS-rebinding page reaches
  the port under its own name, so both agree and are refused. Any other page origin has to be listed
  in `Options::allowed_origins`. A native client (ours, pycrdt) sends no `Origin` at all, and no
  page can forge the absence, so that is accepted.
- A served page carries `Cross-Origin-Opener-Policy: same-origin` and
  `Cross-Origin-Embedder-Policy: require-corp`, which the threaded wasm build needs for shared
  memory.
- There is no authentication yet: anyone who can reach the port can join. `hub.hpp` marks where the
  missing token goes: a per-session value in the URL, checked before the upgrade, once a hub is
  exposed beyond one machine.
- A client that stops reading is dropped instead of being allowed to stall the logic thread: its
  outgoing queue is bounded by bytes, and the socket has a write timeout.

### The browser

The browser build hosts the same model with nothing to install: ycpp is plain C++ and builds with
the rest of the wasm target. Publishing the page is the opt-in:

```console
$ meson setup builddir-wasm --cross-file <wasm cross file>
$ PRISM_WEB_CRDT=1 scripts/build_web_site.sh builddir-wasm _site
```

`examples/crdt_pair` builds a page instead of its two desktop windows in the browser, and
`scripts/build_web_site.sh` publishes that page only with `PRISM_WEB_CRDT=1`: a page that joins a
hub is only useful next to one. `examples/crdt_twins` and `examples/crdt_markdown` need no hub, so
their pages are published whenever they were built.

The desktop peer is `examples/crdt_hub`: one window, its `Doc` served on port 8000, and `./web` as
the static directory: copy or symlink the site there:

```console
$ ln -s _site web        # or: cp -r _site web
$ builddir/examples/crdt_hub/crdt_hub
$ $BROWSER http://127.0.0.1:8000/
```

The page joins `ws://<page host>/room`, so open it from the hub that served it, and both sides edit
the same `Mixer`. `Hub::Options::host` is the one-word opt-in to listening beyond loopback, when
another machine has to reach it (`.host = "0.0.0.0"` in `crdt_hub`'s `main.cpp`).

## What syncs

| Type | Travels |
|---|---|
| `crdt::Field<T>` | yes, once a `Doc` binds it |
| `text::Document` | yes, once a `Doc` binds it with `bind_text` (the characters) or `bind_rich_text` (their formatting too) |
| `Derived` | no: it is recomputed on each peer from what arrived |
| `Shared`, `Channel`, `Latest` | no: fast local streams, cross-thread, never durable |
| `core::Field<T>` | no: local by construction, and the marker that says so |
| `crdt::List<T>` | yes, once a `Doc` binds it with `bind_list` |

## What to know before you share a field

- An invariant across two fields (`min <= max`) can break after a merge. Keep such a pair in one field, or repair it in an `observe` handler.
- `crdt::Field<std::string>` is last-writer-wins on the whole string. Character-level merging needs a shared `text::Document` (`Doc::bind_text`, above).
- An enum travels by its enumerator name, so a peer with a different numbering reads the same value.
- Integers beyond 2^53 travel as decimal text, so a JavaScript peer does not lose them.
- Concurrent writes to one field are resolved by Yjs: every peer ends with the same value, not necessarily the last one typed.

## Enabling it

| Part | Meson option | Link with |
|---|---|---|
| The flavor | `-Dcrdt=auto` (the default; `-Dcrdt=disabled` turns it off) | `prism_crdt_dep` |
| The engine | (with the flavor) | ycpp, from the pinned `subprojects/ycpp.wrap` |

`auto` builds it on every target: desktop, browser and bare metal. The engine is ycpp, a
Yjs-compatible CRDT in plain C++, so no Rust toolchain enters the build. Everything is behind
`prism_crdt_dep`: a program that does not link it never sees the engine, and no engine type appears
in a PRISM header.

## A complete example

`examples/crdt_pair/` is two windows of one model in one process, each window its own `Doc`, the two Docs wired as above. Its struct is the whole of the crdt API in use:

```cpp
namespace model = prism::crdt;
enum class Mode { idle, run, hold };

struct Marker {                       // a list item: its fields are what travel
    model::Field<std::string> name{};
    model::Field<double> position{0.0};
};

struct Mixer {
    model::Field<ui::Slider<double>> gain{
        {.value = 0.5, .min = 0.0, .max = 1.0, .step = 0.01, .label = "Gain"}};
    // ch1..ch4: model::Field<ui::Slider<int, ui::Orientation::Vertical>>, 0..100
    model::Field<ui::Dropdown<Mode>> mode{{.value = Mode::idle}};
    model::Field<bool> armed{false};
    model::Field<int> claps{0};
    model::List<Marker> markers{};    // rows, each field merging on its own

    core::Field<ui::Button> clap{{.text = "Clap"}};   // never bound: this window alone
    core::Field<ui::Label<>> ch1_label{{.value = "1"}};

    model::Doc doc;

    void attach(app::AppContext&) {
        model::bind(doc, *this);        // without reflection: doc.bind("gain", gain), ...
    }

    void view(app::ViewBuilder& vb);
};
```

Drag the gain in one window and the other follows, still labelled with its own range. The Clap
button itself is a `core::Field` and never bound, while the count it increments is shared: a local
control driving a shared value. That is the point of the flavor — what is shared, and what is not,
is written in the type. Two claps at once on two peers count once, since the count is a register.
The marker list is the other shared shape: Add marker appends a complete row, both windows show it,
and clicking a row removes it on both.

With `examples/crdt_hub/` it is one window instead, its `Doc` the room a hub serves: a browser peer
built from the same model joins it (see [Over the network](#over-the-network)).
