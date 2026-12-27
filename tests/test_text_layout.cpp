// text::layout_block: a block's text and spans into lines of styled runs (doc/design/text-stack.md).
// A fake measurer makes widths exact: 10 per byte, 11 when bold; line height 1.5 x size.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/layout.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace prism;
using namespace prism::text;

namespace {
struct Fixed : ui::TextMeasurer {
    float width(std::string_view s, float size, render::FontStyle f) const override {
        return static_cast<float>(s.size()) * (f.bold ? 11.f : 10.f) * size / 14.f;
    }
    float line_height(float size, render::FontStyle) const override { return 1.5f * size; }
};
const Fixed fixed;
const ui::Theme theme{};

LayoutStyle prose(float width) { return {.measurer = &fixed, .theme = &theme, .size = 14.f, .width = width}; }

std::string line_text(const Block& b, const Line& l) { return b.text.substr(l.begin, l.end - l.begin); }
} // namespace

TEST_CASE("a short paragraph is one line and one run") {
    Block b{.text = "hello"};
    auto out = layout_block(b, {}, prose(500));
    REQUIRE(out.lines.size() == 1);
    REQUIRE(out.lines[0].runs.size() == 1);
    CHECK(out.lines[0].runs[0].width == doctest::Approx(50));
    CHECK(out.lines[0].height == doctest::Approx(21));
    CHECK(out.lines[0].runs[0].look.color == theme.text);
}

TEST_CASE("a paragraph wraps between words; the space hangs at the end of the line") {
    Block b{.text = "aaaa bbbb cccc"};
    auto out = layout_block(b, {}, prose(100));
    REQUIRE(out.lines.size() == 2);
    CHECK(line_text(b, out.lines[0]) == "aaaa bbbb ");
    CHECK(line_text(b, out.lines[1]) == "cccc");
    CHECK(out.lines[1].y == doctest::Approx(out.lines[0].height));
}

TEST_CASE("a word longer than the line breaks inside it") {
    Block b{.text = "abcdefghijklmnop"};
    auto out = layout_block(b, {}, prose(60));
    REQUIRE(out.lines.size() == 3);
    CHECK(line_text(b, out.lines[0]) == "abcdef");
}

TEST_CASE("without wrapping a long line stays one line") {
    Block b{.text = "aaaa bbbb cccc dddd"};
    auto style = prose(40);
    style.wrap = false;
    CHECK(layout_block(b, {}, style).lines.size() == 1);
}

TEST_CASE("an emoji that begins with a digit stays whole where the digit has a colour of its own") {
    const std::string keycap = "1\xEF\xB8\x8F\xE2\x83\xA3";
    Block b{.text = "a " + keycap + "\xC3\xA9 2", .spans = {{2, 3, Style::strong}, {9, 11, Style::strong}, {12, 13, Style::strong}}};
    auto out = layout_block(b, {}, prose(500));
    std::vector<std::string> pieces;
    for (const auto& run : out.lines[0].runs) pieces.push_back(b.text.substr(run.begin, run.end - run.begin));
    CHECK(pieces == std::vector<std::string>{"a ", keycap, "\xC3\xA9", " ", "2"});
    CHECK(out.lines[0].runs[2].look.font.bold);
}

TEST_CASE("a bold span is its own run, in a bold face, placed after the run before it") {
    Block b{.text = "say hello now", .spans = {{4, 9, Style::strong}}};
    auto out = layout_block(b, {}, prose(500));
    const auto& runs = out.lines[0].runs;
    REQUIRE(runs.size() == 3);
    CHECK(runs[1].look.font.bold);
    CHECK(runs[1].x == doctest::Approx(40));
    CHECK(runs[1].width == doctest::Approx(55));
    CHECK(runs[2].x == doctest::Approx(95));
    CHECK_FALSE(runs[2].look.font.bold);
}

