#pragma once
// What a terminal shows, worked out from the bytes a program prints; and the bytes its keys are.
// No window, no process, no thread: terminal/terminal.hpp puts those around it.
#include <prism/input/input_event.hpp>
#include <prism/render/draw_list.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prism::term {

struct GridSize {
    std::uint16_t columns = 80, rows = 24;
    bool operator==(const GridSize&) const = default;
};

struct Colors {
    render::Color text = render::Color::rgba(220, 220, 220);
    render::Color background = render::Color::rgba(20, 20, 20);
    std::array<render::Color, 16> palette{};   // the 16 ANSI colours
    bool operator==(const Colors&) const = default;
};

struct Look {
    render::Color text;
    std::optional<render::Color> background{};   // none: the terminal's own
    bool bold = false, italic = false, underline = false, strike = false;
    bool operator==(const Look&) const = default;
};

// Cells side by side that look the same. A character two columns wide, or made of several code
// points, is a run of its own, so that it is drawn from its own column.
struct Run {
    std::uint16_t column = 0;
    std::uint16_t columns = 0;
    std::string text;
    Look look;
    bool operator==(const Run&) const = default;
};

enum class CursorShape : std::uint8_t { bar, block, underline, hollow };

struct Cursor {
    std::uint16_t column = 0, row = 0;
    CursorShape shape = CursorShape::block;
    bool blinking = false;
    bool operator==(const Cursor&) const = default;
};

// What a program says it is doing (OSC 7501): coding agents do.
struct ProgramStatus {
    enum class State : std::uint8_t { idle, working, done, blocked, error, none };
    State state = State::none;
    std::string title, message;
    bool operator==(const ProgramStatus&) const = default;
};

// What a program's output does besides changing the screen. Called from within write().
struct EmulatorEvents {
    std::function<void(std::string_view)> reply;      // the terminal's answer to a program's question
    std::function<void(const std::string&)> title;
    std::function<void()> bell;
    std::function<void(const ProgramStatus&)> status;
    std::function<void(const std::string&)> copy;     // the program sets the clipboard (OSC 52)
};

class Emulator {
public:
    explicit Emulator(GridSize size = {}, std::size_t scrollback_lines = 10'000, EmulatorEvents events = {});
    ~Emulator();
    Emulator(const Emulator&) = delete;
    Emulator& operator=(const Emulator&) = delete;

    void write(std::string_view bytes);
    void resize(GridSize size, float cell_width = 0.f, float cell_height = 0.f);
    void set_colors(const Colors& colors);
    [[nodiscard]] GridSize size() const { return size_; }

    // Brings rows() and cursor() up to date; the rows it read again, so a view redraws only those.
    std::span<const std::uint16_t> update();
    [[nodiscard]] const std::vector<std::vector<Run>>& rows() const { return rows_; }
    [[nodiscard]] const std::optional<Cursor>& cursor() const { return cursor_; }   // none: hidden, or scrolled away

    // The scrollback and the screen as text, without the blank lines at the end.
    [[nodiscard]] std::string text() const;

    // Rows from the top of the scrollback to the top of the view.
    struct Scroll {
        std::uint64_t total = 0, offset = 0, shown = 0;
        [[nodiscard]] bool at_end() const { return offset + shown >= total; }
    };
    [[nodiscard]] Scroll scroll() const;
    void scroll_by(std::int64_t rows);
    void scroll_to_end();

    // The bytes to send for a key that is not plain text (arrows, Ctrl+C, Alt+b), as the program
    // asked for them; empty for a key a terminal does not send, and for text, which arrives as such.
    [[nodiscard]] std::string key_bytes(const input::KeyPress& key) const;
    // The bytes for pasted text: marked as a paste when the program asks for it.
    [[nodiscard]] std::string paste_bytes(std::string_view text) const;
    // Pasting `text` now could run commands at once: several lines, to a program that does not
    // tell a paste from typing.
    [[nodiscard]] bool paste_runs_lines(std::string_view text) const;

    // The pointer, in pixels from the grid's top left corner; the cells' size is resize()'s.
    struct Pointer { float x = 0.f, y = 0.f; };

    // Selecting: a press, then drags, then the release. Presses close in time select words, then
    // lines. The selection stays on its text as the terminal scrolls.
    void select_press(Pointer at, std::chrono::steady_clock::time_point when);
    void select_drag(Pointer at);
    void select_release(Pointer at);
    void clear_selection();
    [[nodiscard]] std::string selected_text() const;   // lines the terminal wrapped are joined
    struct Columns {
        std::uint16_t first = 0, last = 0;   // both selected
        bool operator==(const Columns&) const = default;
    };
    // The selected columns of each row, as of the last update().
    [[nodiscard]] const std::vector<std::optional<Columns>>& selected() const { return selected_; }

    // Finds `query` in the scrollback and the screen, letters in either case, and shows its newest
    // match; "" ends it. The matches follow what is printed meanwhile, as of the last update().
    void find(std::string_view query);
    void find_older();   // the match above the current one, shown; round to the newest from the oldest
    void find_newer();
    struct Found {
        std::size_t count = 0;
        std::optional<std::size_t> current{};   // 0: the newest
    };
    [[nodiscard]] Found found() const;
    struct FoundCells {
        std::uint16_t row = 0;
        Columns columns;
        bool current = false;
        bool operator==(const FoundCells&) const = default;
    };
    [[nodiscard]] const std::vector<FoundCells>& found_cells() const { return found_cells_; }   // those in view

    // The program asked for the mouse: clicks and the wheel are its own (mouse_bytes).
    [[nodiscard]] bool wants_mouse() const;
    enum class MouseAction : std::uint8_t { press, release, move };
    enum class MouseButton : std::uint8_t { none, left, middle, right, wheel_up, wheel_down };
    [[nodiscard]] std::string mouse_bytes(MouseAction action, MouseButton button, Pointer at, std::uint16_t mods);

    // A full-screen program (vim, less) shows: it has no scrollback, and the wheel moves its cursor.
    [[nodiscard]] bool full_screen() const;

    // The link a program put on the text at `at` (OSC 8), or nothing.
    [[nodiscard]] std::string link_at(Pointer at) const;
    // The characters around `at` up to a blank, on its row; nothing on a blank. As of the last update().
    [[nodiscard]] std::string word_at(Pointer at) const;

private:
    struct Engine;
    void read_row(std::uint16_t y);
    void read_cursor();
    void keep_size();
    void read_selection();
    void read_found();

    std::unique_ptr<Engine> engine_;
    GridSize size_;
    std::vector<std::vector<Run>> rows_;
    std::vector<std::uint16_t> changed_;
    std::optional<Cursor> cursor_;
    std::vector<std::optional<Columns>> selected_;
    std::vector<FoundCells> found_cells_;
};

} // namespace prism::term
