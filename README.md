<p align="center">
  <img src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/logo/logo.png" alt="PRISM logo" width="500"/>
</p>

<h3 align="center">Persistent Rendering &amp; Interactive Scene Model</h3>

<p align="center">
  A from-scratch C++26 GUI framework. Write a struct, get a UI.<br/>
  The renderer runs on its own thread, so slow app code never freezes the window.
</p>

<p align="center">
  <a href="https://github.com/PRISM-GUI/PRISM/actions/workflows/ci.yml"><img src="https://github.com/PRISM-GUI/PRISM/actions/workflows/ci.yml/badge.svg" alt="CI"/></a>
  <a href="https://prism-gui.github.io/PRISM/"><img src="https://img.shields.io/badge/live%20demos-in%20your%20browser-8250df" alt="Live demos"/></a>
  <a href="https://prism-gui.readthedocs.io/"><img src="https://readthedocs.org/projects/prism-gui/badge/?version=latest" alt="Documentation"/></a>
  <img src="https://img.shields.io/badge/C%2B%2B-26%20%7C%2023-0969da" alt="C++26 | C++23"/>
  <img src="https://img.shields.io/badge/license-MIT-1a7f37" alt="MIT license"/>
</p>

> [!WARNING]
> PRISM is an R&D project. Nothing here is production-ready yet.

<p align="center">
  <img src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/struct_to_ui.svg" alt="A plain C++ struct on the left and the UI PRISM makes from it on the right: each member's line points at its labelled row (text field, number, checkbox, dropdown, number)" width="860"/>
</p>

```cpp
#include <prism/prism.hpp>
using namespace prism;   // the snippets below assume it: names read core::Field, ui::Slider, app::run

struct Counter {
    core::Field<int> count{42};
    core::Field<std::string> label{"Hello, PRISM!"};
};

int main() {
    Counter counter;
    return app::run(counter, {.title = "My App"});   // C++26 reflection builds the UI
}
```

<p align="center"><img src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/counter.svg" alt="Counter app" width="400"/></p>

