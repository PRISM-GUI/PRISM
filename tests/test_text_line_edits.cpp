#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/layout.hpp>
#include <prism/text/line_edits.hpp>

#include <string>

using namespace prism;
using namespace prism::text;

namespace {
const CommentMarks hash{.line = "#"};
const CommentMarks html{.open = "<!--", .close = "-->"};

std::string edited(std::string text, Selection s, LineEdit what, const CommentMarks& marks = {}) {
    Document doc(std::move(text));
    edit_lines(doc, s, what, marks);
    return doc.text();
}
Selection at(std::size_t line, std::size_t byte = 0) { return {{line, byte}, {line, byte}}; }
}

TEST_CASE("comments go at the lines' common column, and off again") {
    const std::string code = "  if x:\n\n    y";
    const Selection all{{0, 0}, {2, 5}};
    const std::string commented = edited(code, all, LineEdit::comment, hash);
    CHECK(commented == "  # if x:\n\n  #   y");
    CHECK(edited(commented, all, LineEdit::comment, hash) == code);
    CHECK(edited("#a\nb", {{0, 0}, {1, 1}}, LineEdit::comment, hash) == "# #a\n# b");   // one is not: all are put in
    CHECK(edited("a", at(0), LineEdit::comment) == "a");                                 // a language without comments
}

TEST_CASE("a language with no line comment gets one around the lines") {
    const Selection both{{0, 0}, {1, 6}};
    const std::string commented = edited("  <a>\n  </a>", both, LineEdit::comment, html);
    CHECK(commented == "  <!-- <a>\n  </a> -->");
    CHECK(edited(commented, both, LineEdit::comment, html) == "  <a>\n  </a>");
    CHECK(edited("<!---->", at(0), LineEdit::comment, html) == "");
    CHECK(edited("<!-->", at(0), LineEdit::comment, html) == "<!-- <!--> -->");
    Document doc(std::string("<a>"));
    const Selection after = edit_lines(doc, at(0, 1), LineEdit::comment, html);
    CHECK(after == at(0, 6));
    doc.undo();
    CHECK(doc.text() == "<a>");   // both marks in one step
}

TEST_CASE("lines move with the selection, and stay at the ends") {
    Document doc(std::string("a\nb\nc\nd"));
    const Selection middle{{1, 0}, {3, 0}};   // b and c: it stops before d
    const Selection down = edit_lines(doc, middle, LineEdit::move_down);
    CHECK(doc.text() == "a\nd\nb\nc");
    CHECK(down.anchor == Position{2, 0});
    CHECK(edit_lines(doc, {{2, 0}, {3, 1}}, LineEdit::move_down) == Selection{{2, 0}, {3, 1}});
    CHECK(edit_lines(doc, {{2, 0}, {3, 1}}, LineEdit::move_up) == Selection{{1, 0}, {2, 1}});
    CHECK(doc.text() == "a\nb\nc\nd");
    CHECK(edited("a\nb", at(0), LineEdit::move_up) == "a\nb");
}

TEST_CASE("duplicate selects the copy; remove takes the line's break with it") {
    Document doc(std::string("a\nb\nc"));
    CHECK(edit_lines(doc, at(1, 1), LineEdit::duplicate) == at(2, 1));
    CHECK(doc.text() == "a\nb\nb\nc");
    CHECK(edit_lines(doc, at(3, 1), LineEdit::remove) == at(2, 1));
    CHECK(doc.text() == "a\nb\nb");
    CHECK(edited("a\nb", at(0), LineEdit::remove) == "b");
    CHECK(edited("only", at(0, 2), LineEdit::remove) == "");
}

TEST_CASE("a closed section moves with its first line") {
    Document doc(std::string("x\ndef f():\n    1\n    2\ny"));
    doc.set_sections_by_indent(true);
    doc.close_sections();
    REQUIRE(doc.fold_at(2) != nullptr);
    edit_lines(doc, at(1), LineEdit::move_down);
    CHECK(doc.text() == "x\ny\ndef f():\n    1\n    2");
}

TEST_CASE("tab stops: a tab reaches the next one, wherever it starts") {
    const auto starts = [](std::string text, int tab) {
        Block b;
        b.text = std::move(text);
        LayoutStyle st{.family = render::FontRole::Mono, .wrap = false};
        st.tab = tab;
        const auto l = layout_block(b, {}, st);
        const float column = x_of(b, l.lines[0], 1, st);
        return std::pair{l.lines[0].runs.back().x, column};
    };
    const float column = starts("ab", 4).second;
    CHECK(starts("a\tb", 4).first == doctest::Approx(4 * column));
    CHECK(starts("abc\tb", 4).first == doctest::Approx(4 * column));
    CHECK(starts("abcd\tb", 4).first == doctest::Approx(8 * column));
    CHECK(starts("a\t\tb", 2).first == doctest::Approx(4 * column));
}

TEST_CASE("several selections: each group of lines is edited once, and all of them follow") {
    using All = std::vector<Selection>;
    Document doc(std::string("a\nb\nc\nd\ne"));
    // Two on one line and one on the next move as one; the last on its own.
    const All moved = edit_lines_each(doc, All{at(1, 0), at(1, 1), at(2, 1), at(4, 1)}, LineEdit::move_up);
    CHECK(doc.text() == "b\nc\na\ne\nd");
    CHECK(moved == All{at(0, 0), at(0, 1), at(1, 1), at(3, 1)});
    doc.undo();
    CHECK(doc.text() == "a\nb\nc\nd\ne");
    const All copied = edit_lines_each(doc, All{at(3, 1), at(0, 1)}, LineEdit::duplicate);   // in any order
    CHECK(doc.text() == "a\na\nb\nc\nd\nd\ne");
    CHECK(copied == All{at(5, 1), at(1, 1)});
    doc.undo();
    CHECK(edit_lines_each(doc, All{at(0), at(2)}, LineEdit::remove) == All{at(0), at(1)});
    CHECK(doc.text() == "b\nd\ne");
    doc.undo();
    CHECK(edit_lines_each(doc, All{at(0, 1), at(3, 0)}, LineEdit::comment, hash) == All{at(0, 3), at(3, 2)});
    CHECK(doc.text() == "# a\nb\nc\n# d\ne");
    doc.undo();
    CHECK(doc.text() == "a\nb\nc\nd\ne");
}
