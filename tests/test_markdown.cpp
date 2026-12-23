// text::markdown: GitHub-flavoured Markdown into a text::Document, parsed by cmark-gfm.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/markdown.hpp>

#include <string>

using namespace prism::text;

namespace {
const Span* span_of(const Block& b, Style s) {
    for (const auto& sp : b.spans)
        if (sp.style == s) return &sp;
    return nullptr;
}
std::string spanned(const Block& b, Style s) {
    const Span* sp = span_of(b, s);
    return sp ? b.text.substr(sp->begin, sp->end - sp->begin) : std::string{};
}
} // namespace

TEST_CASE("headings keep their level; paragraphs their text") {
    auto doc = markdown("# Title\n\nSome text.\n\n### Small");
    REQUIRE(doc.size() == 3);
    CHECK(doc[0].kind == BlockKind::heading);
    CHECK(doc[0].level == 1);
    CHECK(doc[0].text == "Title");
    CHECK(doc[1].kind == BlockKind::paragraph);
    CHECK(doc[1].text == "Some text.");
    CHECK(doc[2].level == 3);
}

TEST_CASE("inline styles become spans over the right words") {
    auto doc = markdown("An *em*, a **strong**, some `code`, a [link](https://x.org) and ~~gone~~.");
    const Block& b = doc[0];
    CHECK(b.text == "An em, a strong, some code, a link and gone.");
    CHECK(spanned(b, Style::emphasis) == "em");
    CHECK(spanned(b, Style::strong) == "strong");
    CHECK(spanned(b, Style::code) == "code");
    CHECK(spanned(b, Style::link) == "link");
    CHECK(span_of(b, Style::link)->target == "https://x.org");
    CHECK(spanned(b, Style::strike) == "gone");
}

TEST_CASE("a soft line break inside a paragraph is a space") {
    auto doc = markdown("one\ntwo");
    REQUIRE(doc.size() == 1);
    CHECK(doc[0].text == "one two");
}

TEST_CASE("lists: bullets, numbers, nesting, and task boxes") {
    auto doc = markdown("- a\n- b\n  - inner\n\n1. one\n2. two\n\n- [x] done\n- [ ] todo");
    REQUIRE(doc.size() == 7);
    CHECK(doc[0].kind == BlockKind::bullet);
    CHECK(doc[0].text == "a");
    CHECK(doc[0].info == "\xE2\x80\xA2");
    CHECK(doc[2].text == "inner");
    CHECK(doc[2].level == 1);
    CHECK(doc[3].kind == BlockKind::ordered);
    CHECK(doc[3].info == "1.");
    CHECK(doc[4].info == "2.");
    CHECK(doc[5].text == "done");
    CHECK(doc[5].info == "\xE2\x96\xA0");   // checked box: a filled square
    CHECK(doc[6].info == "\xE2\x96\xA1");   // empty box
}

TEST_CASE("a fenced code block is one block per line, with its language") {
    auto doc = markdown("```cpp\nint x;\nint y;\n```");
    REQUIRE(doc.size() == 2);
    CHECK(doc[0].kind == BlockKind::code);
    CHECK(doc[0].text == "int x;");
    CHECK(doc[1].text == "int y;");
    CHECK(doc[1].info == "cpp");
}

TEST_CASE("quotes and rules") {
    auto doc = markdown("> quoted\n\n---\n\nafter");
    REQUIRE(doc.size() == 3);
    CHECK(doc[0].kind == BlockKind::quote);
    CHECK(doc[0].text == "quoted");
    CHECK(doc[1].kind == BlockKind::rule);
    CHECK(doc[2].text == "after");
}

TEST_CASE("a table is a row per block, cells apart by tabs, the header row marked") {
    auto doc = markdown("| a | **b** |\n|---|---|\n| 1 | 2 |");
    REQUIRE(doc.size() == 2);
    CHECK(doc[0].kind == BlockKind::table_row);
    CHECK(doc[0].level == 1);              // the header
    CHECK(doc[0].text == "a\tb");
    CHECK(spanned(doc[0], Style::strong) == "b");
    CHECK(doc[1].kind == BlockKind::table_row);
    CHECK(doc[1].level == 0);
    CHECK(doc[1].text == "1\t2");
}