TEST_CASE("a heading is bold and larger; a code block is mono on a background") {
    Block h{.text = "Title", .kind = BlockKind::heading, .level = 1};
    auto out = layout_block(h, {}, prose(500));
    CHECK(out.lines[0].runs[0].look.font.bold);
    CHECK(out.lines[0].runs[0].look.size > 14.f);
    CHECK(out.lines[0].height > 21.f);

    Block code{.text = "int x;", .kind = BlockKind::code};
    auto c = layout_block(code, {}, prose(500));
    CHECK(c.margin == 0.f);
    code.inside = 2;   // in two list items: all of it further, its background too
    const auto inner = layout_block(code, {}, prose(500));
    CHECK(inner.margin == doctest::Approx(3.f * 14.f));
    CHECK(inner.indent == doctest::Approx(c.indent + inner.margin));
    for (const BlockKind kind : {BlockKind::code, BlockKind::bullet, BlockKind::table_row}) {   // as deep as a hostile file goes
        const auto deep = layout_block(Block{.text = "a b", .kind = kind, .level = 40, .inside = 40}, {}, prose(300));
        CHECK(deep.indent <= 0.6f * 300.f);
    }
    Block item{.text = "item", .kind = BlockKind::bullet, .level = 0};
    const float tight = layout_block(item, {}, prose(500)).height;
    item.loose = true;
    CHECK(layout_block(item, {}, prose(500)).height > tight);
    CHECK(c.lines[0].runs[0].look.font.family == render::FontRole::Mono);
    CHECK(c.background.has_value());
}

TEST_CASE("computed spans (a highlighter's) color the text without being stored") {
    Block b{.text = "int x;"};
    const std::vector<Span> keyword{{0, 3, Style::keyword}};
    auto out = layout_block(b, keyword, prose(500));
    REQUIRE(out.lines[0].runs.size() == 2);
    CHECK(out.lines[0].runs[0].look.color == theme.syntax_keyword);
    CHECK(b.spans.empty());
}

TEST_CASE("an empty block is one empty line, as tall as text, so a caret can sit in it") {
    auto out = layout_block(Block{}, {}, prose(500));
    REQUIRE(out.lines.size() == 1);
    CHECK(out.lines[0].height == doctest::Approx(21));
    CHECK(out.height >= 21.f);
}

TEST_CASE("x of a byte, and the byte at an x, within a laid out line") {
    Block b{.text = "say hello", .spans = {{4, 9, Style::strong}}};
    auto out = layout_block(b, {}, prose(500));
    const auto& line = out.lines[0];
    CHECK(x_of(b, line, 2, prose(500)) == doctest::Approx(20));
    CHECK(x_of(b, line, 6, prose(500)) == doctest::Approx(62));   // 40 + 2 bold bytes
    CHECK(byte_at(b, line, 63, prose(500)) == 6);
    CHECK(byte_at(b, line, 1000, prose(500)) == 9);
}

TEST_CASE("a table row puts its cells in equal columns") {
    Block row{.text = "a\tbb\tccc", .kind = BlockKind::table_row};
    auto out = layout_block(row, {}, prose(300));
    REQUIRE(out.lines.size() == 3);   // one a cell
    CHECK(out.lines[0].runs[0].x == doctest::Approx(0));
    CHECK(out.lines[1].runs[0].x == doctest::Approx(100));
    CHECK(out.lines[2].runs[0].x == doctest::Approx(200));
    CHECK(out.columns.size() == 3);
    CHECK(out.height == doctest::Approx(21.f + 0.4f * 14.f));
    CHECK(x_of(row, out.lines[1], 3, prose(300)) == doctest::Approx(100 + 10));   // inside "bb"
    CHECK(byte_at(row, out.lines[2], 205, prose(300)) == 5);                      // start of "ccc"
}

TEST_CASE("an ansi_red span takes the theme's terminal[1]") {
    Block b{.text = "boom", .spans = {{0, 4, Style::ansi_red}}};
    auto out = layout_block(b, {}, prose(500));
    REQUIRE(out.lines[0].runs.size() == 1);
    CHECK(out.lines[0].runs[0].look.color == theme.terminal[1]);
}

