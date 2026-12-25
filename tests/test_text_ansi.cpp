// AnsiDecoder (text/ansi.hpp): terminal output as plain text plus styled spans.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/ansi.hpp>

using namespace prism::text;

static_assert(terminal_index(Style::ansi_bright_white) == 15);
static_assert(terminal_index(Style::ansi_black) == 0);

namespace {
AnsiLine decode(std::string_view raw) { return AnsiDecoder{}.line(raw); }
Span span(std::size_t b, std::size_t e, Style s, std::string target = {}) { return {b, e, s, std::move(target)}; }
}

TEST_CASE("a colour ends at reset") {
    CHECK(decode("\x1b[31mred\x1b[0m plain") == AnsiLine{"red plain", {span(0, 3, Style::ansi_red)}});
}

TEST_CASE("bold and a bright colour are two spans over the same bytes") {
    CHECK(decode("\x1b[1;91merror:\x1b[0m x") ==
          AnsiLine{"error: x", {span(0, 6, Style::strong), span(0, 6, Style::ansi_bright_red)}});
}

TEST_CASE("the state carries from one line to the next") {
    AnsiDecoder d;
    d.line("\x1b[32mA");
    CHECK(d.line("B\x1b[0mC") == AnsiLine{"BC", {span(0, 1, Style::ansi_green)}});
}

TEST_CASE("39 ends the colour only, 22 ends bold and dim") {
    CHECK(decode("\x1b[1;31ma\x1b[39mb") == AnsiLine{"ab", {span(0, 2, Style::strong), span(0, 1, Style::ansi_red)}});
    CHECK(decode("\x1b[1;2ma\x1b[22mb") == AnsiLine{"ab", {span(0, 1, Style::strong), span(0, 1, Style::dim)}});
}

TEST_CASE("italic and underline") {
    CHECK(decode("\x1b[3ma\x1b[23mb\x1b[4mc") ==
          AnsiLine{"abc", {span(0, 1, Style::emphasis), span(2, 3, Style::underline)}});
}

TEST_CASE("256 and true colours map to the 16 terminal colours") {
    CHECK(decode("\x1b[38;5;196mx").spans == std::vector{span(0, 1, Style::ansi_bright_red)});
    CHECK(decode("\x1b[38;5;2mx").spans == std::vector{span(0, 1, Style::ansi_green)});
    CHECK(decode("\x1b[38;5;9mx").spans == std::vector{span(0, 1, Style::ansi_bright_red)});
    CHECK(decode("\x1b[38;5;232mx").spans == std::vector{span(0, 1, Style::ansi_black)});
    CHECK(decode("\x1b[38;2;0;0;255mx").spans == std::vector{span(0, 1, Style::ansi_bright_blue)});
}

TEST_CASE("background colours: named, bright, of 256 and of 24 bits") {
    CHECK(decode("\x1b[41ma\x1b[102mb\x1b[48;5;20mc\x1b[48;2;1;2;3md\x1b[49me").spans
          == std::vector{span(3, 4, Style::on_ansi_black), span(0, 1, Style::on_ansi_red), span(2, 3, Style::on_ansi_blue),
                         span(1, 2, Style::on_ansi_bright_green)});
    CHECK(decode("\x1b[30;43mw\x1b[0m.").spans == std::vector{span(0, 1, Style::ansi_black), span(0, 1, Style::on_ansi_yellow)});
}

TEST_CASE("inverse swaps the text's colour and the background's") {
    CHECK(decode("\x1b[31;7ma\x1b[27mb").spans
          == std::vector{span(0, 1, Style::ansi_black), span(1, 2, Style::ansi_red), span(0, 1, Style::on_ansi_red)});
    CHECK(decode("\x1b[7ma").spans == std::vector{span(0, 1, Style::ansi_black), span(0, 1, Style::on_ansi_white)});
}

TEST_CASE("an OSC 8 link, ended by ST or by BEL") {
    const AnsiLine want{"a.c", {span(0, 3, Style::link, "file:///a.c")}};
    CHECK(decode("\x1b]8;;file:///a.c\x1b\\a.c\x1b]8;;\x1b\\") == want);
    CHECK(decode("\x1b]8;;file:///a.c\x07" "a.c\x1b]8;;\x07") == want);
}