TEST_CASE("empty input is one empty block") {
    auto doc = markdown("");
    CHECK(doc.size() == 1);
    CHECK(doc[0].text.empty());
}

TEST_CASE("review: an empty list item is kept, with its marker") {
    auto doc = markdown("- a\n-\n- c");
    REQUIRE(doc.size() == 3);
    CHECK(doc[1].kind == BlockKind::bullet);
    CHECK(doc[1].text.empty());
    CHECK(doc[1].info == "\xE2\x80\xA2");
}

TEST_CASE("each block keeps the source line it starts on, a code block's lines theirs") {
    auto doc = markdown("# Title\n\nSome text\nmore\n\n- a\n- b\n\n```cpp\nx\ny\n```\n");
    REQUIRE(doc.size() == 6);
    CHECK(doc[0].source_line == 0);   // Title
    CHECK(doc[1].source_line == 2);   // Some text more
    CHECK(doc[2].source_line == 5);   // a
    CHECK(doc[3].source_line == 6);   // b
    CHECK(doc[4].source_line == 9);   // x
    CHECK(doc[5].source_line == 10);  // y
}

namespace {
std::string shown(const Document& doc) {   // one line per block, with what it is
    std::string out;
    for (std::size_t i = 0; i < doc.size(); ++i) {
        const Block& b = doc[i];
        if (i) out += '|';
        if (b.kind == BlockKind::heading) out += "h" + std::to_string(b.level) + ":";
        if (b.kind == BlockKind::quote) out += "> ";
        if (b.kind == BlockKind::bullet || b.kind == BlockKind::ordered) out += std::string(2 * b.level, ' ') + b.info + " ";
        if (b.kind == BlockKind::code) out += "code:";
        if (b.kind == BlockKind::table_row) out += b.level ? "head:" : "row:";
        out += b.kind == BlockKind::rule ? "---" : b.text;
    }
    return out;
}
} // namespace

TEST_CASE("a hard line break starts a line, in a paragraph and in a list item") {
    CHECK(shown(markdown("one  \n**two\\\nthree** x")) == "one|two|three x");
    const auto doc = markdown("one  \n**two\\\nthree** x");
    CHECK(spanned(doc[1], Style::strong) == "two");
    CHECK(spanned(doc[2], Style::strong) == "three");
    CHECK(shown(markdown("- a<br>b\n- c")) == "\xE2\x80\xA2 a| b|\xE2\x80\xA2 c");
    CHECK(shown(markdown("| a<br>b |\n|---|\n| c |")) == "head:a b|row:c");
}

TEST_CASE("HTML inside a line: styles, links, images, keys") {
    auto doc = markdown("Press <kbd>Ctrl</kbd>, <b>bold <i>both</i></b>, <a href=\"https://x.org\" title='t'>here</a>, "
                        "<del>gone</del> H<sub>2</sub>O <img src=\"a.png\" alt=\"a plot\"> <!-- hidden -->end");
    CHECK(shown(doc) == "Press Ctrl, bold both, here, gone H2O a plot end");
    CHECK(spanned(doc[0], Style::code) == "Ctrl");
    CHECK(spanned(doc[0], Style::strong) == "bold both");
    CHECK(spanned(doc[0], Style::emphasis) == "both");
    CHECK(spanned(doc[0], Style::link) == "here");
    CHECK(span_of(doc[0], Style::link)->target == "https://x.org");
    CHECK(spanned(doc[0], Style::strike) == "gone");
}

TEST_CASE("what looks like a tag and is none stays: a template in plain text") {
    CHECK(shown(markdown("a std::vector<int> and <key>")) == "a std::vector<int> and <key>");
    CHECK(shown(markdown("<config>\ntext\n</config>")) == "<config> text </config>");
    CHECK(shown(markdown("a < b and `<b>`")) == "a < b and <b>");
}

