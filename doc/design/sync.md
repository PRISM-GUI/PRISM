# Shared models: the `crdt` flavor

## Why

A PRISM app is a struct of fields. Its views and its behavior are derived from that struct.
That data maps almost one to one onto CRDTs, the merge-without-a-server data types behind
Google-Docs-style co-editing. So a model whose fields are CRDTs gives, without new view code:

- live co-editing: several people, several windows, several devices, one model;
- AI agents as peers: an agent edits the same model, through a library in its own language, and
  its edits show up in the ordinary widgets as they happen;
- offline work that merges later.

This is opt-in. A local app pays nothing for it, and nothing in `core` changes.

## The idea: a second flavor of the model types

`prism::crdt` holds shared versions of the model types, with the same names and the same API:

```cpp
using namespace prism;
namespace model = prism::core;     // local app
namespace model = prism::crdt;     // the same app, shared   (one line changes)

struct Experiment {
    model::Field<double> gain;     // shared once the flavor is crdt
    model::Field<Mode>   mode;
    core::Field<int>     tab;      // always local: spelled out, so the exception is visible
    core::Shared<Sample> live;     // fast streams never sync
};
```

- Users write `core::Field` today (about 540 times in `doc/` and `examples/`), so the flavor
  mirrors `core`. The docs recommend the namespace alias: the swap is then one line.
- `crdt` re-exports the `core` names it does not replace: `Channel`, `Derived`, `Latest`, `Shared`
  and `State`, one using-declaration each (`crdt/flavor.hpp`). It must not write
  `using namespace core`: using-directives chain, so `Field` would become ambiguous for the user.
- Writing both `using namespace prism::core` and `using namespace prism::crdt` is ambiguous. That
  compile error is the guard against mixing them by accident.
- What syncs is decided by type: `Field`, `List` and a bound `text::Document` are durable shared
  state. `Shared`/`Channel` are fast local streams. `Derived` is recomputed on each peer.

## Engine: ycpp

