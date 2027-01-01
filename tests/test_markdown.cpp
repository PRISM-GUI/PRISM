// text::markdown: GitHub-flavoured Markdown into a text::Document, parsed by cmark-gfm.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/markdown.hpp>
#include <prism/text/to_markdown.hpp>

#include <algorithm>
#include <ctime>
#include <string>
#include <utility>
#include <string_view>
#include <tuple>
#include <vector>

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

TEST_CASE("what stands in a list item says so: code, a table, a heading, a quote, a rule") {
    const auto doc = markdown("- a\n\n  ```py\n  x\n  y\n  ```\n  - b\n\n    | t |\n    |---|\n    | 1 |\n\n    > said\n\n"
                              "    ## head\n\n    ***\n\nafter\n\n> quoted\n> - its item\n");
    std::vector<std::tuple<BlockKind, std::string, int>> got;
    for (std::size_t i = 0; i < doc.size(); ++i) got.emplace_back(doc[i].kind, doc[i].text, doc[i].inside);
    using enum BlockKind;
    CHECK(got == std::vector<std::tuple<BlockKind, std::string, int>>{
        {bullet, "a", 0}, {code, "x", 1}, {code, "y", 1}, {bullet, "b", 0}, {table_row, "t", 2}, {table_row, "1", 2},
        {quote, "said", 2}, {heading, "head", 2}, {rule, "", 2}, {paragraph, "after", 0}, {quote, "quoted", 0},
        {bullet, "its item", 0}});
}

TEST_CASE("a list written with blank lines between its items is loose") {
    const auto tight = markdown("- a\n- b"), loose = markdown("- a\n\n- b\n  - c");
    CHECK_FALSE(tight[0].loose);
    CHECK(loose[0].loose);
    CHECK(loose[1].loose);
    CHECK_FALSE(loose[2].loose);
}

TEST_CASE("code and tables in a list item come back from Markdown in it") {
    for (const std::string source : {"- a\n\n  ```py\n  x\n  ```\n\n- b\n", "1. a\n   - b\n\n     | t |\n     | --- |\n     | 1 |\n"}) {
        const auto doc = markdown(source), again = markdown(prism::text::to_markdown(doc));
        REQUIRE(again.size() == doc.size());
        for (std::size_t i = 0; i < doc.size(); ++i) {
            CHECK(again[i].text == doc[i].text);
            CHECK(again[i].kind == doc[i].kind);
            CHECK(again[i].level == doc[i].level);
            CHECK(again[i].inside == doc[i].inside);
        }
    }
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
    CHECK(doc.sections() == std::vector<Section>{{0, 2, true}});
}

TEST_CASE("details with an id keep their state by it through a new text; those without, by summary and order") {
    const auto thought = [](std::string id, std::string text) {
        return "<details" + (id.empty() ? std::string{} : " id=\"" + id + "\"") + "><summary>Thinking</summary>\n\n" + text + "\n\n</details>\n\n";
    };
    Document doc{markdown(thought("t1", "one") + thought("t2", "two"))};
    CHECK(doc.sections()[0].key == "t1");
    doc.toggle_section(doc.sections()[1].head);   // the user opens the second
    doc.reset(markdown(thought("t0", "zero") + thought("t1", "one") + thought("t2", "two")));   // a thought before them
    REQUIRE(doc.sections().size() == 3);
    CHECK(doc.sections()[0].closed);   // new: as written
    CHECK(doc.sections()[1].closed);
    CHECK_FALSE(doc.sections()[2].closed);   // t2, still open
    Document plain{markdown(thought("", "one") + thought("", "two"))};
    plain.toggle_section(plain.sections()[1].head);
    plain.reset(markdown(thought("", "one") + thought("", "two")));
    CHECK_FALSE(plain.sections()[1].closed);   // the same text: the same state
}