TEST_CASE("dim draws in text_muted") {
    Block b{.text = "quiet", .spans = {{0, 5, Style::dim}}};
    auto out = layout_block(b, {}, prose(500));
    CHECK(out.lines[0].runs[0].look.color == theme.text_muted);
}

TEST_CASE("a quote reads like the text around it: the bar beside it tells it apart") {
    Block b{.text = "said", .kind = BlockKind::quote};
    auto out = layout_block(b, {}, prose(500));
    CHECK(out.quote_bar);
    CHECK_FALSE(out.lines[0].runs[0].look.font.italic);
    CHECK(out.lines[0].runs[0].look.color == theme.text);
}

TEST_CASE("underline underlines") {
    Block b{.text = "under", .spans = {{0, 5, Style::underline}}};
    auto out = layout_block(b, {}, prose(500));
    CHECK(out.lines[0].runs[0].look.underline);
}

TEST_CASE("a table's columns are as wide as their widest cell when they fit, and long cells wrap in theirs") {
    std::vector<Block> rows{{.text = "id\twhat", .kind = BlockKind::table_row, .level = 1},
                            {.text = "1\taaaa bbbb cccc dddd eeee", .kind = BlockKind::table_row},
                            {.text = "after"},
                            {.text = "x\ty", .kind = BlockKind::table_row}};
    size_tables(rows);
    REQUIRE(rows[0].columns);
    CHECK(*rows[0].columns == std::vector<Column>{{"id"}, {"aaaa bbbb cccc dddd eeee"}});
    CHECK(rows[1].columns == rows[0].columns);
    CHECK_FALSE(rows[2].columns);
    CHECK(*rows[3].columns == std::vector<Column>{{"x"}, {"y"}});   // another table

    const auto wide = layout_block(rows[1], {}, prose(1000));
    CHECK(wide.lines.size() == 2);   // one a cell
    CHECK(wide.columns[1] < 60.f);
    const auto narrow = layout_block(rows[1], {}, prose(150));
    REQUIRE(narrow.lines.size() == 4);
    CHECK(narrow.columns[1] >= 22.f + 14.f);             // the short column gives nothing up
    CHECK(narrow.lines[0].cell == 0);
    CHECK(line_text(rows[1], narrow.lines[1]) == "aaaa bbbb ");
    CHECK(line_text(rows[1], narrow.lines[3]) == "eeee");
    for (const auto& line : narrow.lines)
        for (const auto& run : line.runs) CHECK(run.x + run.width <= 160.f);
    CHECK(narrow.lines[1].y == narrow.lines[0].y);      // the cells start side by side
    CHECK(narrow.lines[3].y == doctest::Approx(narrow.lines[1].y + 42.f));
    CHECK(narrow.height > 63.f);
}

TEST_CASE("an empty cell keeps its place: a caret in it stands in its column") {
    const Block row{.text = "a\t\tc", .kind = BlockKind::table_row};
    const auto out = layout_block(row, {}, prose(300));
    REQUIRE(out.lines.size() == 3);
    CHECK(x_of(row, out.lines[1], 2, prose(300)) == doctest::Approx(100));
    CHECK(byte_at(row, out.lines[1], 150, prose(300)) == 2);
}

TEST_CASE("a table, a code block and a list are apart from what follows, and hold together") {
    std::vector<Block> blocks{{.text = "a\tb", .kind = BlockKind::table_row}, {.text = "c\td", .kind = BlockKind::table_row},
                              {.text = "one", .kind = BlockKind::bullet}, {.text = "code", .kind = BlockKind::code, .inside = 1},
                              {.text = "two", .kind = BlockKind::bullet}, {.text = "x", .kind = BlockKind::code},
                              {.text = "y", .kind = BlockKind::code}, {.text = "after"}, {.text = "end", .kind = BlockKind::quote}};
    space_groups(blocks);
    std::vector<bool> spaced;
    for (const Block& b : blocks) spaced.push_back(b.space_after);
    CHECK(spaced == std::vector<bool>{false, true, false, false, true, false, true, false, false});
    const auto out = layout_block(blocks[6], {}, prose(300));
    CHECK(out.after > 0.f);
    CHECK(out.height == doctest::Approx(21.f + out.after));
}