TEST_CASE("other escapes are dropped, the text stays") {
    CHECK(decode("a\x1b[2Kb\x1b[1Ac").text == "abc");
    CHECK(decode("a\x1b").text == "a");
    CHECK(decode("a\x1b[31").text == "a");
    CHECK(decode("a\x1b]8;;u").text == "a");
}

TEST_CASE("a carriage return keeps the last segment, styles survive it") {
    CHECK(decode("10%\r50%\r100%").text == "100%");
    CHECK(decode("\x1b[31ma\rb") == AnsiLine{"b", {span(0, 1, Style::ansi_red)}});
}

TEST_CASE("a real gcc diagnostic line") {
    // gcc 16.2.1 -fdiagnostics-color=always on 'int main(){ int x = 1 }': bold red, plus ESC[K
    const auto l = decode("\x1b[01m\x1b[Ka.c:1:23:\x1b[m\x1b[K \x1b[01;31m\x1b[Kerror: \x1b[m\x1b[Kexpected "
                          "\xe2\x80\x98\x1b[01m\x1b[K,\x1b[m\x1b[K\xe2\x80\x99 or");
    CHECK(l.text == "a.c:1:23: error: expected \xe2\x80\x98,\xe2\x80\x99 or");
    CHECK(l.spans[0] == span(0, 9, Style::strong));
    CHECK(l.text.substr(10, 5) == "error");
    CHECK(l.spans[1] == span(10, 17, Style::strong));
    CHECK(l.spans.back() == span(10, 17, Style::ansi_red));
}

TEST_CASE("hostile numbers give no colour and no crash") {
    CHECK(decode("\x1b[38;5;99999999999mx") == AnsiLine{"x", {}});
    CHECK(decode("\x1b[38;5;2147483647mx") == AnsiLine{"x", {}});
    CHECK(decode("\x1b[38;2;999999;0;0mx") == AnsiLine{"x", {}});
    CHECK(decode("\x1b[38;2;2000000000;0;0mx") == AnsiLine{"x", {}});
}

TEST_CASE("a trailing carriage return keeps the text") {
    CHECK(decode("abc\r").text == "abc");
    CHECK(decode("abc\r\x1b[31m").text == "abc");
    CHECK(decode("10%\r50%").text == "50%");
}

TEST_CASE("an ESC aborts the sequence it interrupts") {
    CHECK(decode("\x1b[31\x1b[1mX") == AnsiLine{"X", {span(0, 1, Style::strong)}});
    CHECK(decode("\x1b]8;;u\x1b[1mX") == AnsiLine{"X", {span(0, 1, Style::strong)}});
}

TEST_CASE("two-byte escapes consume their final byte") {
    CHECK(decode("a\x1b(Bb").text == "ab");
    CHECK(decode("a\x1b)0b").text == "ab");
}

TEST_CASE("an ESC before a multi-byte character drops the whole character") {
    CHECK(decode("\x1b\xc3\xa9x").text == "x");
    CHECK(decode("\x1b\xef\xbf\xbdx").text == "x");
    CHECK(decode("\x1b(\xc3\xa9x").text == "x");
    CHECK(decode("\x1b]8;;u\x1b\xc3\xa9x").text == "x");
    CHECK(decode("\x1b[31\x1b\xf0\x9f\x98\x80x").text == "x");
    CHECK(decode("\x1b\xc3").text.empty());
}

TEST_CASE("an ESC inside an escape starts a new one") {
    CHECK(decode("\x1b\x1b[1mX") == AnsiLine{"X", {span(0, 1, Style::strong)}});
    CHECK(decode("\x1b]8;;u\x1b\x1b[1mX") == AnsiLine{"X", {span(0, 1, Style::strong)}});
}

TEST_CASE("an oversized OSC body is ignored") {
    const AnsiLine l = decode("\x1b]8;;" + std::string(10000, 'u') + "\x1b\\a");
    CHECK(l.text == "a");
    CHECK(l.spans.empty());
}

TEST_CASE("colon sub-parameters leave no stray styles") {
    CHECK(decode("\x1b[4:3mx") == AnsiLine{"x", {}});
    CHECK(decode("\x1b[38:2::1:2:3mx") == AnsiLine{"x", {}});
    CHECK(decode("\x1b[38:2::1:2:3;1mx") == AnsiLine{"x", {span(0, 1, Style::strong)}});
}