TEST_CASE("details: open ones, one in the other, without a summary, without an end, in a table") {
    CHECK(markdown("<details open><summary>S</summary>x</details>").sections() == std::vector<Section>{{0, 1}});
    auto nested = markdown("top\n\n<details>\n<summary>A</summary>\n\none\n\n<details>\n\ntwo\n\n</details>\n\n</details>\n\nafter");
    CHECK(shown(nested) == "top|A|one|Details|two|after");
    CHECK(nested.sections() == std::vector<Section>{{1, 3, true}, {3, 1, true}});
    CHECK(markdown("<details><summary>S</summary>\n\nx\n\ny").sections() == std::vector<Section>{{0, 2, true}});
    CHECK(markdown("<details><summary>S</summary></details>").sections().empty());
    CHECK(markdown("</details></summary><summary>S</summary>x").sections().empty());
    CHECK(markdown("<table><tr><td><details><summary>S</summary>x</details></td></tr></table>").sections().empty());
    CHECK(markdown("> [!NOTE] said\n\n<details><summary>S</summary>\n\n> [!TIP] in\n\n</details>").sections()
          == std::vector<Section>{{2, 2, true}});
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

namespace {
std::string times(int n, std::string_view s) {
    std::string out;
    for (int i = 0; i < n; ++i) out += s;
    return out;
}
// The processor's time for it, which other programs do not lengthen by running.
double cost(const std::string& text) {
    const std::clock_t from = std::clock();
    (void)markdown(text);
    return static_cast<double>(std::clock() - from) / CLOCKS_PER_SEC;
}

// `source(n)` is a document n times smaller than source(1). Four times the text takes four times the work, sixteen when the
// cost grows as its square. A busy machine only adds to a measure, so the least of a few is right: tried again while it is not.
bool in_proportion(auto source) {
    double whole = cost(source(1)), quarter = cost(source(4));
    for (int tries = 0; whole > 9 * quarter && whole > 0.05 && tries < 8; ++tries) {
        whole = std::min(whole, cost(source(1)));
        quarter = std::min(quarter, cost(source(4)));
    }
    return whole <= 9 * quarter || whole <= 0.05;
}

// Not blown up: how many bytes its spans hold.
std::size_t weight(auto source) {
    CHECK(in_proportion(source));
    const auto doc = markdown(source(1));
    std::size_t bytes = 0;
    for (std::size_t i = 0; i < doc.size(); ++i)
        for (const Span& sp : doc[i].spans) bytes += sizeof(Span) + sp.target.size();
    return bytes;
}
} // namespace

TEST_CASE("a hostile document costs time and memory in proportion to its size") {
    CHECK(weight([](int n) { return "<div>" + times(100'000 / n, "<b><a href='"); }) < 1'000'000);
    CHECK(weight([](int n) { return times(50'000 / n, "<ul><li>"); }) == 0);
    CHECK(weight([](int n) { return "<div>\n" + times(100'000 / n, "<a ") + "b=\">"; }) == 0);                         // tags that never end
    CHECK(weight([](int n) { return "<div>\n<a href=\"" + std::string(100'000 / n, 'x') + "\">" + times(20'000 / n, "a<br>"); }) < 5'000'000);
    CHECK(weight([](int n) { return "[" + times(20'000 / n, "a\\\n") + "b](" + std::string(100'000 / n, 'x') + ")"; }) < 5'000'000);
    CHECK(weight([](int n) { return times(20'000 / n, "a *b*\\\n"); }) < 5'000'000);                                   // many spans, many lines
    CHECK(weight([](int n) { return "<table><tr>" + times(30'000 / n, "<td><b>x</b>"); }) < 5'000'000);
    CHECK(weight([](int n) { return times(2'000 / n, "*a **b ") + times(5'000 / n, "c\\\n") + times(2'000 / n, "d** e*"); }) < 20'000'000);
}

TEST_CASE("a table with one very wide cell costs time in proportion to its size") {
    CHECK(in_proportion([](int n) {
        return "| a |\n|---|\n| " + std::string(100'000 / n, 'x') + " |\n" + times(20'000 / n, "| b |\n");
    }));
}

TEST_CASE("a document nested deeper than any stack is read") {
    constexpr int levels = 100'000;
    std::string emphasis;
    for (int i = 0; i < levels / 2; ++i) emphasis += "*a **b ";
    emphasis += "end";
    for (int i = 0; i < levels / 2; ++i) emphasis += "** *";
    const auto text = markdown(emphasis);
    REQUIRE(text.size() == 1);
    CHECK(text[0].text.contains("end"));
    const auto links = markdown(times(20'000, "![") + "deep" + times(20'000, "](x)"));
    CHECK(links[0].text == "deep");
    const auto quotes = markdown(times(5'000, "> ") + "deep");
    REQUIRE(quotes.size() == 1);
    CHECK(quotes[0].text == "deep");
    CHECK(quotes[0].kind == BlockKind::quote);
    const auto lists = markdown(times(2'000, "- ") + "deep");
    CHECK(lists[lists.size() - 1].text.ends_with("deep"));   // cmark nests lists to a depth, the rest is text
}

TEST_CASE("a tag opened twice, and a link opened in another") {
    auto doc = markdown("<b>a <b>b</b> c</b> d <a href=\"x\">e <a href=\"y\">f</a>");
    CHECK(std::ranges::contains(doc[0].spans, Span{0, 5, Style::strong}));   // "a b c"
    REQUIRE(span_of(doc[0], Style::link));
    CHECK(spanned(doc[0], Style::link) == "e ");
    CHECK(doc[0].spans.back().target == "y");
}

TEST_CASE("a table knows its widest cells, and what ends has space after it") {
    const auto doc = markdown("| a | b |\n|---|---|\n| **long** one | 2 |\n\n```\nx\ny\n```\n\nafter");
    REQUIRE(doc.size() == 5);
    REQUIRE(doc[0].columns);
    CHECK(*doc[0].columns == std::vector<Column>{{"long one"}, {"b"}});
    CHECK(doc[1].columns == doc[0].columns);
    CHECK_FALSE(doc[0].space_after);
    CHECK(doc[1].space_after);
    CHECK_FALSE(doc[2].space_after);
    CHECK(doc[3].space_after);
}

TEST_CASE("an HTML table is measured too") {
    const auto doc = markdown("<table><tr><td>a</td><td>bbb</td></tr><tr><td>cc</td><td>d</td></tr></table>");
    REQUIRE(doc[0].columns);
    CHECK(*doc[0].columns == std::vector<Column>{{"cc"}, {"bbb"}});
}

TEST_CASE("an image is a span over its words: its address and the size asked for") {
    auto doc = markdown("a ![the *plot*](p/a.png) b\n\n<img src=\"b.svg\" width=\"300\" height=\"20px\"> <img src='c.png' alt='c' width='50%'>");
    CHECK(shown(doc) == "a the plot b|b.svg c");
    CHECK(spanned(doc[0], Style::image) == "the plot");
    CHECK(span_of(doc[0], Style::image)->target == "p/a.png");
    CHECK(doc[1].spans[0].size == ImageSize{.width = 300.f, .height = 20.f});
    CHECK(doc[1].spans[1].size == ImageSize{.share = 0.5f});
    CHECK(doc.images() == std::vector<std::string>{"p/a.png", "b.svg", "c.png"});
}

TEST_CASE("a badge: an image in a link") {
    auto doc = markdown("[![CI](ci.svg)](https://x.org)\n\n<p><a href=\"https://y.org\"><img src=\"b.svg\" alt=\"B\"></a>\n<a href=\"https://z.org\"><img src=\"b.svg\" alt=\"C\"></a></p>");
    CHECK(spanned(doc[0], Style::image) == "CI");
    CHECK(span_of(doc[0], Style::link)->target == "https://x.org");
    CHECK(shown(doc) == "CI|B C");
    CHECK(doc.images() == std::vector<std::string>{"ci.svg", "b.svg"});
}

TEST_CASE("align=\"center\": what is in the element, Markdown included, until it closes") {
    auto doc = markdown("<h1 align=\"center\">T</h1>\n<p align=\"center\">a<br>b</p>\n\nc\n\n<div align=\"center\">\n\n# D\n\ne\n\n<p align=\"left\">f</p>\n\n</div>\n\ng\n\n"
                        "<p align=\"center\">h\n<p>i");
    std::string centred;
    for (std::size_t i = 0; i < doc.size(); ++i)
        if (doc[i].align == Align::centre) centred += doc[i].text;
    CHECK(centred == "TabDeh");
}

TEST_CASE("a generator's comment hides the code fences it holds") {
    CHECK(shown(markdown("<!--[[[cog\nrun(\"\"\"\nx\n\"\"\")\n\n```\ny\n```\n]]]-->\n```python\nx\n```\nType: <class 'a.B'>\n<!--[[[end]]]-->\n\nafter")) ==
          "code:x|Type: <class 'a.B'>|after");
}

TEST_CASE("the sides of a table's columns and cells, and of a paragraph") {
    const auto doc = markdown("| a | b | c |\n|:--|:-:|--:|\n| 1 | 2 | 3 |");
    CHECK(doc[0].info == "lcr");
    CHECK(doc[1].info == "lcr");
    CHECK(to_markdown(doc).contains("| --- | :---: | ---: |"));
    CHECK(markdown("| a | b |\n|---|---|")[0].info.empty());
    const auto html = markdown("<table><tr align=\"right\"><td>a</td><td align=\"center\">b</td><td><p align=\"left\">c</p></td></tr>"
                               "<tr><td>d</td></tr></table>\n\n<p align=\"right\">e</p>");
    CHECK(html[0].info == "rcl");
    CHECK(html[1].info.empty());
    CHECK(html[2].align == Align::right);
}

TEST_CASE("fences one after the other are blocks of their own, with space after each") {
    const auto doc = markdown("```bash\nls\npwd\n```\n```console\nout\n```\n```console\nmore\n```\n\n- item\n\n  ```sh\n  a\n  ```\n  ```sh\n  b\n  ```");
    REQUIRE(doc.size() == 7);
    CHECK_FALSE(doc[0].space_after);   // ls, then pwd: one fence
    CHECK(doc[1].space_after);         // bash, then console
    CHECK(doc[2].space_after);         // two fences of one language
    CHECK(doc[3].text == "more");
    CHECK(doc[5].text == "a");
    CHECK(doc[5].space_after);         // in a list item too
}

TEST_CASE("blocks in a div with data-tone take its tone, inner divs too, until it closes") {
    using prism::ui::Tone;
    const auto doc = markdown("<div data-tone=\"info\" align=\"right\">\n\nyou **asked**\n\n- a list\n\n```\ncode\n```\n\n"
                              "<div>\n\ninner\n\n</div>\n\n</div>\n\n<div data-tone=\"loud\">\n\nafter\n\n</div>");
    REQUIRE(doc.size() == 5);
    for (std::size_t i = 0; i < 4; ++i) CHECK(doc[i].tone == Tone::info);
    CHECK(doc[0].align == Align::right);
    CHECK(doc[3].text == "inner");
    CHECK(doc[4].text == "after");
    CHECK(doc[4].tone == Tone::normal);   // a tone it does not know: none
}

TEST_CASE("an image written for light and for dark: one image, and its twin") {
    using Addresses = std::vector<std::string>;
    const std::string source = "<picture>\n<source media=\"(prefers-color-scheme: dark)\" srcset=\"night.png 2x, big.png\">\n"
                               "<source type=\"image/avif\" srcset=\"new.avif\">\n<img src=\"day.png\" alt=\"p\">\n</picture>\n<img src=\"next.png\">";
    for (const auto& doc : {markdown(source), markdown("see " + source)}) {
        CHECK(doc.images() == Addresses{"day.png", "night.png", "next.png"});
        CHECK(doc.dark_images() == DarkImages{{"day.png", "night.png"}});
    }
    const auto github = markdown("![a](d.png#gh-dark-mode-only)\n![a](l.png#gh-light-mode-only)\n![b](o.png)");
    CHECK(shown(github) == "a b");
    CHECK(github.images() == Addresses{"l.png#gh-light-mode-only", "d.png#gh-dark-mode-only", "o.png"});
    Document kept{"x"};
    kept.assign(markdown(source));
    CHECK(kept.dark_images().size() == 1);
}

TEST_CASE("a div with data-bubble is a bubble: its side, its width, its time on its last block, and less space to the next on its side") {
    const auto doc = markdown("<div data-bubble=\"right\" data-tone=\"info\" data-max-width=\"60%\" data-time=\"14:02\">\n\nhello\n\n"
                              "second\n\n</div>\n\n<div data-bubble=\"right\" data-time=\"14:03\">\n\nagain\n\n</div>\n\n"
                              "<div data-bubble=\"left\" data-max-width=\"420px\">\n\nreply\n\n</div>\n\nplain");
    REQUIRE(doc.size() == 5);
    using prism::text::BubbleSide;
    CHECK(doc[0].bubble.side == BubbleSide::right);
    CHECK(doc[0].bubble.max_width == doctest::Approx(0.6f));
    CHECK(doc[0].tone == prism::ui::Tone::info);
    CHECK(doc[0].bubble.starts);
    CHECK_FALSE(doc[0].bubble.ends);
    CHECK_FALSE(doc[1].bubble.starts);
    CHECK(doc[0].bubble.time.empty());
    CHECK(doc[1].bubble.ends);
    CHECK(doc[1].bubble.time == "14:02");
    CHECK(doc[1].bubble.closer);            // "again" is on the right too
    CHECK(doc[1].space_after);
    CHECK(doc[2].bubble.max_width == doctest::Approx(0.75f));   // said nothing: three quarters
    CHECK(doc[2].bubble.ends);
    CHECK_FALSE(doc[2].bubble.closer);      // "reply" is on the left
    CHECK(doc[3].bubble.side == BubbleSide::left);
    CHECK(doc[3].bubble.max_width == doctest::Approx(420.f));
    CHECK(doc[3].bubble.time.empty());
    CHECK(doc[4].bubble.side == BubbleSide::none);
}

TEST_CASE("the lines of a paragraph in a bubble stay in it, and the last has its time") {
    const auto doc = markdown("<div data-bubble=\"right\" data-max-width=\"60%\" data-time=\"14:02\">\n\nfirst  \nsecond  \nthird\n\n</div>\n\nplain");
    REQUIRE(doc.size() == 4);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(doc[i].bubble.side == prism::text::BubbleSide::right);
        CHECK(doc[i].bubble.max_width == doctest::Approx(0.6f));
        CHECK(doc[i].bubble.starts == (i == 0));
        CHECK(doc[i].bubble.ends == (i == 2));
    }
    CHECK(doc[2].bubble.time == "14:02");
    CHECK(doc[3].bubble.side == prism::text::BubbleSide::none);
}

TEST_CASE("a bubble of a fence alone is one block, the whole bubble, with its time; data-meta is data-time's other name") {
    const auto doc = markdown("<div data-bubble=\"right\" data-tone=\"info\" data-meta=\"14:06\">\n\n```\nmake\n```\n\n</div>\n\nafter");
    REQUIRE(doc.size() == 2);
    using prism::text::BubbleSide;
    CHECK(doc[0].kind == BlockKind::code);
    CHECK(doc[0].text == "make");
    CHECK(doc[0].bubble.side == BubbleSide::right);
    CHECK(doc[0].bubble.starts);
    CHECK(doc[0].bubble.ends);
    CHECK(doc[0].bubble.time == "14:06");
    CHECK(doc[1].bubble.side == BubbleSide::none);
}

TEST_CASE("a fold with no summary in a bubble has its line in the bubble too") {
    const auto doc = markdown("<div data-bubble=\"left\" data-tone=\"info\">\n\n<details>\n\nhidden\n\n</details>\n\n</div>");
    REQUIRE(doc.size() == 2);
    CHECK(doc[0].text == "Details");
    CHECK(doc[0].bubble.side == prism::text::BubbleSide::left);
    CHECK(doc[0].bubble.starts);
    CHECK(doc[0].tone == prism::ui::Tone::info);
    CHECK(doc[1].bubble.ends);
}
