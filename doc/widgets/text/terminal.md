# Terminal

`term::Terminal` shows a shell, or any program made for a terminal: vim, htop, less, a coding agent.
It is a [block](../../concepts/blocks.md): place it with `vb.block(term)`.

```cpp
#include <prism/terminal/terminal.hpp>

struct Shell {
    term::Terminal term;

    void view(app::ViewBuilder& vb) { vb.block(term); }
};

int main() {
    Shell shell;
    if (!shell.term.run({.command = {"bash"}})) return 1;
    app::model_app("Terminal", shell);
}
```

<img src="../../screenshots/terminal.svg" alt="A terminal with a coloured prompt, a git log and a table" width="520"/>

In Python:

```python
class Shell(prism.Model):
    term = prism.terminal()

    def view(self, vb):
        vb.terminal(self.term)

shell = Shell()
shell.term.run(["bash"], cwd="/tmp")
prism.run(shell)
```

It fills the space it is given, and its columns and rows follow.
Show it in one place at a time: its grid has one size.

## Running a program

| Call | What it does |
|---|---|
| `run({.command, .folder, .environment})` | Starts a program here, in place of the one before. Returns why it could not. |
| `on_exit(fn)` | Calls `fn(code)` once it ended and everything it printed was read. |
| `running()` | Whether it still runs. |
| `busy()` | Whether the shell is running a command. Ask before closing. |
| `stop()` | Hangs up, as closing a terminal window does. |

`run` works on Linux and macOS. Destroying the terminal ends its program.

## Feeding it yourself

What runs at the other end can be anything: a remote session, a serial port, a test.
Without `run`, you carry the bytes.

```cpp
term.on_input([&](std::string_view bytes) { port.send(bytes); });
term.on_resize([&](term::GridSize size) { port.resize(size.columns, size.rows); });
term.feed(received);   // from any thread
```

`feed` may cut the output anywhere, even inside an escape code.
When a program prints faster than the window reads, `feed` makes its caller wait, a second at most.
Do not call it with a lock your callbacks need.

## Keys

While it has the focus the terminal gets every key, Tab, Escape, Ctrl+C and Ctrl+W included.

- Copy and paste are Ctrl+Shift+C and Ctrl+Shift+V. On a Mac they are Cmd+C and Cmd+V,
  and every other key with Cmd stays the app's.
- Ctrl+Shift+F finds text in the scrollback and the screen (Cmd+F on a Mac).
  Enter goes to the match above, Shift+Enter to the one below, Escape closes.
  `open_find()` does the same from your code.
- `TerminalOptions::app_keys` lists the other keys left to the app; `set_app_keys` changes them while it runs.
  By default: Ctrl+Shift+P and Ctrl+\`.

On a Mac, Option with a letter or a digit types what the keyboard says, `{` or `|` on many of them,
as in every other app. Elsewhere Alt+b reaches the program as Meta+b.

`focus()` gives it the keyboard.

## Mouse

- Dragging selects. A double click selects a word, a triple click a line.
- The wheel scrolls back through the last 10,000 lines (`scrollback_lines`).
  Typing returns to the end.
- Ctrl+click opens a web address. `on_link(fn)` gets what was clicked first, a link or the word there,
  to open a file name for instance. Answer `false` for what is not yours.
- A program that asks for the mouse gets it. Shift keeps it for the selection.

## What a program says

`title` and `status` are states: observe them.
`status` is what coding agents report: working, blocked, done.

| Call | When |
|---|---|
| `on_bell(fn)` | The program rang the bell. |
| `on_copy(fn)` | It set the clipboard. |
| `on_risky_paste(fn)` | A paste would run several lines at once. Ask, then `paste(text)`. |

A program can set the clipboard but never read it.

## Building it

The terminal is Ghostty's engine, written in Zig.
PRISM builds it when it finds Zig 0.17: `pip install "ziglang==0.17.*"` is enough.
Without Zig it is left out, and nothing else changes. The Python packages include it on Linux and macOS.
In your Meson build, add `prism_terminal_dep` to your program's dependencies.

## Limits

- Not on Windows yet, nor in the browser or on boards.
- The cursor blinks when the program asks for it, until nothing moved it for 24 seconds.
- Images are not shown.
- A character the fonts lack shows as a box.
