// text::syntax::KdeHighlighter: a KDE definition run over lines, its context stack as the state.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/syntax.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace prism::text;
using namespace prism::text::syntax;

namespace {

std::string language(const std::string& name, const std::string& body) {
    return "<language name=\"" + name + "\" section=\"Sources\" extensions=\"*.toy\" version=\"1\">"
           "<highlighting>" + body + "</highlighting></language>";
}

const std::string items = R"xml(<itemDatas>
    <itemData name="Normal" defStyleNum="dsNormal"/>
    <itemData name="Keyword" defStyleNum="dsKeyword"/>
    <itemData name="Comment" defStyleNum="dsComment"/>
    <itemData name="String" defStyleNum="dsString"/>
    <itemData name="Number" defStyleNum="dsDecVal"/>
  </itemDatas>)xml";

std::shared_ptr<const Definition> parsed(const std::string& name, const std::string& body) {
    auto def = parse_definition(language(name, body + items));
    REQUIRE(def.has_value());
    return std::make_shared<const Definition>(std::move(*def));
}

const std::string inner_xml = R"xml(<list name="kw"><item>magic</item></list>
  <contexts><context name="Normal" attribute="Normal"><keyword attribute="Keyword" String="kw"/></context></contexts>)xml";

const std::string c_like_xml = R"xml(<list name="kw"><item>if</item><item>int</item></list>
  <contexts>
    <context name="Normal" attribute="Normal" lineEndContext="#stay">
      <Detect2Chars attribute="Comment" context="Line" char="/" char1="/"/>
      <Detect2Chars attribute="Comment" context="Block" char="/" char1="*"/>
      <DetectChar attribute="String" context="Str" char="&quot;"/>
      <keyword attribute="Keyword" String="kw"/>
      <Float attribute="Number" String=""/>
      <IncludeRules context="##Inner"/>
    </context>
    <context name="Line" attribute="Comment" lineEndContext="#pop"/>
    <context name="Block" attribute="Comment" lineEndContext="#stay">
      <Detect2Chars attribute="Comment" context="#pop" char="*" char1="/"/>
    </context>
    <context name="Str" attribute="String" lineEndContext="#pop">
      <DetectChar attribute="String" context="#pop" char="&quot;"/>
    </context>
  </contexts>)xml";

struct Fixture {
    std::shared_ptr<const Definition> main = parsed("C", c_like_xml);
    std::shared_ptr<const Definition> inner = parsed("Inner", inner_xml);
    KdeHighlighter h{main, [this](std::string_view name) -> std::shared_ptr<const Definition> {
                         return name == "Inner" ? inner : nullptr;
                     }};

    std::vector<Span> spans(std::string_view line, Highlighter::State before = 0) const {
        std::vector<Span> out;
        h.highlight(line, before, out);
        return out;
    }
    Highlighter::State end_state(std::string_view line, Highlighter::State before = 0) const {
        std::vector<Span> out;
        return h.highlight(line, before, out);
    }
};

KdeHighlighter highlighter_of(const std::string& body) { return KdeHighlighter(parsed("T", body)); }

} // namespace

TEST_CASE("a block comment carries over to the next line through the state") {
    const Fixture f;
    const auto state = f.end_state("a /* b");
    CHECK(state != 0);
    const auto second = f.spans("c */ d", state);
    REQUIRE(second.size() == 1);
    CHECK(second[0] == Span{0, 4, Style::comment});
}

TEST_CASE("equal stacks give equal states") {
    const Fixture f;
    const auto a = f.end_state("x /* one");
    const auto b = f.end_state("int y; /* two words");
    CHECK(a != 0);
    CHECK(a == b);
}

TEST_CASE("a line that ends where it began returns the state it got") {
    const Fixture f;
    CHECK(f.end_state("int x;", 0) == 0);
}

TEST_CASE("#pop and lineEndContext") {
    const Fixture f;
    CHECK(f.end_state("x // note") == 0);
    CHECK(f.end_state("\"open string") == 0);
}

TEST_CASE("a zero-length match does not loop") {
    const auto h = highlighter_of(R"xml(<contexts><context name="A" attribute="Normal">
        <RegExpr attribute="Keyword" String="(?=x)"/></context></contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("abc", 0, out) == 0);
    CHECK(h.highlight("xxx", 0, out) == 0);
}

