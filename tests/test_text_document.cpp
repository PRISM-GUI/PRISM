// text::Document (doc/design/text-stack.md): blocks of text with styled spans, edited in place,
// observed, and undone. Checked against a plain std::string doing the same edits.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/document.hpp>

#include <random>
#include <string>
#include <vector>

using namespace prism::text;

TEST_CASE("a text becomes one block per line, and comes back the same") {
    Document doc{"first\nsecond\n\nfourth"};
    REQUIRE(doc.size() == 4);
    CHECK(doc[1].text == "second");
    CHECK(doc[2].text.empty());
    CHECK(doc.text() == "first\nsecond\n\nfourth");
    CHECK(doc.bytes() == 20);
    CHECK(Document{}.size() == 1);   // an empty document still has a block to type in
}

TEST_CASE("positions and byte offsets convert both ways") {
    Document doc{"ab\ncde\nf"};
    CHECK(doc.position_at(0) == Position{0, 0});
    CHECK(doc.position_at(2) == Position{0, 2});
    CHECK(doc.position_at(3) == Position{1, 0});
    CHECK(doc.position_at(8) == Position{2, 1});
    CHECK(doc.offset_of({1, 2}) == 5);
    CHECK(doc.end() == Position{2, 1});
}

TEST_CASE("inserting within a line, and across lines") {
    Document doc{"hello world"};
    CHECK(doc.insert({0, 5}, ",") == Position{0, 6});
    CHECK(doc.text() == "hello, world");
    CHECK(doc.insert({0, 6}, "\nbig\n") == Position{2, 0});
    CHECK(doc.text() == "hello,\nbig\n world");
    CHECK(doc.size() == 3);
}

TEST_CASE("erasing within a line, and across lines joins them") {
    Document doc{"one\ntwo\nthree"};
    doc.erase({{0, 1}, {0, 3}});
    CHECK(doc.text() == "o\ntwo\nthree");
    doc.erase({{0, 1}, {2, 2}});
    CHECK(doc.text() == "oree");
    CHECK(doc.size() == 1);
}

TEST_CASE("each edit says which blocks changed") {
    Document doc{"a\nb\nc"};
    std::vector<Change> seen;
    auto c = doc.on_change().connect([&](const Change& ch) { seen.push_back(ch); });
    doc.insert({1, 1}, "x");
    doc.insert({1, 0}, "\n");
    doc.erase({{0, 1}, {2, 0}});
    REQUIRE(seen.size() == 3);
    CHECK(seen[0] == Change{1, 1, 1});   // block 1 replaced by one block
    CHECK(seen[1] == Change{1, 1, 2});   // block 1 became two
    CHECK(seen[2] == Change{0, 3, 1});   // blocks 0..2 joined into one
}

TEST_CASE("an edited block gets a new version; the others keep theirs") {
    Document doc{"a\nb"};
    const auto a = doc[0].version, b = doc[1].version;
    doc.insert({1, 0}, "x");
    CHECK(doc[0].version == a);
    CHECK(doc[1].version != b);
}

TEST_CASE("spans move with the text: bold grows when typed at its end, a link does not") {
    Document doc{"say hello"};
    doc.style({{0, 4}, {0, 9}}, Style::strong);
    doc.style({{0, 0}, {0, 3}}, Style::link);
    doc.insert({0, 9}, "!");          // end of bold: bold grows
    doc.insert({0, 3}, "s");          // end of the link: the link stays "say"
    doc.insert({0, 0}, ">");          // before everything: both move
    // ">says hello!": link [1,4), bold [6,12)
    const auto& spans = doc[0].spans;
    REQUIRE(spans.size() == 2);
    auto find = [&](Style s) {
        for (const auto& sp : spans) if (sp.style == s) return sp;
        return Span{};
    };
    CHECK(find(Style::link).begin == 1);
    CHECK(find(Style::link).end == 4);
    CHECK(find(Style::strong).begin == 6);
    CHECK(find(Style::strong).end == 12);
}