namespace {
std::shared_ptr<const render::Image> blank(int w, int h) {
    return *render::Image::from_rgba(w, h, std::vector<std::uint8_t>(static_cast<std::size_t>(w * h * 4)));
}
Block with_image(std::string before, std::string words, std::string after, ImageSize size = {}) {
    const std::size_t from = before.size(), to = from + words.size();
    return Block{.text = before + words + after, .spans = {{from, to, Style::image, "a.png", size}}};
}
} // namespace

TEST_CASE("a picture takes the place of its words, the line as tall as it") {
    const Pictures pictures{{"a.png", {blank(80, 40), 1.f}}};
    LayoutStyle st = prose(500);
    const Block b = with_image("ab ", "some words", " c");
    CHECK(layout_block(b, {}, st).lines[0].runs.size() == 3);
    CHECK_FALSE(layout_block(b, {}, st).lines[0].runs[1].image);
    st.pictures = &pictures;
    const auto out = layout_block(b, {}, st);
    REQUIRE(out.lines[0].runs.size() == 3);
    CHECK(out.lines[0].runs[1].image);
    CHECK(out.lines[0].runs[1].width == 80.f);
    CHECK(out.lines[0].runs[2].x == 110.f);
    CHECK(out.lines[0].height == 40.f);
    CHECK(x_of(b, out.lines[0], 3, st) == 30.f);
    CHECK(x_of(b, out.lines[0], 13, st) == 110.f);
}

TEST_CASE("a picture that says how far it goes below the letters' line stands on it, and its line has the room") {
    Pictures pictures{{"a.png", {.image = blank(80, 40), .scale = 2.f, .depth = 10.f}}};
    LayoutStyle st = prose(500);
    st.pictures = &pictures;
    const float text = layout_block(Block{.text = "ab"}, {}, st).lines[0].height;
    const auto line = [&](ImageSize asked = {}) { return layout_block(with_image("ab ", "x", " c", asked), {}, st).lines[0]; };
    const Line deep = line();   // 20 high, 10 of them below the letters' line, where the letters have a fifth of their height
    CHECK(deep.below == doctest::Approx(10.f - 0.21f * text));
    CHECK(deep.runs[1].image_below == deep.below);
    CHECK(deep.height == doctest::Approx(std::max(text, 20.f - deep.below) + deep.below));
    CHECK(line({.height = 10.f}).runs[1].image_below == doctest::Approx(5.f - 0.21f * text));   // half as large, half as deep
    pictures["a.png"].depth = 0.f;
    CHECK(line().below == 0.f);
    CHECK(line().runs[1].image_below == doctest::Approx(-0.21f * text));
    CHECK(line().height == doctest::Approx(std::max(text, 20.f + 0.21f * text)));
}

TEST_CASE("a picture's size: asked for, half of it at scale 2, the column at most") {
    Pictures pictures{{"a.png", {blank(400, 100), 1.f}}};
    LayoutStyle st = prose(200);
    st.pictures = &pictures;
    const auto size = [&](ImageSize asked) {
        const Run r = layout_block(with_image("", "x", "", asked), {}, st).lines[0].runs[0];
        return std::pair{r.width, r.image_height};
    };
    CHECK(size({}) == std::pair{200.f, 50.f});
    CHECK(size({.width = 40.f}) == std::pair{40.f, 10.f});
    CHECK(size({.height = 10.f}) == std::pair{40.f, 10.f});
    CHECK(size({.width = 30.f, .height = 30.f}) == std::pair{30.f, 30.f});
    CHECK(size({.share = 0.5f}) == std::pair{100.f, 25.f});
    pictures["a.png"].scale = 4.f;
    CHECK(size({}) == std::pair{100.f, 25.f});
}