TEST_CASE("a lookAhead that stays in its context does not loop") {
    const auto h = highlighter_of(R"xml(<contexts><context name="A" attribute="Keyword">
        <RegExpr attribute="Normal" String="a" lookAhead="true"/></context></contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("aaa", 0, out) == 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0] == Span{0, 3, Style::keyword});
}

TEST_CASE("runs merge and map to styles") {
    const Fixture f;
    CHECK(f.spans("if") == std::vector<Span>{Span{0, 2, Style::keyword}});
    CHECK(f.spans("abc def").empty());
    std::vector<Run> runs;
    f.h.runs("a  b", 0, runs);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].begin == 0);
    CHECK(runs[0].end == 4);
}

TEST_CASE("keywords do not start inside a word") {
    const Fixture f;
    CHECK(f.spans("xif").empty());
    CHECK(f.spans("if(x)") == std::vector<Span>{Span{0, 2, Style::keyword}});
}

namespace {
std::string repeated_to(std::string_view unit, std::size_t size)
{
    std::string out;
    while (out.size() < size) out += unit;
    return out;
}

std::chrono::nanoseconds best_of_three(const auto& run)
{
    auto best = std::chrono::nanoseconds::max();
    for (int i = 0; i < 3; ++i) {
        const auto start = std::chrono::steady_clock::now();
        run();
        best = std::min(best, std::chrono::steady_clock::now() - start);
    }
    return best;
}
} // namespace

// Four times the text must take about four times as long, not sixteen: the growth is measured
// rather than a fixed time, which a loaded machine or a slow build would exceed (it did, in a
// parallel `meson test --repeat`: 0.8 s alone, 1.6 s under load, against a 1 s limit).
TEST_CASE("highlighting a very long line takes time linear in its length") {
    const Fixture f;
    const auto time_of = [&](std::size_t size) {
        const std::string word(size, 'a');
        const std::string mixed = repeated_to("ab = 12; ", size);
        return best_of_three([&] { f.spans(word); f.spans(mixed); });
    };
    const auto small = time_of(25000), large = time_of(100000);
    CHECK(large < 10 * small);
}

TEST_CASE("IncludeRules from another definition") {
    const Fixture f;
    CHECK(f.spans("magic") == std::vector<Span>{Span{0, 5, Style::keyword}});
}

TEST_CASE("an include naming a missing definition is skipped") {
    const auto h = KdeHighlighter(parsed("C", c_like_xml));
    std::vector<Span> out;
    CHECK(h.highlight("if magic", 0, out) == 0);
    CHECK(out == std::vector<Span>{Span{0, 2, Style::keyword}});
}

TEST_CASE("editing one line of a long file re-highlights one line") {
    const Fixture f;
    std::vector<std::string> lines(10000, "int x;");
    std::vector<Highlighter::State> states(lines.size());
    Highlighter::State s = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) s = states[i] = f.end_state(lines[i], s);
    lines[5000] = "int y; // edited";
    std::size_t redone = 0;
    for (std::size_t i = 5000; i < lines.size(); ++i) {
        s = f.end_state(lines[i], s);
        ++redone;
        if (s == states[i]) break;
    }
    CHECK(redone == 1);
}

TEST_CASE("an empty line applies lineEmptyContext, which defaults to lineEndContext") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><LineContinue attribute="Normal" context="B" char="\"/></context>
        <context name="B" attribute="Keyword" lineEndContext="#pop"/>
        <context name="C" attribute="Normal" lineEmptyContext="#pop" lineEndContext="#stay"/>
        </contexts>)xml");
    std::vector<Span> out;
    const auto continued = h.highlight("x\\", 0, out);
    CHECK(continued != 0);
    CHECK(h.highlight("", continued, out) == 0);
}

TEST_CASE("stopEmptyLineContextSwitchLoop ends the loop of empty line switches") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="B" char="{"/></context>
        <context name="B" attribute="Normal" lineEmptyContext="#pop" stopEmptyLineContextSwitchLoop="true">
          <DetectChar attribute="Normal" context="C" char="{"/></context>
        <context name="C" attribute="Normal" lineEmptyContext="#pop"/>
        </contexts>)xml");
    std::vector<Span> out;
    const auto in_b = h.highlight("{", 0, out);
    const auto in_c = h.highlight("{", in_b, out);
    CHECK(in_b != 0);
    CHECK(h.highlight("", in_c, out) == in_b);
}

