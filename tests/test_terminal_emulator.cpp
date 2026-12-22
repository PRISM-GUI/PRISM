#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/terminal/emulator.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace prism::term;
using prism::input::KeyPress;
using prism::render::Color;
namespace keys = prism::input::keys;
namespace mods = prism::input::mods;

namespace {
Colors test_colors() {
    Colors c;
    for (std::size_t i = 0; i < 16; ++i) c.palette[i] = Color::rgba(static_cast<std::uint8_t>(i * 10), 1, 2);
    return c;
}

std::string line(const Emulator& t, std::size_t y) {
    std::string out;
    for (const auto& run : t.rows()[y]) out += run.text;
    return out;
}
}

TEST_CASE("finds text in the scrollback, the newest first, and shows it") {
    Emulator t{{10, 3}, 100};
    for (int i = 0; i < 20; ++i) t.write("line " + std::to_string(i) + "\r\n");
    t.write("Line end");
    t.update();
    t.find("LINE");
    t.update();
    CHECK(t.found().count == 21);
    CHECK(t.found().current == 0u);
    REQUIRE(t.found_cells().size() == 3);   // the rows in view
    CHECK(std::ranges::count_if(t.found_cells(), &Emulator::FoundCells::current) == 1);
    t.find("line 4");
    t.update();
    CHECK(t.found().count == 1);
    REQUIRE(t.found_cells().size() == 1);   // scrolled there
    const auto at = t.found_cells()[0];
    CHECK(line(t, at.row) == "line 4");
    CHECK(at.columns == Emulator::Columns{0, 5});
    CHECK(at.current);
    t.find("nowhere");
    t.update();
    CHECK(t.found().count == 0);
    CHECK_FALSE(t.found().current);
    t.find("line");
    t.find_older();
    CHECK(t.found().current == 1u);
    t.find_newer();
    t.find_newer();
    CHECK(t.found().current == 20u);   // round to the oldest
    t.find("");
    t.update();
    CHECK(t.found().count == 0);
    CHECK(t.found_cells().empty());
}

TEST_CASE("a match over two rows, and one printed while finding") {
    Emulator t{{10, 4}, 100};
    t.write("12345678needle");
    t.find("needle");
    t.update();
    CHECK(t.found_cells() == std::vector<Emulator::FoundCells>{{0, {8, 9}, true}, {1, {0, 3}, true}});
    t.write("\r\nneedle");
    t.update();
    CHECK(t.found().count == 2);
    CHECK(t.found_cells().size() == 3);
}

TEST_CASE("printed lines are rows of runs") {
    Emulator t{{20, 4}};
    t.write("hello\r\nworld");
    t.update();
    CHECK(line(t, 0) == "hello");
    CHECK(line(t, 1) == "world");
    CHECK(t.rows()[2].empty());
    REQUIRE(t.cursor());
    CHECK(t.cursor()->row == 1);
    CHECK(t.cursor()->column == 5);
    CHECK(t.text() == "hello\nworld");
}

TEST_CASE("a program cannot change the size: the window does") {
    Emulator t{{80, 2}};
    t.write("\x1b[?40h\x1b[?3h" + std::string(120, 'x'));   // the 132 columns of a VT100
    t.update();
    CHECK(line(t, 0) == std::string(80, 'x'));
    CHECK(line(t, 1) == std::string(40, 'x'));
    CHECK(t.word_at({5.f, 0.f}) == std::string(80, 'x'));
}

TEST_CASE("a word is read from the rows last updated, whatever the size became since") {
    Emulator t{{80, 2}};
    t.write(std::string(60, 'x'));
    t.update();
    t.resize({10, 2}, 1.f, 1.f);
    CHECK(t.word_at({5.f, 0.f}) == std::string(60, 'x'));
}

TEST_CASE("only the rows that changed are read again") {
    Emulator t{{20, 4}};
    t.write("a\r\nb\r\nc");
    t.update();
    CHECK(t.update().empty());
    t.write("!");
    const auto changed = t.update();
    CHECK(std::vector<std::uint16_t>(changed.begin(), changed.end()) == std::vector<std::uint16_t>{2});
    CHECK(line(t, 2) == "c!");
}