TEST_CASE("erasing a styled range removes its span; erasing part of it shrinks it") {
    Document doc{"plain bold plain"};
    doc.style({{0, 6}, {0, 10}}, Style::strong);
    doc.erase({{0, 7}, {0, 9}});
    REQUIRE(doc[0].spans.size() == 1);
    CHECK(doc[0].spans[0].begin == 6);
    CHECK(doc[0].spans[0].end == 8);
    doc.erase({{0, 5}, {0, 9}});
    CHECK(doc[0].spans.empty());
}

TEST_CASE("unstyle removes a style from a range, splitting a span around it") {
    Document doc{"abcdef"};
    doc.style({{0, 0}, {0, 6}}, Style::emphasis);
    doc.unstyle({{0, 2}, {0, 4}}, Style::emphasis);
    REQUIRE(doc[0].spans.size() == 2);
    CHECK(doc[0].spans[0].end == 2);
    CHECK(doc[0].spans[1].begin == 4);
}

TEST_CASE("undo and redo: typing is one step until a break") {
    Document doc{"x"};
    doc.insert({0, 1}, "a");
    doc.insert({0, 2}, "b");
    doc.insert({0, 3}, "c");
    doc.break_undo_group();
    doc.insert({0, 4}, "\nnew line");
    CHECK(doc.text() == "xabc\nnew line");
    CHECK(doc.undo());
    CHECK(doc.text() == "xabc");
    CHECK(doc.undo());
    CHECK(doc.text() == "x");
    CHECK_FALSE(doc.undo());
    CHECK(doc.redo());
    CHECK(doc.text() == "xabc");
    doc.insert({0, 0}, "!");          // a new edit drops what could be redone
    CHECK_FALSE(doc.redo());
}

TEST_CASE("undo restores styles and block kinds too") {
    Document doc{"title"};
    doc.set_kind(0, BlockKind::heading, 1);
    doc.break_undo_group();
    doc.style({{0, 0}, {0, 5}}, Style::emphasis);
    CHECK(doc.undo());
    CHECK(doc[0].spans.empty());
    CHECK(doc[0].kind == BlockKind::heading);
    CHECK(doc.undo());
    CHECK(doc[0].kind == BlockKind::paragraph);
}

TEST_CASE("thousands of random edits agree with a string, and undo all the way back") {
    std::mt19937 rng(42);
    const std::string original = "line one\nline two\n\nline four\nend";
    Document doc{original};
    std::string ref = original;
    const char* pieces[] = {"x", "hello", "\n", "a\nb", "\n\n", "", "tab\there"};
    for (int step = 0; step < 4000; ++step) {
        if (step % 7 == 0) doc.break_undo_group();
        if (rng() % 3 != 0 || ref.empty()) {
            const std::size_t at = rng() % (ref.size() + 1);
            const std::string piece = pieces[rng() % std::size(pieces)];
            doc.insert(doc.position_at(at), piece);
            ref.insert(at, piece);
        } else {
            const std::size_t at = rng() % ref.size();
            const std::size_t n = std::min<std::size_t>(1 + rng() % 12, ref.size() - at);
            doc.erase({doc.position_at(at), doc.position_at(at + n)});
            ref.erase(at, n);
        }
        if (step % 500 == 0) REQUIRE(doc.text() == ref);
    }
    REQUIRE(doc.text() == ref);
    CHECK(doc.bytes() == ref.size());
    while (doc.undo()) {}
    CHECK(doc.text() == original);
}

TEST_CASE("assign replaces everything as one edit: watchers hear it, and undo brings the old back") {
    Document doc{"old\ntext"};
    std::vector<Change> seen;
    auto c = doc.on_change().connect([&](const Change& ch) { seen.push_back(ch); });
    doc.assign(Document{std::vector<Block>{{.text = "Title", .kind = BlockKind::heading, .level = 1}, {.text = "body"}}});
    CHECK(doc.text() == "Title\nbody");
    CHECK(doc[0].kind == BlockKind::heading);
    REQUIRE(seen.size() == 1);
    CHECK(seen[0] == Change{0, 2, 2});
    CHECK(doc.undo());
    CHECK(doc.text() == "old\ntext");
}