TEST_CASE("a fallthroughContext switches without consuming") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="B" char="{"/></context>
        <context name="B" attribute="Keyword" fallthroughContext="#pop">
          <DetectChar attribute="Keyword" char="k"/></context>
        </contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("{kkz", 0, out) == 0);
    CHECK(out == std::vector<Span>{Span{1, 3, Style::keyword}});
}

TEST_CASE("includeAttrib gives the host the included context's attribute") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><IncludeRules context="B" includeAttrib="true"/></context>
        <context name="B" attribute="Comment"><DetectChar context="#stay" char="!"/></context>
        </contexts>)xml");
    std::vector<Span> out;
    h.highlight("ab", 0, out);
    CHECK(out == std::vector<Span>{Span{0, 2, Style::comment}});
}

TEST_CASE("a rule without an attribute takes its context's") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Number"><DetectChar context="#stay" char="x"/></context>
        </contexts>)xml");
    std::vector<Span> out;
    h.highlight("axb", 0, out);
    CHECK(out == std::vector<Span>{Span{0, 3, Style::number}});
}

TEST_CASE("a dynamic rule closes with the text its opener captured") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal">
          <RegExpr attribute="String" context="Doc" String="&lt;&lt;(\w+)"/></context>
        <context name="Doc" attribute="String">
          <RegExpr attribute="String" context="#pop" String="^%1$" dynamic="true"/></context>
        </contexts>)xml");
    std::vector<Span> out;
    const auto open = h.highlight("<<END", 0, out);
    CHECK(open != 0);
    CHECK(h.highlight("STOP", open, out) == open);
    CHECK(h.highlight("END", open, out) == 0);
    const auto other = h.highlight("<<STOP", 0, out);
    CHECK(other != open);
}

TEST_CASE("a pop at the main context does not leave it") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal" lineEndContext="#pop"><DetectChar context="#pop" char="x"/></context>
        </contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("axa", 0, out) == 0);
}

TEST_CASE("a state from nowhere starts the document") {
    const Fixture f;
    CHECK(f.spans("if", 12345) == std::vector<Span>{Span{0, 2, Style::keyword}});
}

TEST_CASE("non-ASCII text advances a whole character") {
    const Fixture f;
    CHECK(f.spans("héllo if") == std::vector<Span>{Span{7, 9, Style::keyword}});
}

TEST_CASE("a 100,000-character line with regex rules highlights in under one second") {
    const auto h = highlighter_of(R"xml(<contexts><context name="A" attribute="Normal">
        <RegExpr attribute="Keyword" String="[A-Za-z_][A-Za-z0-9_]*"/>
        <RegExpr attribute="String" String="'[^']*'"/>
        <RegExpr attribute="Number" String="[0-9]+\.[0-9]+"/>
        </context></contexts>)xml");
    std::string mixed;
    while (mixed.size() < 100000) mixed += "ab = 12 + caf\xC3\xA9; ";
    std::vector<Span> out;
    const auto start = std::chrono::steady_clock::now();
    h.highlight(mixed, 0, out);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::printf("regex perf line: %lld ms\n",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()));
    CHECK(elapsed < std::chrono::seconds(1));
}

TEST_CASE("a line with invalid UTF-8 highlights without crashing and keeps its offsets") {
    const auto h = highlighter_of(R"xml(<contexts><context name="A" attribute="Normal">
        <RegExpr attribute="Keyword" String="[a-z]+"/></context></contexts>)xml");
    std::vector<Span> out;
    h.highlight(std::string("ab \xFF\xFE cd"), 0, out);
    CHECK(out == std::vector<Span>{Span{0, 2, Style::keyword}, Span{6, 8, Style::keyword}});
}

TEST_CASE("the context stack is capped at 256 frames") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="A" char="{"/></context>
        </contexts>)xml");
    std::vector<Span> out;
    std::set<Highlighter::State> seen;
    Highlighter::State s = 0;
    for (int i = 0; i < 1000; ++i) {
        s = h.highlight("{", s, out);
        seen.insert(s);
    }
    CHECK(seen.size() <= 257);
}