[ycpp](https://github.com/PRISM-GUI/ycpp) is a Yjs-compatible CRDT engine in plain C++23, following
the Yjs sources. Its update format is the Yjs one, so a JavaScript (`yjs`) or Python (`pycrdt`)
program joins a PRISM model with an off-the-shelf library: that is how an agent becomes a peer.
Plain C++ is what lets it run on every target — no Rust toolchain per target, a small flash
footprint, and allocation the caller controls, which a microcontroller needs.

## Approaches considered

| | Choice | Why |
|---|---|---|
| Engine | **ycpp** over our own C++ CRDTs | Peers in Python and JS for free; we do not own a hard algorithm. Plain C++: no toolchain per target, small on flash, allocation under control. |
| | Own C++ CRDTs | Runs everywhere, embedded too; but a protocol nobody else speaks, and the algorithms are ours to get right. Rejected for now. |
| First cut | **Fields only** | Smallest thing proving the flavor swap and echo handling. |
| | Fields + lists | List identity (stable ids, moves) is the hardest mapping; it would slow the first proof. Step 3. |
| | Text first | `Document` positions are `{block, byte}`; mapping them onto the engine is its own project. Step 4. |
| Build | **A `wrap-git` of ycpp**, built by Meson like any other dependency | Plain C++ sources, no cargo step, the same build on every target. |
| | A system `ycpp` | Nobody packages it; breaks "dependencies come from wraps". |

## Step 1 (this design): shared fields

### `crdt::Field<T>`

- Derives from `core::Field<T>`. It adds no state. Every widget, `view_builder` call and
  reflection walk that takes a `core::Field<T>&` works unchanged.
- It is a marker: the type says "this field is shared". A `crdt::Field` that no `Doc` binds
  behaves exactly as a local field (tests, no-reflection builds).
- `T` in step 1: integers, floating point, `bool`, `std::string`, scoped enums, or a widget type
  whose public `value` member is one of those (only that member travels; the widget's own settings
  stay local). Anything else is a compile error naming the supported types.

### `crdt::Doc`

Owns one ycpp document and binds fields to keys of one root map.

```cpp
crdt::Doc doc;                          // one replica
doc.bind("gain", model.gain);           // manual tier: works without reflection
crdt::bind(doc, model);                 // reflection tier: every crdt:: member, by its name

doc.on_update().connect([&](std::span<const std::byte> u) { send(u); });   // local edits, encoded
doc.apply_update(bytes);                                          // a peer's edits
auto state = doc.state_vector();  auto missing = doc.encode_since(peer_state);   // catching up
```

- The `Doc` keeps the connections, not the field. A local `set()` reaches it through the field's
  `on_change`; it writes the key in a ycpp transaction and emits the encoded update.
- A remote update sets the field with `set()`, so views and `Derived` follow as for a local edit.
  While the `Doc` applies it, its own change handler ignores the field: no echo back out.
- Nested structs (reflection tier) become dotted keys in the root map, `in.on`, `in.deeper.x`, not
  nested maps: two replicas each creating the same nested map keep one of the two, and lose the
  other's edits with it, while a dotted key merges like any other key.
- Binding never writes. A key the map already holds takes the map's value, so joining a session
  loads its state; an absent one leaves the field alone. Defaults live in the code, so every peer
  starts from the same ones, and a peer that binds before catching up can never push its default
  over a value somebody edited. Only a real local change reaches the map.
- Encoding, chosen so a Python or JS peer reads it naturally: numbers as Yjs numbers (integers
  beyond 2^53 as strings), `bool`, strings, **enums by name** (core's enum helpers), not by value.
- Logic thread only, like every model value. Bytes from a network thread arrive through a
  `Channel` and are applied on the logic thread (step 2).
- Concurrent writes to one field: Yjs resolves them, every peer ends with the same value.

### Build

- `option('crdt', type: 'feature', value: 'auto')`: on everywhere — desktop, browser and bare
  metal alike — because ycpp is plain C++ and needs no toolchain of its own.
- `subprojects/ycpp.wrap` pins the engine; Meson builds it like any other dependency and links it
  into a new `prism-crdt` library. ycpp's types never appear in PRISM headers.
- `include/prism/crdt/` (`field.hpp`, `doc.hpp`, `flavor.hpp`), `src/crdt/doc.cpp`.

### Tests

- Two `Doc`s in one process, updates passed by hand: a set on one reaches the other; each
  supported type survives the round trip; an enum travels by name.
- No echo: applying a remote update emits no local update.
- Concurrent sets on both sides, then exchange: both converge to the same value.
- Joining: a fresh `Doc` catching up from `encode_since` gets the existing values.
- The flavor swap: a test model written against `namespace model = ...` compiles and passes its
  field tests in both flavors.
- Unbound `crdt::Field` behaves as `core::Field`.

### Proof app

`examples/crdt_pair/`: one struct, two windows in one process, each with its own `Doc`, wired by
passing updates. A value typed in one window shows in the other.

## Later steps

2. **Network and an agent peer.** Designed below, in "Step 2".
3. **On the board.** Designed below, in "Step 3": the same pieces on a microcontroller, reached
   over its own access point.
4. **`crdt::List<T>`.** Done: a ycpp array with stable ids inside, the index API unchanged
   (`Doc::bind_list`).
5. **Shared documents.** Done: `Doc::bind_text` and `bind_rich_text` take a `text::Document`;
   `bind_rich_text` carries the spans and the block kinds in the shape
   a y-quill page writes (doc/integrations/crdt.md, "Shared rich text"), `{block, byte}` positions
   converted at the edge.
6. **Undo per peer** (done: `Doc::undo` reverts *my* edits only, through ycpp's undo manager),
   **presence** (done: `on_awareness`, `set_awareness_state`, `check_awareness`, and
   `include/prism/crdt/presence.hpp`; Yjs awareness, not the document), **agent forks** (done:
   `Doc::fork` and `crdt::Review` show an agent's edits marked over the original and take each one
   into it, doc/integrations/crdt.md, "Reviewing an agent's edits").

## Step 2: over the network, and in the browser

Goal: the desktop `crdt_pair` model, a browser tab running the same model as WASM, and a Python
`pycrdt` script all edit one document live. This is the ESP32 demo minus the board: the board
later plays the desktop's part (serve the page, relay updates, run its own replica).

### The protocol: y-sync over WebSocket

The standard Yjs one (`y-protocols/sync`), so `y-websocket` and `pycrdt-websocket` clients join
unchanged. A WebSocket binary message is a var-uint message type, then its body:

- type 0 = sync. Sub-type 0 *SyncStep1* (my state vector), 1 *SyncStep2* (an update: what you
  lack), 2 *Update* (a live edit). Each payload is a var-uint length then the bytes.
- type 1 = awareness (presence): ignored in step 2, never an error.

On connect each side sends SyncStep1; a SyncStep1 is answered with SyncStep2
(`encode_since(their_state)`); SyncStep2 and Update are applied. A local edit goes out as Update.

### Pieces

- **`crdt::SyncSession`** (pure, no socket): wraps a `Doc` and a `send(bytes)` function; `start()`
  sends SyncStep1, `receive(bytes)` handles one message, local updates go out through `send`.
  Encoding and decoding are free functions, unit-tested against byte strings taken from Yjs.
  Any transport (desktop, browser, ESP-IDF) is a thin shell around it.
- **`crdt::Hub`** (desktop, over cpp-httplib's WebSocket server, already a dependency through
  `prism-net`): one HTTP port that serves a static directory (the WASM page, with the
  COOP/COEP headers threads need) and a WebSocket route that answers every path: one room per hub,
  every connection sharing its `Doc`. It relays each client's
  updates to the others and holds one `Doc` of its own, so a late joiner catches up from it and
  the desktop app's own model is a peer like the others.
- **`crdt::Client`**: a client session, `Client(doc, "ws://host:port/room")`. Native: cpp-httplib's
  WebSocket client. Browser: `emscripten/websocket.h`. Same API; the browser's is the one the WASM
  page uses.
- **Threading:** sockets run on their own threads; received bytes cross to the logic thread through
  a `Channel`, and local updates leave through one. `Doc` stays logic-thread only.

### crdt in the browser build

Nothing extra: ycpp is plain C++, so the wasm toolchain builds it with the rest of PRISM, threads
and shared memory included.

### The agent

`examples/crdt_pair/agent.py`: `pycrdt` + `pycrdt-websocket` join the hub's room, print the map,
and set `gain` every second. A test runs it against a hub when `pycrdt` is installed.

## Step 3: on the board

The board is a hub with a screen: it runs its own access point, serves the page, relays the room,
and edits the same model from its touchscreen. Nothing in the protocol changes, only the transports.

- **`crdt::Room` is the relay without sockets.** A `Doc` and a map of peer ids to `send(bytes)`
  functions; `join` makes the room speak first (a SyncStep1), `receive` applies the sender's
  message and passes a SyncStep2 or Update on to the other peers, never back to the sender, and
  `leave` forgets a peer so a browser that dropped mid-message costs no further sends. Desktop
  `Hub` drives one over cpp-httplib; the board's server drives one over ESP-IDF's
  `esp_https_server`. The logic-thread rule is unchanged: socket tasks only queue bytes.
- **Its own access point, at 192.168.4.1.** SoftAP, not station mode: a phone or laptop joins the
  board's network and loads the page from the board, with no router in between.
- **HTTPS, with a certificate made at build time.** The page needs threads, and a browser hands the
  threaded WASM build its shared memory only in a secure context; `http://192.168.4.1` is not one.
  The self-signed certificate costs a one-time browser warning, which is fine on the board's own
  network.
- **The page ships in the app image, gzipped.** There is no filesystem to mount a bundle from, so
  the build embeds it and the server answers with it already compressed.
- **ycpp comes from the same wrap, cross-built.** ESP-IDF builds the same plain C++ sources as
  the desktop: same engine, same version, no extra step.

## Restrictions users must know

- An invariant across two fields (`min <= max`) can break after a merge. Keep such pairs in one
  field, or repair them in an `observe` handler.
- `crdt::Field<std::string>` is last-writer-wins on the whole string. Character-level merging is a
  bound `text::Document` (`Doc::bind_text`).
- A `crdt::Field` holds a scalar: an integer, a float, a bool, a `std::string`, a scoped enum, or a
  widget whose `value` is one. It cannot hold a struct (`bind_under` static_asserts). Share a struct
  as `crdt::Field` members, or as items of a `crdt::List`, whose struct items travel one field at a
  time.

## Non-goals

- Making `core` types CRDT-aware, or any cost for apps that do not use `crdt`.
- A server in the core types: `Doc` knows nothing of sockets. Peers exchange updates through a
  transport, and `crdt::Hub` (a `crdt::Room` over cpp-httplib) is one.

## Left to the builder

None of these is open now: `subprojects/ycpp.wrap` pins the revision (`b54d89c`), the echo guard
and the number encoding live in `src/crdt/doc.cpp`, and the re-export list is
`include/prism/crdt/flavor.hpp`.