#include <prism/core/derived.hpp>

TEST_CASE("reset loads new text with no undo back to the old one") {
    Document doc{"old"};
    doc.insert({0, 3}, "!");
    doc.reset(Document{"a new file"});
    CHECK(doc.text() == "a new file");
    CHECK_FALSE(doc.can_undo());
}

TEST_CASE("a Derived reading a document follows it, with no list") {
    Document doc{"one two"};
    prism::core::Derived<std::size_t> length{[&] { return doc.text().size(); }};
    CHECK(length.get() == 7);
    doc.insert({0, 7}, " three");
    CHECK(length.get() == 13);
}

TEST_CASE("styling, unstyling and changing a kind keep the number of blocks") {
    Document doc{"one\ntwo\nthree"};
    doc.style({{1, 0}, {2, 2}}, Style::strong);
    CHECK(doc.size() == 3);
    doc.unstyle({{1, 1}, {1, 2}}, Style::strong);
    CHECK(doc.size() == 3);
    doc.set_kind(0, BlockKind::heading, 1);
    CHECK(doc.size() == 3);
    CHECK(doc.text() == "one\ntwo\nthree");
}

// A peer's edit (a CRDT delta replayed onto this document): the same edit as replace, but it
// records nothing to undo, and it drops the history it would replay into.

TEST_CASE("replace_from_peer changes the text as replace does") {
    Document edited{"one\ntwo"};
    edited.replace({{0, 0}, {0, 3}}, "ONE");
    Document from_peer{"one\ntwo"};
    CHECK(from_peer.replace_from_peer({{0, 0}, {0, 3}}, "ONE") == Position{0, 3});
    CHECK(from_peer.text() == edited.text());
    CHECK(from_peer.text() == "ONE\ntwo");

    Document multiline{"a\nb\nc"};
    multiline.replace_from_peer({{0, 0}, {1, 1}}, "x\ny");
    CHECK(multiline.text() == "x\ny\nc");
}

TEST_CASE("replace_from_peer drops the undo and redo history") {
    Document doc{"line"};
    doc.insert({0, 4}, "!");
    doc.break_undo_group();
    doc.insert({0, 5}, "?");
    REQUIRE(doc.undo());          // the "?" goes; can_undo and can_redo are both true now
    REQUIRE(doc.can_undo());
    REQUIRE(doc.can_redo());

    doc.replace_from_peer({{0, 0}, {0, 4}}, "LINE");

    CHECK(doc.text() == "LINE!");
    CHECK_FALSE(doc.can_undo());
    CHECK_FALSE(doc.can_redo());
}

TEST_CASE("replace_from_peer reports its change once") {
    Document doc{"one\ntwo"};
    int changes = 0;
    prism::core::Connection watching = doc.on_change().connect([&changes](const Change&) { ++changes; });

    doc.replace_from_peer({{0, 3}, {0, 3}}, "\nnew");

    CHECK(changes == 1);
    CHECK(doc.text() == "one\nnew\ntwo");
}

// A peer's formatting, in a rich text: the block's spans, kind, level and info replaced, the text
// untouched, no undo step recorded, and one Change for that block.

TEST_CASE("format_from_peer takes a peer's spans and kind, and records no step") {
    Document doc{"hello\nworld"};
    doc.insert({1, 5}, "!");   // a local step, which must stay
    Change reported{};
    int changes = 0;
    {
        prism::core::Connection watching =
            doc.on_change().connect([&](const Change& change) { reported = change; ++changes; });
        doc.format_from_peer(0, {Span{0, 5, Style::strong, ""}}, BlockKind::heading, 2);
    }

    CHECK(changes == 1);
    CHECK(reported == Change{0, 1, 1});
    CHECK(doc[0].spans.size() == 1);
    CHECK(doc[0].spans[0] == Span{0, 5, Style::strong, ""});
    CHECK(doc[0].kind == BlockKind::heading);
    CHECK(doc[0].level == 2);
    CHECK(doc[0].info.empty());
    CHECK(doc.text() == "hello\nworld!");

    CHECK(doc.can_undo());   // the local step is still there, and still undoes
    CHECK(doc.undo());
    CHECK(doc.text() == "hello\nworld");
}