TEST_CASE("colours and looks split a row into runs; the theme gives the sixteen colours") {
    Emulator t{{40, 2}};
    t.set_colors(test_colors());
    t.write("a\x1b[1;31mred\x1b[0m \x1b[7minv\x1b[0m\x1b[48;2;9;8;7mbg\x1b[4mu");
    t.update();
    const auto& row = t.rows()[0];
    REQUIRE(row.size() == 6);
    CHECK(row[1].text == "red");
    CHECK(row[1].column == 1);
    CHECK(row[1].look.bold);
    CHECK(row[1].look.text == test_colors().palette[1]);
    CHECK(row[3].text == "inv");
    CHECK(row[3].look.text == test_colors().background);
    CHECK(row[3].look.background == test_colors().text);
    CHECK(row[4].look.background == Color::rgba(9, 8, 7));
    CHECK(row[5].look.underline);
}

TEST_CASE("a wide character is a run of its own, two columns wide") {
    Emulator t{{20, 2}};
    t.write("a\u4e16b");
    t.update();
    const auto& row = t.rows()[0];
    REQUIRE(row.size() == 3);
    CHECK(row[1].text == "\u4e16");
    CHECK(row[1].columns == 2);
    CHECK(row[2].column == 3);
}

TEST_CASE("a narrower terminal wraps its lines, and a wider one joins them again") {
    Emulator t{{10, 4}};
    t.write("abcdefgh");
    t.resize({4, 4});
    t.update();
    CHECK(line(t, 0) == "abcd");
    CHECK(line(t, 1) == "efgh");
    t.resize({10, 4});
    t.update();
    CHECK(line(t, 0) == "abcdefgh");
}

TEST_CASE("lines scrolled away stay in the scrollback") {
    Emulator t{{10, 3}};
    for (int i = 0; i < 50; ++i) t.write(std::to_string(i) + "\r\n");
    CHECK(t.scroll().at_end());
    t.scroll_by(-10);
    t.update();
    CHECK_FALSE(t.scroll().at_end());
    CHECK(line(t, 0) == "38");
    CHECK_FALSE(t.cursor());
    t.scroll_to_end();
    t.update();
    CHECK(line(t, 0) == "48");
    CHECK(t.text().starts_with("0\n1\n"));
}

TEST_CASE("keys are sent as the program asked for them") {
    Emulator t;
    CHECK(t.key_bytes({keys::c, mods::ctrl}) == "\x03");
    CHECK(t.key_bytes({keys::up, 0}) == "\x1b[A");
    CHECK(t.key_bytes({keys::enter, 0}) == "\r");
    CHECK(t.key_bytes({keys::tab, mods::shift}) == "\x1b[Z");
    CHECK(t.key_bytes({keys::backspace, 0}) == "\x7f");
    CHECK(t.key_bytes({keys::b, mods::alt}) == "\x1b" "b");
    CHECK(t.key_bytes({keys::f5, 0}) == "\x1b[15~");
    CHECK(t.key_bytes({keys::a, 0}).empty());   // arrives as text
    t.write("\x1b[?1h");                        // application cursor keys: vim, less
    CHECK(t.key_bytes({keys::up, 0}) == "\x1bOA");
}

TEST_CASE("a paste is marked for a program that asks, and may run lines for one that does not") {
    Emulator t;
    CHECK(t.paste_runs_lines("ls\nrm x\n"));
    CHECK_FALSE(t.paste_runs_lines("ls"));
    t.write("\x1b[?2004h");
    CHECK_FALSE(t.paste_runs_lines("ls\nrm x\n"));
    CHECK(t.paste_bytes("ls") == "\x1b[200~ls\x1b[201~");
    // A paste cannot end itself early and type the rest.
    CHECK(t.paste_bytes("a\x1b[201~b").find("\x1b[201~") == t.paste_bytes("a\x1b[201~b").size() - 6);
}

