# Browser tests

Scripts that drive a built example page in a real browser. They are not part of `meson test`: they
need a wasm build, a static server and a Chromium binary.

## crdt_twins.mjs

`examples/crdt_twins` shows two Mixers, each with its own CRDT document, kept in step by the
y-protocols sync. The example logs every change of a synced field as one line on stdout, and the wasm
shell sends stdout to `console.log`:

```console
twin A gain=0.51
twin B gain=0.51
```

The marker list logs as its count and the names in the order that replica holds them:

```console
twin A markers=1 Marker 1
twin B markers=1 Marker 1
```

The script moves one slider, then asserts that both replicas logged the same new value, `twin A
gain=…` and `twin B gain=…` within 3 s and in either order, adds a row to the shared list on the
left-hand replica and asserts both log the same list, then does the other direction on the
right-hand replica.

### Build and serve

```console
$ meson setup builddir-wasm --cross-file cross/wasm32-emscripten.ini
$ ninja -C builddir-wasm
$ scripts/build_web_site.sh builddir-wasm _site
$ python3 -m http.server -d _site 8080
```

`crdt_twins.html` is published by `build_web_site.sh` whenever the build has it (crdt is on by
default). The page loads `coi-serviceworker.js`, which adds the `Cross-Origin-Opener-Policy` and
`Cross-Origin-Embedder-Policy` headers the threaded wasm build needs and reloads the page once on
the first visit, so any static file server works -- no special headers to configure.

### Run

The script needs `playwright-core` (no browser download: pass the executable) and a Chromium build:

```console
$ npm install playwright-core
$ node tests/web/crdt_twins.mjs http://127.0.0.1:8080/crdt_twins.html \
      ~/.cache/ms-playwright/chromium-1254/chrome-linux64/chrome
```

`--use-angle=swiftshader --enable-unsafe-swiftshader` are set for it, so it renders without a GPU.
It also needs real time: give it up to 20 s to see the app come up.

### What it does

- clicks the canvas, because that is what gives it the keyboard,
- presses Tab to walk the focus ring, which is the widget tree's depth-first order: stop 1 is Peer
  A's gain slider, stop 9 is Peer A's Add marker button, stop 11 is Peer B's first channel fader
  (the marker list takes no stop: its rows are painted values, not widgets),
- presses ArrowRight on a slider (one step, each way) and Enter on Add marker (one new row),
- reads the console: for each press it wants the same new value logged by both replicas within 3 s,
  in either order -- the local field and the one written by the arriving update are two separate
  notifications -- and for the button the same count and the same names.

Exit codes: `0` both directions synced, `1` a step failed (the last console lines are printed),
`2` bad arguments.

## crdt_markdown.mjs

`examples/crdt_markdown` puts one Markdown source in two peers, each a mono source editor and a
rendered preview. Every source change logs the size and a hash of the whole text, so one line tells
what both replicas should hold:

```console
md A 212 4d1c2b0e6a3f9c58
md B 212 4d1c2b0e6a3f9c58
```

The script waits for the sample peer A types at startup to reach B, clicks into A's source, goes to
the end of the document and types `Hello é😀`. Then it types `b`, `a`, `1`, `1` alternately on B and
A, clicking into the other source between keystrokes, and asserts that each edit reaches both
replicas and that their last lines agree.

Build and serve as for `crdt_twins` (`crdt_markdown.html` is published whenever the build has it),
then:

```console
$ node tests/web/crdt_markdown.mjs http://127.0.0.1:8080/crdt_markdown.html \
      ~/.cache/ms-playwright/chromium-1254/chrome-linux64/chrome
```

The non-ASCII characters go through a CDP char event: the browser sends no `keypress` for them, and
the SDL emscripten backend listens for `keypress` only. The emoji arrives as a lone surrogate, which
SDL turns into U+FFFD on both sides; the check is that the replicas agree, not which bytes they hold.

Exit codes are the same: `0` converged, `1` a step failed, `2` bad arguments.
