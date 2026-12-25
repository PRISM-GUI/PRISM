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

Destroying the terminal ends its program.

### On Windows

`run` needs Windows 10 1809 or later (it uses ConPTY); before, it says it is not supported.
It has been tried with Wine only so far, never on a real Windows.

- The program is looked up in `PATH`, never in the current folder. `.exe` and the like may be left out.
- A batch file (`.bat`, `.cmd`) is run by `cmd.exe`. Its arguments are quoted so that they start no other command.
  One with a line break is refused.
- What the program prints reaches the terminal as UTF-8. A program that writes bytes in another encoding
  than its console's shows wrong letters, as in any other terminal: `chcp 65001` sets it to UTF-8.
- `busy()` counts every program the shell started that still runs, one with a window of its own too.
- `stop()` ends every program in the terminal, those in the background too. A program with a window lives on,
  unless the shell takes more than a second to end.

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
On Windows (x86_64) it takes the DLL Ghostty publishes instead, and needs no Zig: `ghostty-vt.dll` goes beside your program.
Without Zig it is left out, and nothing else changes. The Python packages include it.
In your Meson build, add `prism_terminal_dep` to your program's dependencies.

## Limits

- Not in the browser, on boards, or on Windows on Arm.
- The cursor blinks when the program asks for it, until nothing moved it for 24 seconds.
- Images are not shown.
- A character the fonts lack shows as a box.
