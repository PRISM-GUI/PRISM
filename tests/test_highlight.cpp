// text::Highlighter and the built-in languages: a line's spans from the state the line before
// ended in (a comment or a string still open), as VS Code's tokenizer does.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/highlight.hpp>

#include <string>
#include <vector>

using namespace prism::text;

namespace {
struct Result {
    std::vector<Span> spans;
    Highlighter::State after;
};
Result run(const Highlighter& h, std::string_view line, Highlighter::State before = 0) {
    Result r;
    r.after = h.highlight(line, before, r.spans);
    return r;
}
// The style of the text at `byte`, or nullopt if none covers it.
std::optional<Style> at(const Result& r, std::size_t byte) {
    for (const auto& s : r.spans)
        if (s.begin <= byte && byte < s.end) return s.style;
    return std::nullopt;
}
} // namespace

TEST_CASE("C++: keywords, types, strings, numbers, comments, preprocessor, calls") {
    const auto& cpp = language("cpp");
    auto r = run(cpp, "if (x) return std::max(42, 0x1F); // done");
    CHECK(at(r, 0) == Style::keyword);          // if
    CHECK(at(r, 4) == std::nullopt);            // x
    CHECK(at(r, 7) == Style::keyword);          // return
    CHECK(at(r, 19) == Style::function);        // max(
    CHECK(at(r, 23) == Style::number);          // 42
    CHECK(at(r, 27) == Style::number);          // 0x1F
    CHECK(at(r, 34) == Style::comment);
    CHECK(at(run(cpp, "int n = 0;"), 0) == Style::type);
    CHECK(at(run(cpp, R"(auto s = "a \" b";)"), 12) == Style::string);   // an escaped quote stays inside
    CHECK(at(run(cpp, "#include <vector>"), 3) == Style::preprocessor);
    CHECK(at(run(cpp, "    #pragma once"), 6) == Style::preprocessor);
}

TEST_CASE("a block comment carries over to the next lines, and ends where it closes") {
    const auto& cpp = language("cpp");
    auto open = run(cpp, "int x; /* starts");
    CHECK(at(open, 10) == Style::comment);
    CHECK(open.after != 0);
    auto inside = run(cpp, "still comment", open.after);
    CHECK(at(inside, 3) == Style::comment);
    CHECK(inside.after == open.after);
    auto close = run(cpp, "end */ int y;", inside.after);
    CHECK(at(close, 1) == Style::comment);
    CHECK(at(close, 7) == Style::type);
    CHECK(close.after == 0);
}

TEST_CASE("Python: # comments, triple-quoted strings over several lines, def and call") {
    const auto& py = language("python");
    auto r = run(py, "def f(x):  # note");
    CHECK(at(r, 0) == Style::keyword);
    CHECK(at(r, 4) == Style::function);
    CHECK(at(r, 12) == Style::comment);
    auto doc = run(py, R"(s = """first)");
    CHECK(at(doc, 6) == Style::string);
    auto more = run(py, R"(last""" + 1)", doc.after);
    CHECK(at(more, 0) == Style::string);
    CHECK(at(more, 10) == Style::number);
    CHECK(more.after == 0);
}

TEST_CASE("SQL keywords are found in any case; -- starts a comment") {
    const auto& sql = language("sql");
    auto r = run(sql, "select count(*) FROM trips -- all");
    CHECK(at(r, 0) == Style::keyword);
    CHECK(at(r, 16) == Style::keyword);
    CHECK(at(r, 28) == Style::comment);
}

TEST_CASE("JSON: keys, strings, numbers and literals; TOML: sections, keys, comments") {
    const auto& json = language("json");
    auto j = run(json, R"(  "name": "prism", "n": -1.5e3, "ok": true)");
    CHECK(at(j, 3) == Style::type);       // a key
    CHECK(at(j, 12) == Style::string);    // a value
    CHECK(at(j, 25) == Style::number);
    CHECK(at(j, 39) == Style::keyword);
    const auto& toml = language("toml");
    CHECK(at(run(toml, "[window]"), 2) == Style::type);
    auto kv = run(toml, R"(width = 800  # px)");
    CHECK(at(kv, 1) == Style::function);
    CHECK(at(kv, 9) == Style::number);
    CHECK(at(kv, 14) == Style::comment);
}

TEST_CASE("a diff colours each line by what it is") {
    const auto& diff = language("diff");
    CHECK(language("patch").name == "diff");
    CHECK(at(run(diff, "diff --git a/x b/x"), 3) == Style::comment);
    CHECK(at(run(diff, "index 1234..5678 100644"), 3) == Style::comment);
    CHECK(at(run(diff, "--- a/x"), 3) == Style::comment);
    CHECK(at(run(diff, "+++ b/x"), 3) == Style::comment);
    CHECK(at(run(diff, "@@ -1,2 +1,2 @@ int main()"), 20) == Style::preprocessor);
    const auto removed = run(diff, "-old // not a comment here");
    CHECK(at(removed, 0) == Style::removed_line);
    CHECK(at(removed, 10) == Style::removed_line);   // the whole line, no token rules
    CHECK(at(run(diff, "+new"), 2) == Style::inserted);
    CHECK(run(diff, " same").spans.empty());
}

TEST_CASE("an unknown language highlights nothing") {
    CHECK(run(language("klingon"), "int x; // y").spans.empty());
    CHECK(language("c++").name == "cpp");     // common aliases
    CHECK(language("py").name == "python");
}

TEST_CASE("highlighter() falls back to the built-in language without a lookup") {
    CHECK(highlighter("cpp") == &language("cpp"));
    CHECK(highlighter("klingon") == &language("klingon"));
}

TEST_CASE("a lookup's highlighter wins over the built-in one") {
    static const Language sentinel;
    set_highlighter_lookup([](std::string_view name) -> const Highlighter* {
        return name == "cpp" ? &sentinel : nullptr;
    });
    CHECK(highlighter("cpp") == &sentinel);
    CHECK(highlighter("python") == &language("python"));
    set_highlighter_lookup(nullptr);
}

TEST_CASE("shell: options, variables, pipes, joints and redirections") {
    const auto& sh = language("bash");
    const std::string line = "ls -la --color=auto $HOME ${X:-1} $? | grep a-b && echo ok >> out 2>&1 || cat <in # done";
    const auto r = run(sh, line);
    const auto style_of = [&](std::string_view word, std::size_t from = 0) { return at(r, line.find(word, from)); };
    CHECK(style_of("ls") == std::nullopt);
    CHECK(style_of("-la") == Style::preprocessor);
    CHECK(style_of("--color") == Style::preprocessor);
    CHECK(style_of("auto") == std::nullopt);                     // the option's value
    CHECK(style_of("$HOME") == Style::variable);
    CHECK(style_of("${X") == Style::variable);
    CHECK(at(r, line.find("1}")) == Style::variable);            // inside ${...}
    CHECK(style_of("$?") == Style::variable);
    CHECK(style_of("| grep") == Style::operator_);
    CHECK(style_of("-b") == std::nullopt);                        // inside a word: not an option
    CHECK(style_of("&&") == Style::operator_);
    CHECK(style_of("echo") == Style::keyword);
    CHECK(style_of(">>") == Style::operator_);
    CHECK(style_of("2>&1") == Style::operator_);
    CHECK(at(r, line.find("2>&1") + 3) == Style::operator_);     // the 1
    CHECK(style_of("||") == Style::operator_);
    CHECK(style_of("<in") == Style::operator_);
    CHECK(style_of("# done") == Style::comment);
    CHECK(at(run(sh, "echo $#"), 5) == Style::variable);         // not a comment
    CHECK(at(run(sh, "x=a2>b"), 3) == std::nullopt);              // a digit in a word is no descriptor
}