TEST_CASE("pictures wrap whole, and a mark within the words does not cut one") {
    const Pictures pictures{{"a.png", {blank(80, 40), 1.f}}};
    LayoutStyle st = prose(100);
    st.pictures = &pictures;
    Block b = with_image("ab ", "some words", "");
    b.spans.push_back({5, 7, Style::strong});
    const auto out = layout_block(b, {}, st);
    REQUIRE(out.lines.size() == 2);
    CHECK(line_text(b, out.lines[1]) == "some words");
    CHECK(out.lines[1].runs.size() == 1);
}

TEST_CASE("a centred block's lines each stand in the middle") {
    Block b{.text = "aaaa bb", .align = Align::centre};
    const auto out = layout_block(b, {}, prose(60));
    REQUIRE(out.lines.size() == 2);
    CHECK(out.lines[0].runs[0].x == 10.f);
    CHECK(out.lines[1].runs[0].x == 20.f);
}

TEST_CASE("a page's first and second level headings stand on a line, and what follows keeps clear of it") {
    const auto heading = [](int level, int inside = 0) {
        return layout_block(Block{.text = "Title", .kind = BlockKind::heading, .level = level, .inside = inside}, {}, prose(500));
    };
    CHECK(heading(1).header_rule);
    CHECK(heading(2).header_rule);
    CHECK(heading(2).after > 0.f);
    CHECK_FALSE(heading(3).header_rule);
    CHECK(heading(3).after == 0.f);
    CHECK_FALSE(heading(1, 1).header_rule);   // in a list
}

TEST_CASE("a cell's text stands at its column's side, and a right-aligned line at the end") {
    std::vector<Block> rows{Block{.text = "aaaa\tbbbb\tcccc", .kind = BlockKind::table_row, .level = 1, .info = "lcr"},
                            Block{.text = "a\tb\tc", .kind = BlockKind::table_row, .info = "lcr"}};
    size_tables(rows);
    const auto out = layout_block(rows[1], {}, prose(1000));
    REQUIRE(out.lines.size() == 3);
    const auto room = [&](std::size_t c) { return out.columns[c + 1] - out.columns[c] - 14.f; };
    CHECK(out.lines[0].x == 0.f);
    CHECK(out.lines[1].x == doctest::Approx(out.columns[1] + (room(1) - 10.f) / 2.f));
    CHECK(out.lines[2].x > out.columns[2] + 20.f);
    CHECK(layout_block(Block{.text = "aaaa", .align = Align::right}, {}, prose(100)).lines[0].x == 60.f);
}

TEST_CASE("a column is as wide as its cells' pictures side by side, once they are there") {
    const Pictures pictures{{"a.png", Picture{blank(200, 40)}}};
    std::vector<Block> rows{with_image("", "p", ""), Block{.text = "x\ty", .kind = BlockKind::table_row}};
    rows[0].kind = BlockKind::table_row;
    rows[0].text += "\ty";
    size_tables(rows);
    LayoutStyle st = prose(1000);
    CHECK(layout_block(rows[1], {}, st).columns[1] < 100.f);
    st.pictures = &pictures;
    CHECK(layout_block(rows[1], {}, st).columns[1] >= 200.f);
    CHECK(layout_block(rows[0], {}, st).lines[0].runs[0].width == doctest::Approx(200.f));
}

TEST_CASE("an image with a twin for dark themes shows the theme's, the other one until it is there") {
    const DarkImages twins{{"a.png", "night.png"}};
    Pictures pictures{{"a.png", {blank(80, 40), 1.f}}};
    const Block b = with_image("", "x", "");
    const ui::Theme light = ui::light_theme();
    LayoutStyle st = prose(500);
    st.pictures = &pictures;
    st.dark_images = &twins;
    const auto width = [&] { return layout_block(b, {}, st).lines[0].runs[0].width; };
    CHECK(width() == 80.f);
    pictures["night.png"] = {blank(30, 40), 1.f};
    CHECK(width() == 30.f);
    st.theme = &light;
    CHECK(width() == 80.f);
}