**Try it without installing anything:** the [live demos](https://prism-gui.github.io/PRISM/) run the
real examples, compiled to WebAssembly.

## Why PRISM

Qt, GTK and wxWidgets run your code and the renderer on the same thread.
If one callback is slow, nothing else happens.
The window cannot repaint, cannot resize, and looks frozen.

PRISM puts the renderer on a separate thread.
Your code still blocks its own thread, but the window stays alive.

<p align="center"><img src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/diagrams/frame-budget.svg" alt="Timeline: a 40 ms callback freezes a single-threaded toolkit for two frames; in PRISM the render thread keeps serving OS events from the last snapshot" width="900"/></p>

This is an architectural choice, not a tuning trick. It is built in from day one.

## Documentation

The manual is on [prism-gui.readthedocs.io](https://prism-gui.readthedocs.io/en/latest/). It starts with a tour and ends with a
reference for every widget and type, each with an example. Its pages are Markdown in
[`doc/`](https://github.com/PRISM-GUI/PRISM/blob/main/doc/index.md).

| Start | Concepts | Widgets | The app |
|---|---|---|---|
| [Why PRISM](https://prism-gui.readthedocs.io/en/latest/start/why.html) | [The model](https://prism-gui.readthedocs.io/en/latest/concepts/model.html) | [All widgets](https://prism-gui.readthedocs.io/en/latest/widgets/index.html) | [Windows](https://prism-gui.readthedocs.io/en/latest/app/windows.html) |
| [Install](https://prism-gui.readthedocs.io/en/latest/start/install.html) | [Views and layout](https://prism-gui.readthedocs.io/en/latest/concepts/views.html) | [Controls](https://prism-gui.readthedocs.io/en/latest/widgets/controls.html) | [Themes](https://prism-gui.readthedocs.io/en/latest/app/themes.html) |
| [Your first app](https://prism-gui.readthedocs.io/en/latest/start/first-app.html) | [Blocks](https://prism-gui.readthedocs.io/en/latest/concepts/blocks.html) | [Tables, trees, lists](https://prism-gui.readthedocs.io/en/latest/widgets/data.html) | [Settings](https://prism-gui.readthedocs.io/en/latest/app/settings.html) |
| [Examples](https://prism-gui.readthedocs.io/en/latest/start/examples.html) | [Threads](https://prism-gui.readthedocs.io/en/latest/concepts/threads.html) | [Text and code](https://prism-gui.readthedocs.io/en/latest/widgets/text.html) | [Python](https://prism-gui.readthedocs.io/en/latest/integrations/python.html) |

## What is in the box

**[Controls](https://prism-gui.readthedocs.io/en/latest/widgets/controls.html).** Buttons, sliders, text fields, colour, date and time pickers, menus, dialogs and
[docked panels](https://prism-gui.readthedocs.io/en/latest/widgets/docking.html), in a light and a dark theme.

<p align="center"><img width="360" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/modern_light.svg" alt="Tabs, a search field, a slider, a progress bar, check boxes and three buttons, in the light theme"/> <img width="360" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/modern_dark.svg" alt="The same window in the dark theme"/></p>

**[Plots](https://prism-gui.readthedocs.io/en/latest/widgets/graphics/plot.html).** Curves of a million points, bars, spectrograms, timelines and flame graphs.

<p align="center"><img width="420" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/spectrogram.svg" alt="A spectrogram with its colour scale, above a curve over the same time"/> <img width="420" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/timeline.svg" alt="A timeline: what each thread did in a frame of ten milliseconds"/></p>

**[Text and code](https://prism-gui.readthedocs.io/en/latest/widgets/text.html).** A code editor with syntax colours and folding, Markdown pages, and a real
[terminal](https://prism-gui.readthedocs.io/en/latest/widgets/text/terminal.html).

<p align="center"><img width="420" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/code.svg" alt="A code editor with a small C++ program and its map on the right"/> <img width="420" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/terminal.svg" alt="A terminal with coloured git output and a table drawn with lines"/></p>

**[Diagrams](https://prism-gui.readthedocs.io/en/latest/widgets/data/diagram.html)** that lay themselves out, and [node boards](https://prism-gui.readthedocs.io/en/latest/widgets/data/node-board.html) you wire by hand.

<p align="center"><img width="560" src="https://raw.githubusercontent.com/PRISM-GUI/PRISM/main/doc/screenshots/diagram_dark.svg" alt="A diagram of the classes of an editor, in groups, with the arrows between them"/></p>

**[Tables, trees and lists](https://prism-gui.readthedocs.io/en/latest/widgets/data.html)**, with editing, filters and 100,000 rows.

**[Shared documents](https://prism-gui.readthedocs.io/en/latest/integrations/crdt.html).** Several people or programs edit the same fields or text, through
[ycpp](https://github.com/PRISM-GUI/ycpp).

## Examples

[`examples/tour/`](https://github.com/PRISM-GUI/PRISM/blob/main/examples/tour/) is the place to start: five programs of 20 to 40 lines, one idea
each. [`examples/`](https://github.com/PRISM-GUI/PRISM/blob/main/examples/README.md) holds nine complete apps, from a widget gallery to a
synthesizer and a SQL tool, and each one [runs in the browser](https://prism-gui.github.io/PRISM/).

## Python

```bash
pip install prism-gui
```

```python
import prism

class Counter(prism.Model):
    count = prism.field(42)
    label = prism.field("Hello, PRISM!")

prism.run(Counter(), title="My App")
```

The same model as in C++: a class of fields is a window, and any thread may change a field. There are wheels for Linux, macOS
(Apple Silicon) and Windows, for Python 3.12 and later. [The Python guide](https://prism-gui.readthedocs.io/en/latest/integrations/python.html) has the rest.

## Built with PRISM

<p align="center"><a href="https://github.com/PRISM-GUI/candide"><img width="860" src="https://raw.githubusercontent.com/PRISM-GUI/candide/main/docs/pictures/overview.png" alt="Candide, a code editor made with PRISM: a tree of files, an editor, a list of tests and a chat with an agent, in docked panels"/></a><br/>
Candide, a code editor written in Python on PRISM</p>

| Project | What it is |
|---|---|
| [Candide](https://github.com/PRISM-GUI/candide) | a code editor where AI agents work beside you, in Python on PRISM |
| [prism-mp3-player](https://github.com/PRISM-GUI/prism-mp3-player) | an MP3 player with a click wheel, on the desktop and on an ESP32 board |
| [prism-esp32](https://github.com/PRISM-GUI/prism-esp32) | PRISM on the ESP32-S31-Korvo-1, with images ready to flash |
| [prism-stm32](https://github.com/PRISM-GUI/prism-stm32) | PRISM on the STM32H7B3I-DK and the STM32F746G-DISCO |

On a board, the app code stays the same: [embedded](https://prism-gui.readthedocs.io/en/latest/project/embedded.html) says what changes around it.

## Building

You need **Meson ≥ 1.5** and a recent C++ compiler.
All dependencies are fetched as Meson wraps.

```bash
meson setup builddir
ninja -C builddir
meson test -C builddir
```

| Compiler | Reflection | What you write |
|---|---|---|
| GCC 16+ | yes, `-freflection` is auto-detected | nothing: structs become UIs |
| GCC 14+, Clang 17+ | no | one `view()` method per model |

The browser build, the WebGPU renderer and the four entry points are in
[Install](https://prism-gui.readthedocs.io/en/latest/start/install.html).

## License

MIT