// A document whose history lives elsewhere: a text bound to a crdt::Doc keeps its steps in the
// shared text, so undo and redo go through a delegate and the local stack stays empty.

TEST_CASE("a history delegate takes undo, redo and can_undo over") {
    Document doc{"kept"};
    bool undoable = false;   // the delegate's history, as a stand-in for a real one
    int undos = 0, redos = 0, breaks = 0;
    doc.set_history(History{
        .undo = [&] { ++undos; return undoable; },
        .redo = [&] { ++redos; return true; },
        .can_undo = [&] { return undoable; },
        .can_redo = [&] { return undos > 0; },
        .break_group = [&] { ++breaks; },
    });

    CHECK_FALSE(doc.can_undo());
    undoable = true;
    CHECK(doc.can_undo());
    CHECK(doc.undo());
    CHECK(undos == 1);
    CHECK(doc.can_redo());
    CHECK(doc.redo());
    CHECK(redos == 1);

    doc.break_undo_group();
    CHECK(breaks == 1);
}

TEST_CASE("a history delegate keeps the local stack empty, and a peer's edit leaves it alone") {
    Document doc{"kept"};
    bool undoable = false;
    doc.set_history(History{
        .undo = [&] { return undoable; },
        .redo = [&] { return false; },
        .can_undo = [&] { return undoable; },
        .can_redo = [&] { return false; },
        .break_group = [] {},
    });

    doc.insert({0, 4}, "!");   // no local step: the delegate's history is the only one
    REQUIRE(doc.text() == "kept!");
    undoable = true;
    doc.replace_from_peer({{0, 0}, {0, 4}}, "PEER");
    CHECK(doc.text() == "PEER!");
    CHECK(doc.can_undo());                       // the shared history survives the peer's edit
    CHECK(doc.replayed_at() == Position{0, 4});  // the caret goes to the end of what arrived

    doc.format_from_peer(0, {Span{0, 4, Style::strong, ""}}, BlockKind::heading, 1);
    CHECK(doc.can_undo());
    CHECK(doc[0].kind == BlockKind::heading);

    doc.set_history({});
    CHECK_FALSE(doc.can_undo());   // nothing was recorded locally while the delegate was in

    doc.insert({0, 0}, "<");
    CHECK(doc.can_undo());
    CHECK(doc.undo());
    CHECK(doc.text() == "PEER!");
}

namespace {
std::vector<AnsiLine> numbered(int from, int to) {
    std::vector<AnsiLine> out;
    for (int i = from; i < to; ++i) out.push_back({std::to_string(i), {}});
    return out;
}
} // namespace

TEST_CASE("append adds blocks with their spans and no undo step") {
    Document doc{"typed"};
    doc.insert({0, 5}, "!");
    doc.append({{"red", {Span{0, 3, Style::ansi_red}}}, {"plain", {}}});
    REQUIRE(doc.size() == 3);
    CHECK(doc[1].text == "red");
    CHECK(doc[1].spans == std::vector<Span>{Span{0, 3, Style::ansi_red}});
    CHECK(doc.undo());   // the typed "!" is still undoable, the append is not a step
    CHECK(doc.text() == "typed\nred\nplain");
    CHECK_FALSE(doc.can_undo());
}

namespace {
Document emptied_with_history() {   // one empty block, both stacks holding steps on block 0
    Document doc;
    doc.insert({0, 0}, "x");
    doc.break_undo_group();
    doc.erase({{0, 0}, {0, 1}});
    doc.break_undo_group();
    doc.insert({0, 0}, "abc");
    doc.break_undo_group();
    doc.undo();
    return doc;
}
} // namespace

TEST_CASE("append into an empty document replaces its empty block and drops the stale history") {
    Document doc = emptied_with_history();
    REQUIRE(doc.can_undo());
    REQUIRE(doc.can_redo());
    doc.append(numbered(0, 2));
    CHECK(doc.size() == 2);
    CHECK(doc.text() == "0\n1");
    CHECK_FALSE(doc.can_undo());
    CHECK_FALSE(doc.can_redo());
    doc.undo();
    doc.redo();
    CHECK(doc.text() == "0\n1");
}

