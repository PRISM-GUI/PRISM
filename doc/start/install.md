# Install and build

This page gets PRISM built and its examples running, on the desktop and in the browser.

## Which path are you on?

<img src="../diagrams/install-paths.svg" alt="Five rows: look at the demos, build the examples, build your own program from a wrap file, build for the browser, build for a board — with what each one leaves you holding" width="900"/>

*Five ways in. Each is one section below; the board row lives on [Embedded boards](../project/embedded.md).*

- **Just looking:** the [live demos](https://prism-gui.github.io/PRISM/) need no install.
- **Building PRISM itself**, to run the examples and the tests: [Build and test](#build-and-test).
- **Your own program on the desktop:** [Use PRISM in your project](#use-prism-in-your-project).
- **In a browser:** [In the browser](#in-the-browser).
- **On a board:** [Embedded boards](../project/embedded.md). Its options matter more than
  the ones below.

## What you need

- [Meson](https://mesonbuild.com) 1.5 or newer, and Ninja.
- A C++ compiler from the table below.
- Nothing else: Meson fetches every dependency (SDL3, stdexec, fmt, doctest, magic_enum, Glaze).

| Compiler | Reflection | What you write |
|---|---|---|
| GCC 16 or newer | yes, found by the build | nothing: a struct becomes a window |
| GCC 14+, Clang 17+ | no | a short `view()` method per struct |
| Emscripten 6.0.10+ (the browser) | no | a short `view()` method per struct |

Reflection is C++26 static reflection (P2996).
Without it, everything still works: you place the fields yourself in `view()`.
[Your first app](first-app.md) shows both.

## Build and test

```bash
git clone https://github.com/PRISM-GUI/PRISM.git
cd PRISM
meson setup builddir
ninja -C builddir
meson test -C builddir
```

Then run an example:

```bash
./builddir/examples/tour/01_struct_to_ui
./builddir/examples/widget_gallery/widget_gallery
```

## Build options

Pass them to `meson setup`, as in `meson setup builddir -Dexamples=disabled`.
For PRISM as a subproject, prefix the name: `-Dprism:tests=disabled`.

The tables below split the options by what they do, and each one's third column says what its
group adds, or decides, or saves. Every option defaults to `auto` unless its row says otherwise.

What gets built:

| Option | Default | What it adds |
|---|---|---|
| `examples` | auto | the example apps |
| `tests` | auto | the C++ and Python test suites |
| `benchmarks` | auto | the benchmarks |
| `python_module` | auto | the Python module |
| `prism_debug_tools` | auto | the live inspector on Ctrl+Shift+I |
| `http` | auto | `prism-net`: HTTP requests (not in the browser) |
| `io` | auto | `prism-io`: TCP and serial ports (not in the browser) |
| `markdown` | auto | `prism-markdown`: Markdown into a document |
| `syntax` | auto | `prism-syntax`: syntax colours from KDE's definitions |
| `terminal` | auto | `prism-terminal`: the terminal widget. Needs Zig 0.17, but not on Windows |
| `crdt` | auto | `prism-crdt`: fields and texts shared between programs |
| `webgpu` | disabled | the WebGPU renderer, see below |

`auto` builds a part when Meson finds what it needs.
The first four are for PRISM's own project: inside yours, `auto` leaves them out.

Where it runs:

| Option | Default | What it decides |
|---|---|---|
| `sdl` | auto | the SDL backend, the Python bindings, the tests, the examples and the benchmarks. Off on a bare-metal host, where there is no SDL |
| `freertos_port` | auto | PRISM's own FreeRTOS kernel and POSIX layer (`ports/`). Disable it when your SDK brings its own, as ESP-IDF does |

A board build usually passes `-Dsdl=disabled` too: without a window, there is nothing for the
SDL backend to do.

Flash, RAM and profiling:

| Option | Default | What it changes |
|---|---|---|
| `fmt_locale` | true | off drops `{fmt}`'s `{:L}` path and libstdc++'s locale facets: about 184 KiB on a Cortex-M build |
| `line_breaking` | `unicode` | `simple` drops libunibreak's tables (about 100 KiB) and keeps spaces, hyphens and CJK breaks |
| `embedded_bold_face` | true | off drops the bold embedded face (about 20 KiB); bold text is drawn in the regular face |
| `profiling` | disabled | compiles the `PRISM_PROFILE_*` marks in, with a global recorder |
| `profiling_events` | 65536 | events in each thread's ring |
| `profiling_threads` | 32 | thread rings |

[Embedded boards](../project/embedded.md) explains the three size options, and when each one
pays.

## Use PRISM in your project

PRISM builds from source inside your project. There is no pkg-config file, and `meson install`
installs no headers: it is a subproject, and your build compiles it.

### The template writes it for you

From a PRISM checkout, install the tool and generate a project:

```bash
uv tool install --from ./tools/prism-cli prism-cli
prism new hello_prism
cd hello_prism
meson setup builddir
meson compile -C builddir
./builddir/hello_prism
```

`prism new` writes the wrap file, the `meson.build`, a model with a few widgets, a test, and a
README. Without `--defaults` it asks what to name the app, which licence to use, and whether to add
a board target.

[The `prism` tool](tooling.md) has every command, including `prism update` for keeping the project
in step with the template.

### By hand

Three files and two commands.

```text
my_app/
  meson.build
  main.cpp
  subprojects/prism.wrap
```

`subprojects/prism.wrap` fetches PRISM:

```ini
[wrap-git]
url = https://github.com/PRISM-GUI/PRISM.git
revision = main
```

`main` is the branch. Write a release's tag instead, `v0.1.18` for one, if you want a build that does
not move.

`meson.build` links it:

```meson
project('my_app', 'cpp', default_options : ['cpp_std=c++26'])

prism_dep = subproject('prism').get_variable('prism_dep')

executable('my_app', 'main.cpp', dependencies : prism_dep)
```

```bash
meson setup builddir
ninja -C builddir
```

`prism_dep` brings the whole framework and the default window backend. It also carries the flags
the headers need (`-freflection` on a compiler that has it, and the `PRISM_*` defines), so your
targets compile the way PRISM's own do.

Your code includes one header:

```cpp
#include <prism/prism.hpp>
```

[Your first app](first-app.md) is a `main.cpp` that goes in this layout as it is.

### What your program pays for

`prism_dep` is the widgets, their layout and the window: some 5 MB for the widgets and 8 for the window with SDL,
in a release build. The rest is in libraries of its own. One is built when your program links it, and only then:

```meson
prism = subproject('prism')
executable('my_app', 'main.cpp', dependencies : [
  prism.get_variable('prism_dep'),
  prism.get_variable('prism_markdown_dep'),
])
```

| Link | For | Brings |
|---|---|---|
| `prism_markdown_dep` | Markdown pages, see [Documents](../widgets/documents.md) | cmark-gfm |
| `prism_syntax_dep` | syntax colours for some 300 languages, see [Code](../widgets/text/code.md) | pugixml, PCRE2 |
| `prism_terminal_dep` | a [terminal](../widgets/text/terminal.md) | Ghostty's engine: four minutes of processor time to build |
| `prism_crdt_dep` | [shared fields](../integrations/crdt.md) | ycpp |
| `prism_net_dep` | [HTTP](../integrations/http-and-io.md) | cpp-httplib, OpenSSL when there is one |
| `prism_io_dep` | [TCP and serial ports](../integrations/http-and-io.md) | Asio |

What a library brings is fetched in any case, and a few small C libraries are compiled (some fifteen seconds of processor time). An
option leaves it out altogether: `subproject('prism', default_options : ['crdt=disabled'])`.

`prism_core_dep` is the widgets without a window, for a test or for a board.

Your own files compile faster with a narrower header than `prism/prism.hpp`:
[What to include](../widgets/index.md) says which.

## In the browser

The same code builds for the web with [Emscripten](https://emscripten.org).
Upstream Clang has no reflection, so each struct needs a `view()` there.

```bash
source /path/to/emsdk/emsdk_env.sh
meson setup builddir-wasm --cross-file cross/wasm32-emscripten.ini
ninja -C builddir-wasm
meson test -C builddir-wasm        # the tests run under node
emrun builddir-wasm/examples/widget_gallery/widget_gallery.html
```

Anything that links `prism_dep` gets the browser setup for free:
SDL3 from Emscripten's ports, the fonts bundled in, and JSPI so the event loop can wait without
freezing the page.

Two things the page needs:

- PRISM uses threads, so the server must send the COOP and COEP headers. `emrun` does.
- JSPI needs Chrome 137+, Firefox 153+ or Safari 27.

The [live demos](https://prism-gui.github.io/PRISM/) are this build of the examples.
`scripts/build_web_site.sh` builds the same site on your machine.

## The WebGPU renderer (experimental)

PRISM draws with SDL's renderer by default.
A build with `-Dwebgpu=enabled` adds a WebGPU renderer, on Linux and macOS.
Pick it for one run with an environment variable:

```bash
meson setup builddir -Dwebgpu=enabled
PRISM_RENDERER=webgpu ./builddir/examples/model_notes/model_notes
```

Or pick it in code, on a backend you create yourself:

```cpp
auto backend = app::Backend::software({.renderer = app::Renderer::WebGpu});
auto& window = backend.create_window({.title = "Notes"});
app::model_app(backend, window, notes);
```

Only the drawing changes: windows, input and the clipboard stay SDL's.
Without a GPU, Mesa's software Vulkan (lavapipe) works too.
A window that cannot get a WebGPU surface falls back to SDL's renderer, with a warning.

## The C++ features PRISM uses

| Feature | Used for | Required |
|---|---|---|
| Static reflection (P2996) | a window from a struct | no: `view()` is the fallback |
| `std::execution` (P2300) | the event loop | yes, through stdexec |
| Concepts | picking a widget for a type, geometry types | yes |
| `std::expected` | errors returned, not thrown | yes |
| Designated initializers | `{.value = 0.5, .max = 1.0}` | yes |
| magic_enum | a dropdown for an enum | only without reflection, as clangd reads the headers |