TEST_CASE("text on a terminal's background colour can be read, whatever its own colour") {
    for (const ui::Theme& th : {ui::dark_theme(), ui::light_theme()})
        for (int k = 0; k < 16; ++k) {
            const auto on = static_cast<Style>(static_cast<int>(Style::on_ansi_black) + k);
            LayoutStyle st = prose(500);
            st.theme = &th;
            const Look look = layout_block(Block{.text = "x", .spans = {{0, 1, on}}}, {}, st).lines[0].runs[0].look;
            REQUIRE(look.background);
            const auto light = [](render::Color c) { return (299 * c.r + 587 * c.g + 114 * c.b) / 1000; };
            CHECK(std::abs(light(look.color) - light(*look.background)) >= 90);
        }
}

namespace {
// How many letters of the text were measured: the work a layout costs. Not those of a sample, of one letter.
struct Counting : Fixed {
    mutable std::size_t letters = 0;
    float width(std::string_view s, float size, render::FontStyle f) const override {
        if (s.find_first_not_of(s.front()) != s.npos) letters += s.size();
        return Fixed::width(s, size, f);
    }
};

std::string words(std::size_t bytes) {
    std::string s;
    while (s.size() < bytes) s += "some words=\"here\" ";
    return s;
}
} // namespace

TEST_CASE("a line of a million letters is cut where the text is, and hardly measured") {
    const Counting counting;
    const Block b{.text = words(1'000'000)};
    std::vector<Span> spans;
    for (std::size_t at = 0; at + 4 < b.text.size(); at += 18) spans.push_back({at, at + 4, Style::keyword});
    for (const bool wrap : {false, true}) {
        CAPTURE(wrap);
        counting.letters = 0;
        LayoutStyle st{.measurer = &counting, .theme = &theme, .size = 14.f, .width = 600.f, .family = render::FontRole::Mono, .wrap = wrap};
        const auto out = layout_block(b, spans, st);
        const Line& last = out.lines.back();
        CHECK(last.end == b.text.size());
        CHECK(byte_at(b, last, x_of(b, last, last.end - 7, st), st) == last.end - 7);
        std::size_t longest = 0;
        for (const Line& l : out.lines)
            for (const Run& r : l.runs) longest = std::max(longest, r.end - r.begin);
        CHECK(longest <= 256);
        if (!wrap) CHECK(last.runs.back().x + last.runs.back().width == doctest::Approx(10.f * static_cast<float>(b.text.size())).epsilon(0.001));
        CHECK(counting.letters < 1000);
    }
}

TEST_CASE("one word of a million letters wraps too") {
    const Block b{.text = std::string(1'000'000, 'x')};
    const auto out = layout_block(b, {}, {.measurer = &fixed, .theme = &theme, .size = 14.f, .width = 600.f, .family = render::FontRole::Mono});
    CHECK(out.lines.size() == (b.text.size() + 59) / 60);
}

TEST_CASE("spans over one another look as given: the last one over the others") {
    const Block b{.text = "abcdef", .spans = {{0, 6, Style::keyword}, {2, 4, Style::string}}};
    const std::vector<Span> computed{{3, 5, Style::number}, {1, 2, Style::strong}};
    const auto out = layout_block(b, computed, prose(500));
    std::string looks;
    for (const Run& r : out.lines[0].runs)
        for (std::size_t k = r.begin; k < r.end; ++k)
            looks += r.look.font.bold ? 'b' : r.look.color == theme.syntax_number ? 'n' : r.look.color == theme.syntax_string ? 's' : 'k';
    CHECK(looks == "kbsnnk");
}