TEST_CASE("append drops from the top past max_lines") {
    Document doc;
    for (int i = 0; i < 20000; i += 100) doc.append(numbered(i, i + 100), 5000);
    CHECK(doc.size() == 5000);
    CHECK(doc[0].text == "15000");
    CHECK(doc[4999].text == "19999");
    doc.append(numbered(0, 9000), 5000);   // a batch bigger than the cap keeps its last lines
    CHECK(doc.size() == 5000);
    CHECK(doc[0].text == "4000");
}

TEST_CASE("append reports the append and then the drop") {
    Document doc{"a\nb"};
    std::vector<Change> seen;
    auto c = doc.on_change().connect([&](const Change& ch) { seen.push_back(ch); });
    doc.append(numbered(0, 3), 4);
    CHECK(seen == std::vector<Change>{{2, 0, 3}, {0, 1, 0}});
}

TEST_CASE("clear empties, and drops the local history") {
    Document doc{"a\nb"};
    doc.insert({0, 1}, "x");
    doc.break_undo_group();
    doc.insert({0, 2}, "y");
    doc.undo();
    REQUIRE(doc.can_undo());
    REQUIRE(doc.can_redo());
    doc.clear();
    CHECK(doc.size() == 1);
    CHECK(doc.text().empty());
    CHECK_FALSE(doc.can_undo());
    CHECK_FALSE(doc.can_redo());
}

TEST_CASE("a dropping append clears the local undo and redo") {
    Document doc{"a"};
    doc.insert({0, 1}, "x");
    doc.break_undo_group();
    doc.insert({0, 2}, "y");
    doc.undo();
    REQUIRE(doc.can_undo());
    REQUIRE(doc.can_redo());
    doc.append(numbered(0, 5), 3);
    CHECK_FALSE(doc.can_undo());
    CHECK_FALSE(doc.can_redo());
}

TEST_CASE("a dropping append leaves a delegated history alone") {
    Document doc{"a"};
    doc.set_history(History{
        .undo = [] { return true; }, .redo = [] { return true; },
        .can_undo = [] { return true; }, .can_redo = [] { return true; },
        .break_group = [] {},
    });
    doc.append(numbered(0, 5), 3);
    CHECK(doc.size() == 3);
    CHECK(doc.can_undo());
    CHECK(doc.can_redo());
}

TEST_CASE("a peer's format after an append that dropped the history leaves nothing to redo") {
    Document doc{"hello"};
    doc.insert({0, 5}, "!");
    REQUIRE(doc.undo());
    REQUIRE(doc.can_redo());
    doc.append({{"one", {}}, {"two", {}}, {"three", {}}}, 2);
    doc.format_from_peer(0, {Span{0, 4, Style::strong, ""}}, BlockKind::heading, 1);
    CHECK_FALSE(doc.can_redo());
    CHECK_FALSE(doc.redo());
    CHECK_FALSE(doc.can_undo());
    CHECK(doc.text() == "two\nthree");
}

namespace {
std::string lines(std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) s += (i ? "\nl" : "l") + std::to_string(i);
    return s;
}
PhantomLine removed_at(std::size_t block) { return {block, PhantomKind::removed, {"gone"}, 7}; }
}

TEST_CASE("set_phantom_lines stores them, and an equal set is a no-op") {
    Document doc{lines(5)};
    int redraws = 0;
    auto c = doc.on_marks_change().connect([&] { ++redraws; });
    const std::vector<PhantomLine> phantoms{removed_at(2), {2, PhantomKind::header, {"a", "b"}, 9}};
    doc.set_phantom_lines(phantoms);
    CHECK(doc.phantom_lines() == phantoms);
    CHECK(redraws == 1);
    doc.set_phantom_lines(phantoms);
    CHECK(redraws == 1);
}