TEST_CASE("captures of a regex do not make states when no dynamic rule can use them") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal">
          <RegExpr attribute="Normal" context="B" String="&lt;(\w+)&gt;"/></context>
        <context name="B" attribute="Normal"/>
        </contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("<one>", 0, out) == h.highlight("<two>", 0, out));
}

TEST_CASE("a rule that ends inside a multi-byte character leaves the next rule on a boundary") {
    const auto h = highlighter_of(
        "<contexts><context name=\"A\" attribute=\"Normal\">"
        "<StringDetect attribute=\"Keyword\" String=\"\xC3\"/>"
        "<RegExpr attribute=\"String\" String=\".\"/></context></contexts>");
    std::vector<Span> out;
    h.highlight("\xC3\xA9\xE2\x82\xACx", 0, out);
    CHECK(out == std::vector<Span>{Span{0, 2, Style::keyword}, Span{2, 6, Style::string}});
}

TEST_CASE("A!B pushes both contexts, B on top") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="One!Two" char="x"/></context>
        <context name="One" attribute="Keyword"/>
        <context name="Two" attribute="String" lineEndContext="#pop"/>
    </contexts>)xml");
    std::vector<Span> out;
    const auto state = h.highlight("x ab", 0, out);
    CHECK(out == std::vector<Span>{Span{1, 4, Style::string}});
    CHECK(state != 0);
}

TEST_CASE("#pop(N) leaves N contexts") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="B" char="b"/></context>
        <context name="B" attribute="Keyword"><DetectChar attribute="Normal" context="C" char="c"/></context>
        <context name="C" attribute="String"><DetectChar attribute="Normal" context="#pop(2)" char="d"/></context>
    </contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("bcd e", 0, out) == 0);
}

TEST_CASE("an empty line gives one empty run in the item data of the context it ends in") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal" lineEmptyContext="B"/>
        <context name="B" attribute="Keyword"/>
    </contexts>)xml");
    std::vector<Run> runs;
    h.runs("", 0, runs);
    REQUIRE(runs.size() == 1);
    CHECK((runs[0].begin == 0 && runs[0].end == 0));
    REQUIRE(runs[0].item);
    CHECK(runs[0].item->name == "Keyword");
    std::vector<Span> spans;
    h.highlight("", 0, spans);
    CHECK(spans.empty());
}

TEST_CASE("a line the scan gives up on at its start keeps the style of the context it is stuck in") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Keyword" fallthroughContext="B"/>
        <context name="B" attribute="Keyword" fallthroughContext="A"/>
    </contexts>)xml");
    std::vector<Span> out;
    h.highlight("abc", 0, out);
    CHECK(out == std::vector<Span>{Span{0, 3, Style::keyword}});
}

TEST_CASE("#pop(N) with N above the stack depth stops at the main context") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="B" char="b"/></context>
        <context name="B" attribute="Keyword"><DetectChar attribute="Normal" context="#pop(9)" char="d"/></context>
    </contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("bd", 0, out) == 0);
}

TEST_CASE("a name that cannot be found inside A!Missing!C is left out and the others are pushed") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><DetectChar attribute="Normal" context="One!Missing!Two" char="x"/></context>
        <context name="One" attribute="Keyword"/>
        <context name="Two" attribute="String" lineEndContext="#pop"/>
    </contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("x ab", 0, out) != 0);
    CHECK(out == std::vector<Span>{Span{1, 4, Style::string}});
}

TEST_CASE("a lookAhead rule that switches context hands the text to the new context") {
    const auto h = highlighter_of(R"xml(<contexts>
        <context name="A" attribute="Normal"><RegExpr attribute="Normal" context="B" String="x" lookAhead="true"/></context>
        <context name="B" attribute="Keyword"><DetectChar attribute="String" context="#stay" char="x"/></context>
    </contexts>)xml");
    std::vector<Span> out;
    h.highlight("axb", 0, out);
    CHECK(out == std::vector<Span>{Span{1, 2, Style::string}, Span{2, 3, Style::keyword}});
}

TEST_CASE("a Windows line ending is an ordinary character") {
    const auto h = highlighter_of(R"xml(<contexts><context name="A" attribute="Normal">
        <RegExpr attribute="Keyword" String="[a-z]+"/></context></contexts>)xml");
    std::vector<Span> out;
    CHECK(h.highlight("abc\r", 0, out) == 0);
    CHECK(out == std::vector<Span>{Span{0, 3, Style::keyword}});
}