TEST_CASE("a program's questions are answered, and it tells its title, its status and what to copy") {
    std::string replied, title, copied;
    int bells = 0;
    std::vector<ProgramStatus> statuses;
    Emulator t{{80, 24}, 100, {.reply = [&](std::string_view b) { replied += b; },
                               .title = [&](const std::string& s) { title = s; },
                               .bell = [&] { ++bells; },
                               .status = [&](const ProgramStatus& s) { statuses.push_back(s); },
                               .copy = [&](const std::string& s) { copied = s; }}};
    t.write("\x1b[6n\x1b]0;my title\x07\x07\x1b]52;c;aGVsbG8=\x07");
    CHECK(replied == "\x1b[1;1R");
    CHECK(title == "my title");
    CHECK(bells == 1);
    CHECK(copied == "hello");
    t.write("\x1b]7501;state=blocked:msg=b2s=\x07");
    REQUIRE(statuses.size() == 1);
    CHECK(statuses[0].state == ProgramStatus::State::blocked);
    CHECK(statuses[0].message == "ok");
}

TEST_CASE("a program cannot read the clipboard, nor have its title typed back") {
    std::string replied;
    EmulatorEvents events;
    events.reply = [&](std::string_view b) { replied += b; };
    Emulator t{{80, 24}, 100, std::move(events)};
    t.write("\x1b]52;c;?\x07\x1b]0;rm -rf x\x07\x1b[21t");
    CHECK(replied.empty());
}

TEST_CASE("dragging selects; two clicks select a word, three a line; the text comes out as printed") {
    Emulator t{{10, 3}};
    t.resize({10, 3}, 10.f, 20.f);
    t.write("one two\r\nabcdefghijKLM");   // the second line wraps
    const auto now = std::chrono::steady_clock::now();
    t.select_press({42.f, 5.f}, now);
    t.select_drag({68.f, 5.f});
    t.select_release({68.f, 5.f});
    t.update();
    CHECK(t.selected_text() == "two");
    CHECK(t.selected()[0] == Emulator::Columns{4, 6});
    CHECK_FALSE(t.selected()[1]);

    t.select_press({5.f, 5.f}, now + std::chrono::seconds(5));
    t.select_release({5.f, 5.f});
    CHECK(t.selected_text().empty());
    t.select_press({5.f, 5.f}, now + std::chrono::milliseconds(5100));
    CHECK(t.selected_text() == "one");
    t.select_release({5.f, 5.f});

    t.select_press({1.f, 25.f}, now + std::chrono::seconds(20));
    t.select_drag({28.f, 45.f});
    CHECK(t.selected_text() == "abcdefghijKLM");
    t.clear_selection();
    CHECK(t.selected_text().empty());
}

TEST_CASE("a program that asks for the mouse gets it") {
    Emulator t{{20, 5}};
    t.resize({20, 5}, 10.f, 20.f);
    using enum Emulator::MouseAction;
    CHECK_FALSE(t.wants_mouse());
    t.write("\x1b[?1000h\x1b[?1006h");
    CHECK(t.wants_mouse());
    CHECK(t.mouse_bytes(press, Emulator::MouseButton::left, {25.f, 45.f}, 0) == "\x1b[<0;3;3M");
    CHECK(t.mouse_bytes(release, Emulator::MouseButton::left, {25.f, 45.f}, 0) == "\x1b[<0;3;3m");
    CHECK(t.mouse_bytes(press, Emulator::MouseButton::wheel_up, {25.f, 45.f}, 0) == "\x1b[<64;3;3M");
}

TEST_CASE("a full-screen program and a link are told apart") {
    Emulator t{{20, 5}};
    t.resize({20, 5}, 10.f, 20.f);
    t.write("a \x1b]8;;https://example.org\x1b\\link\x1b]8;;\x1b\\");
    CHECK(t.link_at({35.f, 5.f}) == "https://example.org");
    CHECK(t.link_at({5.f, 5.f}).empty());
    CHECK_FALSE(t.full_screen());
    t.write("\x1b[?1049h");
    CHECK(t.full_screen());
}