TEST_CASE("test_phantoms_follow_edits") {
    Document doc{lines(6)};
    doc.set_phantom_lines({removed_at(3)});
    doc.insert({1, 0}, "new\n");
    CHECK(doc.phantom_lines()[0].block == 4);
    doc.insert({4, 1}, "typed");
    CHECK(doc.phantom_lines()[0].block == 4);
}

TEST_CASE("deleting a phantom's block moves it to the block that took its place") {
    Document doc{lines(6)};
    doc.set_phantom_lines({removed_at(3)});
    doc.erase({{3, 0}, {4, 0}});
    CHECK(doc.phantom_lines()[0].block == 3);
    CHECK(doc[3].text == "l4");
}

TEST_CASE("test_phantom_after_last_block") {
    Document doc{lines(3)};
    doc.set_phantom_lines({removed_at(doc.size())});
    doc.append({{"x", {}}, {"y", {}}});
    CHECK(doc.phantom_lines()[0].block == doc.size());
    doc.insert({doc.size() - 1, 1}, "\nz");
    CHECK(doc.phantom_lines()[0].block == doc.size());
}

TEST_CASE("an edit below every margin text leaves the marks alone") {
    Document doc{lines(6)};
    doc.set_margin_texts({{3, 1, "me", ""}});
    int redraws = 0;
    auto c = doc.on_marks_change().connect([&] { ++redraws; });
    doc.insert({5, 0}, "new\n");   // two lines where one was, below the text: it stays where it is
    CHECK(doc.margin_texts()[0].first == 3);
    CHECK(redraws == 0);
    doc.insert({0, 0}, "top\n");   // one above it: it moves down
    CHECK(doc.margin_texts()[0].first == 4);
    CHECK(redraws == 1);
}

TEST_CASE("folds that meet become one, and those outside the text go") {
    Document d{"0\n1\n2\n3\n4\n5\n6\n7\n8\n9"};
    d.set_folds({{5, 2, "b"}, {1, 2, "a"}, {3, 1}, {8, 50}, {40, 2}, {7, 0}});
    CHECK(d.folds() == std::vector<Fold>{{1, 3}, {5, 2, "b"}, {8, 2}});
    CHECK(d.fold_at(0) == nullptr);
    CHECK(d.fold_at(3)->first == 1);
    CHECK(d.fold_at(4) == nullptr);
    CHECK(d.shown_after(0) == 4);
    CHECK(d.shown_before(4) == 0);
    CHECK_FALSE(d.shown_after(7));
    int changes = 0;
    auto c = d.on_folds_change().connect([&] { ++changes; });
    d.open_fold(6);
    d.open_fold(6);
    CHECK(changes == 1);
    CHECK(d.folds().size() == 2);
}

TEST_CASE("changed words move with their line, and go when it is edited") {
    Document d{"a\nb\nc"};
    d.set_changed_words({{{2, 0}, {2, 1}}, {{1, 0}, {1, 1}}});
    d.insert({0, 0}, "new\n");
    REQUIRE(d.changed_words().size() == 2);
    CHECK(d.changed_words()[0] == Range{{2, 0}, {2, 1}});
    d.insert({2, 0}, "x");
    CHECK(d.changed_words() == std::vector<Range>{{{3, 0}, {3, 1}}});
}

TEST_CASE("a split block leaves the space after it to its last part, and a new kind drops it") {
    Document doc{std::vector<Block>{{.text = "one two", .kind = BlockKind::code, .space_after = true}, {.text = "after"}}};
    doc.insert({0, 3}, "\n");
    CHECK_FALSE(doc[0].space_after);
    CHECK(doc[1].space_after);
    doc.erase({{0, 3}, {1, 0}});
    CHECK(doc[0].space_after);
    doc.set_kind(0, BlockKind::paragraph);
    CHECK_FALSE(doc[0].space_after);
}

namespace {
std::vector<Section> code_sections(std::string_view text) {
    Document d{text};
    d.set_sections_by_indent(true);
    return d.sections();
}
} // namespace