TEST_CASE("a README's HTML header") {
    auto doc = markdown("<h1 align=\"center\">\n  <img src=\"logo.svg\" alt=\"Logo\" width=\"40\"/><br>\n  My &amp; Project\n</h1>\n\n"
                        "<p align=\"center\">\n  <a href=\"https://x.org\"><strong>Docs</strong></a> \xC2\xB7\n  second&nbsp;line &#169;\n</p>\n\n---\n\nText");
    CHECK(shown(doc) == "h1:Logo|h1:My & Project|Docs \xC2\xB7 second\xC2\xA0line \xC2\xA9|---|Text");
    CHECK(spanned(doc[2], Style::link) == "Docs");
    CHECK(spanned(doc[2], Style::strong) == "Docs");
    CHECK(doc[2].source_line == 6);
}

TEST_CASE("details: the summary, then what it holds, Markdown included") {
    auto doc = markdown("<details>\n<summary>More</summary>\n\n- a **b**\n\n```c\nx\n```\n\n</details>\n\nafter");
    CHECK(shown(doc) == "More|\xE2\x80\xA2 a b|code:x|after");
    CHECK(spanned(doc[0], Style::strong) == "More");
}

TEST_CASE("HTML lists, quotes, code and rules") {
    CHECK(shown(markdown("<ul>\n  <li>a</li>\n  <li>b\n    <ol><li>x</li><li>y</li></ol>\n  </li>\n</ul>")) ==
          "\xE2\x80\xA2 a|\xE2\x80\xA2 b|  1. x|  2. y");
    CHECK(shown(markdown("<blockquote>said</blockquote>\n\n<hr>\n\n<pre><code>a  b\n  c &lt;\n</code></pre>")) ==
          "> said|---|code:a  b|code:  c <");
}

TEST_CASE("an HTML table, with Markdown in its cells") {
    CHECK(shown(markdown("<table>\n<tr><th>A</th><th>B</th></tr>\n<tr><td>1</td><td><p>2</p></td></tr>\n</table>")) ==
          "head:A\tB|row:1\t2");
    auto doc = markdown("<table><tr><td>\n\n**one**\n\n</td><td>\n\ntwo\n\n</td></tr></table>\n\nafter");
    CHECK(shown(doc) == "row:one\ttwo|after");
    CHECK(spanned(doc[0], Style::strong) == "one");
}

TEST_CASE("comments, scripts and styles do not show; broken HTML loses no text") {
    CHECK(shown(markdown("<!-- a\n\nb -->\n\ntext\n\n<script>\nx < 1;\n</script>\n\n<style>p{}</style>\n\nend")) == "text|end");
    CHECK(shown(markdown("<div>\n<b>open\n\nnext **x**\n\n</p></ul></td></tr>\n<p>last")) == "open|next x|last");
    CHECK(shown(markdown("<div\n")) == "<div");
    CHECK(shown(markdown("a </b> <b>c")) == "a  c");
}

TEST_CASE("GitHub's alerts and footnotes") {
    auto doc = markdown("> [!WARNING]\n> Take **care**.\n\n> [!nope]\n> x");
    CHECK(shown(doc) == "> Warning|> Take care.|> [!nope] x");
    CHECK(spanned(doc[0], Style::strong) == "Warning");
    CHECK(spanned(doc[1], Style::strong) == "care");
    CHECK(shown(markdown("One[^a] two[^b].\n\n[^b]: second\n[^a]: first")) == "One[1] two[2].|1. first|2. second");
}

TEST_CASE("a lot of broken HTML takes no time") {
    std::string many;
    for (int i = 0; i < 100'000; ++i) many += "<b><a href='";
    (void)markdown("<div>" + many);
    many.clear();
    for (int i = 0; i < 50'000; ++i) many += "<ul><li>";
    (void)markdown(many);
}
