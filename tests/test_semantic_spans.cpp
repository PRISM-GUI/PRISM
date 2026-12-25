// Document::set_semantic_spans: a language server's colours over the language's.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/editor.hpp>
#include <prism/text/highlight.hpp>

#include <string>
#include <variant>
#include <vector>

using namespace prism;
using namespace prism::text;

namespace {
struct Fixed : ui::TextMeasurer {
    float width(std::string_view s, float size, render::FontStyle) const override {
        return static_cast<float>(s.size()) * 10.f * size / 14.f;
    }
    float line_height(float size, render::FontStyle) const override { return 1.5f * size; }
};
const Fixed fixed;
ui::Theme make_theme() {
    ui::Theme t;
    t.measurer = &fixed;
    return t;
}
const ui::Theme theme = make_theme();
using Spans = std::vector<SemanticSpan>;

struct Rig {
    Document doc;
    Editor ed;
    explicit Rig(std::string_view text) : doc(text), ed(doc, {.view = {.family = render::FontRole::Mono, .wrap = false, .padding = 0}}) {
        doc.set_language("python");
        draw();
    }
    std::vector<render::TextCmd> draw() {
        render::DrawList dl;
        ed.view.draw(dl, {core::Width{400}, core::Height{210}}, theme);
        std::vector<render::TextCmd> out;
        for (const auto& c : dl.commands)
            if (auto* t = std::get_if<render::TextCmd>(&c)) out.push_back(*t);
        return out;
    }
    render::TextCmd drawn(std::string_view text) {
        for (const auto& t : draw())
            if (t.text == text) return t;
        FAIL("not drawn: " << text);
        return {};
    }
};
}

TEST_CASE("a semantic span's colour wins over the syntax's, whose italic stays") {
    Rig r{"def f(): # note"};
    const auto syntax = highlighted_spans(r.doc, 0);
    r.doc.set_semantic_spans({{0, 9, 15, Style::type}, {0, 4, 5, Style::number}});
    CHECK(r.drawn("f").color == theme.syntax_number);
    CHECK(r.drawn("def").color == theme.syntax_keyword);
    CHECK(r.drawn("# note").color == theme.syntax_type);
    CHECK(r.drawn("# note").font.italic);
    CHECK(highlighted_spans(r.doc, 0) == syntax);
    r.doc.set_semantic_spans({});
    CHECK(r.drawn("f").color == theme.syntax_function);
}

TEST_CASE("a property has a colour of its own, an argument is only italic") {
    Rig r{"def f(a): a.b"};
    r.doc.set_semantic_spans({{0, 6, 7, Style::parameter}, {0, 12, 13, Style::property}});
    CHECK(r.drawn("b").color == theme.syntax_property);
    CHECK_FALSE(r.drawn("b").font.italic);
    CHECK(r.drawn("a").font.italic);
    CHECK(r.drawn("a").color == theme.text);
}

TEST_CASE("semantic spans follow edits to the byte; one whose text is changed goes") {
    const Spans all{{0, 0, 3, Style::type}, {0, 4, 7, Style::type}, {1, 0, 5, Style::type}, {2, 0, 4, Style::type}};
    const auto after = [&](Range what, std::string_view with) {
        Document doc{"one two\nthree\nfour"};
        doc.set_semantic_spans(all);
        doc.replace(what, with);
        return doc.semantic_spans();
    };
    CHECK(after({{0, 4}, {0, 4}}, "x") == Spans{all[0], {0, 5, 8, Style::type}, all[2], all[3]});   // at its start
    CHECK(after({{0, 7}, {0, 7}}, "x") == all);                                                      // at its end
    CHECK(after({{0, 5}, {0, 5}}, "x") == Spans{all[0], all[2], all[3]});                           // within
    CHECK(after({{0, 3}, {0, 4}}, "\n\n") == Spans{all[0], {2, 0, 3, Style::type}, {3, 0, 5, Style::type}, {4, 0, 4, Style::type}});
    CHECK(after({{0, 7}, {2, 0}}, "") == Spans{all[0], all[1], {0, 7, 11, Style::type}});
    Document doc{"one two\nthree\nfour"};
    doc.set_semantic_spans(all);
    doc.replace({{0, 0}, {0, 0}}, "zero\n");
    doc.undo();
    CHECK(doc.semantic_spans() == all);
}

TEST_CASE("semantic spans meant for another text: past the line, within a letter, over lines that are not there") {
    Rig r{"é = 1"};
    r.doc.set_semantic_spans({{0, 1, 99, Style::type}, {0, 50, 60, Style::type}, {9, 0, 1, Style::type}, {0, 3, 2, Style::type}, {0, 0, 1, Style::hint}});
    CHECK(r.doc.semantic_spans().size() == 3);
    CHECK_FALSE(r.draw().empty());
}

TEST_CASE("semantic spans and inlay hints in one line: the hint stays muted, the name keeps its colour on both sides") {
    Rig r{"abcd"};
    r.doc.set_inlay_hints({{{0, 2}, "##"}});
    r.doc.set_semantic_spans({{0, 0, 4, Style::type}});
    CHECK(r.drawn("ab").color == theme.syntax_type);
    CHECK(r.drawn("##").color == theme.text_muted);
    CHECK(r.drawn("cd").color == theme.syntax_type);
}

TEST_CASE("the semantic spans of a long file lay out only the lines in sight, a letter typed only its own") {
    std::string text;
    Spans spans;
    for (std::size_t i = 0; i < 10000; ++i) {
        text += "name = other\n";
        spans.push_back({i, 0, 4, Style::type});
        spans.push_back({i, 7, 12, Style::function});
    }
    Rig r{text};
    auto before = r.ed.view.layouts_made();
    r.doc.set_semantic_spans(spans);
    CHECK(r.drawn("name").color == theme.syntax_type);
    CHECK(r.ed.view.layouts_made() - before <= 11);
    before = r.ed.view.layouts_made();
    r.draw();
    CHECK(r.ed.view.layouts_made() == before);
    r.doc.insert({3, 12}, "s");
    r.draw();
    CHECK(r.ed.view.layouts_made() - before == 1);
}