TEST_CASE("sections by indent: one under each line whose next is further in, without the blank lines after it") {
    CHECK(code_sections("a\nb\nc").empty());
    CHECK(code_sections("") == std::vector<Section>{});
    CHECK(code_sections("def f():\n    if x:\n        y\n\n    z\n\n\ndef g():\n    w\n") ==
          std::vector<Section>{{0, 4}, {1, 1}, {7, 1}});
    CHECK(code_sections("int f() {\n\tif (x)\n\t    y;\n  \n}\n") == std::vector<Section>{{0, 2}, {1, 1}});
}

TEST_CASE("a tab is as far in as the document's indent says, so a line indented with spaces is under it") {
    CHECK(code_sections("\tvoid f() {\n        body\n}") == std::vector<Section>{{0, 1}});
}

TEST_CASE("a brace left open holds the lines as far in as it, up to the one that ends it") {
    CHECK(code_sections("class A {\npublic:\n  int x;\nprivate:\n  int y;\n};\nint z;") ==
          std::vector<Section>{{0, 4}, {1, 1}, {3, 1}});
    CHECK(code_sections("namespace a {   // one\nnamespace b {\nint x;\n}\nint y;\n} // namespace a\nint z;") ==
          std::vector<Section>{{0, 4}, {1, 1}});
    CHECK(code_sections("namespace a { namespace b {\nint x;\n}}\nint z;") == std::vector<Section>{{0, 1}});
    CHECK(code_sections("if (a) {\nb;\n} else {\nc;\n}") == std::vector<Section>{{0, 1}, {2, 1}});
    CHECK(code_sections("call([] {\n  x;\n});\ny;") == std::vector<Section>{{0, 1}});
    CHECK(code_sections("puts(\"{\");\na;\nb;").empty());                // in a text
    CHECK(code_sections("f {\n  a;\nb;\nc;") == std::vector<Section>{{0, 1}});   // never ended: by the indent
    Document d{"a\nb\n}"};
    d.set_sections_by_indent(true);
    d.insert({0, 1}, " {");
    CHECK(d.sections() == std::vector<Section>{{0, 1}});
}

TEST_CASE("a closed section hides its lines, and one inside it stays closed when it opens") {
    Document d{"def f():\n    if x:\n        y\n    z\nend"};
    d.set_sections_by_indent(true);
    CHECK(d.close_section(2));   // the innermost
    CHECK(d.folds() == std::vector<Fold>{{2, 1, "", true}});
    CHECK(d.close_section(2));   // the next around it
    CHECK(d.folds() == std::vector<Fold>{{1, 3, "", true}});
    CHECK_FALSE(d.close_section(4));
    d.toggle_section(0);
    CHECK(d.folds() == std::vector<Fold>{{2, 1, "", true}});
    CHECK(d.open_section(1));
    CHECK_FALSE(d.open_section(1));
    CHECK(d.folds().empty());
    d.close_sections();
    d.open_fold(2);   // a jump into it: all those around open
    CHECK(d.folds().empty());
    d.close_sections();
    CHECK(d.shown_after(0) == 4);
    d.open_sections();
    CHECK(d.folds().empty());
}

TEST_CASE("sections follow the edits: a closed one stays closed, one edited inside opens") {
    Document d{"a\n  b\nc\n  d\n  e\nf"};
    d.set_sections_by_indent(true);
    d.toggle_section(2);
    d.insert({0, 1}, "!\n  new");
    CHECK(d.sections() == std::vector<Section>{{0, 2}, {3, 2, true}});
    CHECK(d.folds() == std::vector<Fold>{{4, 2, "", true}});
    d.insert({3, 1}, "c");   // its first line alone
    CHECK(d.sections()[1].closed);
    d.insert({4, 3}, "\n  dd");
    CHECK(d.sections() == std::vector<Section>{{0, 2}, {3, 3}});
    CHECK(d.folds().empty());
    d.toggle_section(3);
    d.erase({{2, 0}, {5, 0}});   // over its first line
    CHECK(d.folds().empty());
    d.undo();
    CHECK(d.sections() == std::vector<Section>{{0, 2}, {3, 3}});
}

