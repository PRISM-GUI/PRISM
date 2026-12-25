#pragma once
// A terminal as a block: `vb.block(term)`, or a member of a reflected model. It shows the bytes it
// is fed and hands out the bytes its keys and mouse make; what is at the other end (a local
// program, a serial port, a remote session) is the app's.
#include <prism/core/state.hpp>
#include <prism/input/input_event.hpp>
#include <prism/terminal/emulator.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace prism::app {
class AppContext;
class ViewBuilder;
} // namespace prism::app

namespace prism::term {

struct TerminalOptions {
    std::size_t scrollback_lines = 10'000;
    float font_size = 13.f;
    float padding = 6.f;
    // Keys left to the app while the terminal has the focus: it gets every other one, Tab, Escape
    // and Ctrl+W included. Copy and paste are Ctrl+Shift+C and Ctrl+Shift+V, find Ctrl+Shift+F, on
    // a Mac Cmd+C, Cmd+V and Cmd+F; every other key with Cmd is the app's.
    std::vector<input::KeyPress> app_keys = {{input::keys::p, input::mods::ctrl | input::mods::shift},
                                             {'`', input::mods::ctrl}};
};

// A program to run in the terminal.
struct Program {
    std::vector<std::string> command;                // looked up in PATH, then its arguments
    std::filesystem::path folder{};                  // where it starts; empty: the app's own
    std::map<std::string, std::string> environment{};   // added to the app's own (TERM is set already)
};

// Everything but feed() belongs to the logic thread. Shown in one place at a time: its grid has
// one size.
class Terminal {
public:
    explicit Terminal(TerminalOptions options = {});
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    // What the program printed. From any thread; escape codes may be split between calls. When more
    // than a megabyte waits to be read, a caller on another thread waits too, a second at most.
    void feed(std::string_view bytes);
    void read();   // reads what was fed, now; a running app does it by itself

    // Runs a program of this computer here, in place of the one that ran before: it gets the input and
    // the size itself, without on_input or on_resize. Fails when it cannot start. Linux and macOS.
    std::expected<void, std::error_code> run(const Program& program);
    // It ended, and all it printed was read; its exit code, or 128 plus the signal that ended it.
    void on_exit(std::function<void(int)> ended);
    [[nodiscard]] bool running() const;
    [[nodiscard]] bool busy() const;   // the shell run here is running a command
    void stop();                       // hangs up, and forgets it: on_exit is not called

    // The bytes to send to the program: keys, pastes, the mouse, and the terminal's own answers.
    void on_input(std::function<void(std::string_view)> send);
    // The grid's size, each time it changes.
    void on_resize(std::function<void(GridSize)> resized);
    void on_bell(std::function<void()> rang);
    // The program set the clipboard to this text. Already done when it is called.
    void on_copy(std::function<void(const std::string&)> copied);
    // Asked before a paste that would run several lines at once; paste() it if the answer is yes.
    // Without it such a paste goes through.
    void on_risky_paste(std::function<void(const std::string&)> ask);
    // Ctrl+click (Cmd on a Mac): gets the link a program put there, else the word up to a blank (a file
    // name, say). Without it, or when it answers false, a web address opens in the browser.
    void on_link(std::function<bool(const std::string&)> open);

    core::State<std::string> title;       // as the program set it
    core::State<ProgramStatus> status;    // what the program says it is doing (OSC 7501)

    [[nodiscard]] GridSize size() const;
    [[nodiscard]] std::string text() const;            // the scrollback and the screen
    [[nodiscard]] std::string selected_text() const;
    void clear();                                      // the scrollback and the screen
    void send(std::string_view bytes);                 // to the program, as if typed
    void paste(std::string_view text);                 // to the program, as a paste
    void set_app_keys(std::vector<input::KeyPress> keys);   // TerminalOptions::app_keys, from now on
    void focus();
    void open_find();                                  // the find bar, as Ctrl+Shift+F (Cmd+F on a Mac)

    void view(app::ViewBuilder& vb);
    void attach(app::AppContext& ctx);

private:
    struct Shown;
    struct Running;
    std::shared_ptr<Shown> shown_;   // shared with the turns feed() queues, which may outlive it
    std::unique_ptr<Running> running_;   // after shown_, which its threads feed
};

} // namespace prism::term