TEST_CASE("given sections: those that hide nothing go, and a new text keeps open what reads the same") {
    Document d{"More\n1\n2\nLess\n3"};
    d.set_sections({{3, 9, true}, {0, 2, true}, {4, 1, true}, {1, 0, true}, {40, 1, true}});
    CHECK(d.sections() == std::vector<Section>{{0, 2, true}, {3, 1, true}});
    d.toggle_section(0);
    Document again{"new\nMore\n1\n2\nLess\n3"};
    again.set_sections({{1, 2, true}, {4, 1, true}});
    d.assign(std::move(again));
    CHECK(d.sections() == std::vector<Section>{{1, 2}, {4, 1, true}});
    CHECK(d.folds() == std::vector<Fold>{{5, 1, "", true}});
}

TEST_CASE("folds given and closed sections live together") {
    Document d{"a\n  b\nc\nd\ne"};
    d.set_sections_by_indent(true);
    d.set_folds({{3, 1, "one"}});
    d.toggle_section(0);
    CHECK(d.folds() == std::vector<Fold>{{1, 1, "", true}, {3, 1, "one"}});
    d.toggle_section(0);
    CHECK(d.folds() == std::vector<Fold>{{3, 1, "one"}});
}

TEST_CASE("sections by indent after edits are those of the text read anew") {
    Document d{"a\n  b\n    c\n\nd\n  e\nf"};
    d.set_sections_by_indent(true);
    const auto anew = [&] { return code_sections(d.text()); };
    const auto check = [&] { CHECK(d.sections() == anew()); };
    d.insert({1, 3}, "bb");
    check();
    d.insert({1, 0}, "    ");   // b as far in as c, then further
    check();
    d.insert({3, 0}, "x");      // the blank line is one no more
    check();
    d.erase({{3, 0}, {3, 1}});
    check();
    d.insert({5, 3}, "\n    ee\n");
    check();
    d.erase({{0, 0}, {2, 0}});
    check();
    d.undo();
    check();
    d.append({{"  g", {}}, {"    h", {}}});
    check();
}

TEST_CASE("edits made together undo as one step, and the carets come back with them") {
    Document doc(std::string("one\ntwo\nthree"));
    const auto type = [&](std::vector<Range> before, std::string_view s, std::vector<Range> after) {
        doc.together(std::move(before), [&] {
            doc.insert({2, 0}, s);
            doc.insert({0, 0}, s);
            return after;
        });
    };
    const std::vector<Range> start{{{2, 0}, {2, 0}}, {{0, 0}, {0, 0}}}, end{{{2, 2}, {2, 2}}, {{0, 2}, {0, 2}}};
    type(start, "x", {});
    type({}, "y", end);          // no break between: the same step
    doc.break_undo_group();
    doc.insert({1, 0}, "z");
    CHECK(doc.text() == "yxone\nztwo\nyxthree");
    REQUIRE(doc.undo());
    CHECK(doc.replayed_carets().empty());
    REQUIRE(doc.undo());
    CHECK(doc.text() == "one\ntwo\nthree");
    CHECK(doc.replayed_carets() == start);
    CHECK_FALSE(doc.can_undo());
    REQUIRE(doc.redo());
    CHECK(doc.text() == "yxone\ntwo\nyxthree");
    CHECK(doc.replayed_carets() == end);
    REQUIRE(doc.undo());
    CHECK(doc.text() == "one\ntwo\nthree");
}

TEST_CASE("a break asked for in the middle of edits made together waits for their end") {
    Document doc(std::string("a\nb\nc"));
    doc.insert({1, 1}, "1");
    doc.together({}, [&] {
        doc.break_undo_group();   // before the first edit: from what was typed before
        doc.insert({2, 1}, " ");
        doc.break_undo_group();
        doc.insert({0, 1}, " ");
        doc.break_undo_group();
        return std::vector<Range>{};
    });
    doc.insert({0, 2}, "2");
    REQUIRE(doc.undo());
    CHECK(doc.text() == "a \nb1\nc ");
    REQUIRE(doc.undo());
    CHECK(doc.text() == "a\nb1\nc");
}
