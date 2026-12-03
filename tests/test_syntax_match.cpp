// text::syntax match_detail: one KDE rule matched at one column of a line.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <prism/text/syntax_match.hpp>

#include <string>
#include <vector>

using namespace prism::text::syntax;
using namespace prism::text::syntax::match_detail;

namespace {

Rule rule_of(RuleKind kind) {
    Rule r;
    r.kind = kind;
    return r;
}

Definition toy() {
    Definition d;
    d.name = "Toy";
    return d;
}

// Length of the match of `r` at `column`, or nullopt when it does not match there.
std::optional<std::size_t> length_at(const Rule& r, std::string_view line, std::size_t column,
                                     const Definition& def = toy(), const std::vector<std::string>& captures = {}) {
    const Compiled compiled;
    const auto m = match_rule(r, def, line, column, captures, compiled);
    if (!m) return std::nullopt;
    return m->length;
}

} // namespace

TEST_CASE("DetectChar matches its character at the column") {
    Rule r = rule_of(RuleKind::DetectChar);
    r.char0 = '"';
    CHECK(length_at(r, "ab\"c", 2) == 1);
    CHECK_FALSE(length_at(r, "ab\"c", 0).has_value());
}

TEST_CASE("Detect2Chars matches two characters in a row") {
    Rule r = rule_of(RuleKind::Detect2Chars);
    r.char0 = '/';
    r.char1 = '/';
    CHECK(length_at(r, "a//b", 1) == 2);
    CHECK_FALSE(length_at(r, "a/b/", 1).has_value());
}

TEST_CASE("AnyChar matches one character of its String") {
    Rule r = rule_of(RuleKind::AnyChar);
    r.string = "+-*";
    CHECK(length_at(r, "x+", 1) == 1);
    CHECK_FALSE(length_at(r, "x/", 1).has_value());
    CHECK_FALSE(length_at(r, "x", 1).has_value());
}

TEST_CASE("StringDetect matches its String, case-folded when insensitive") {
    Rule r = rule_of(RuleKind::StringDetect);
    r.string = "Hello";
    CHECK_FALSE(length_at(r, "say HELLO", 4).has_value());
    r.insensitive = true;
    CHECK(length_at(r, "say HELLO", 4) == 5);
}

TEST_CASE("WordDetect matches only a whole word") {
    Rule r = rule_of(RuleKind::WordDetect);
    r.string = "int";
    CHECK(length_at(r, "int x", 0) == 3);
    CHECK_FALSE(length_at(r, "integer", 0).has_value());
}

TEST_CASE("WordDetect passes a side when the word's own edge character is a delimiter") {
    Rule r = rule_of(RuleKind::WordDetect);
    r.string = "->";
    CHECK(length_at(r, "a->b", 1) == 2);
}

TEST_CASE("WordDetect word ends follow the definition's delimiters, less weak ones, plus additional ones") {
    Rule r = rule_of(RuleKind::WordDetect);
    r.string = "a";
    CHECK_FALSE(length_at(r, "a_b", 0).has_value());
    r.additional_delimiters = "_";
    CHECK(length_at(r, "a_b", 0) == 1);

    Rule weak = rule_of(RuleKind::WordDetect);
    weak.string = "int";
    weak.weak_delimiters = " ";
    CHECK_FALSE(length_at(weak, "int x", 0).has_value());
}

TEST_CASE("keyword matches words of its list and of the lists it includes") {
    Definition def = toy();
    def.keyword_lists["kw"] = {"if", "else"};
    def.keyword_lists["more"] = {"while"};
    def.list_includes["kw"] = {"more"};
    Rule r = rule_of(RuleKind::keyword);
    r.string = "kw";
    CHECK(length_at(r, "if (x)", 0, def) == 2);
    CHECK_FALSE(length_at(r, "elsewhere", 0, def).has_value());
    CHECK(length_at(r, "x while", 2, def) == 5);
}

TEST_CASE("keyword needs no boundary before it: the engine skips mid-word columns") {
    Definition def = toy();
    def.keyword_lists["kw"] = {"if"};
    Rule r = rule_of(RuleKind::keyword);
    r.string = "kw";
    CHECK(length_at(r, "#if", 1, def) == 2);
}

TEST_CASE("keyword respects the definition's case sensitivity") {
    Definition def = toy();
    def.keyword_lists["kw"] = {"else"};
    Rule r = rule_of(RuleKind::keyword);
    r.string = "kw";
    CHECK_FALSE(length_at(r, "ELSE x", 0, def).has_value());
    def.case_sensitive = false;
    CHECK(length_at(r, "ELSE x", 0, def) == 4);
}

TEST_CASE("a keyword rule's insensitive attribute overrides the definition's case sensitivity") {
    Definition def = toy();
    def.keyword_lists["kw"] = {"else"};
    Rule r = rule_of(RuleKind::keyword);
    r.string = "kw";
    r.has_insensitive = true;
    r.insensitive = true;
    CHECK(length_at(r, "ELSE x", 0, def) == 4);
    def.case_sensitive = false;
    r.insensitive = false;
    CHECK_FALSE(length_at(r, "ELSE x", 0, def).has_value());
}

TEST_CASE("a rule's additional delimiters apply after the definition's weak ones") {
    Definition def = toy();
    def.weak_delimiters = "{";
    Rule r = rule_of(RuleKind::Int);
    CHECK_FALSE(length_at(r, "{1", 1, def).has_value());
    r.additional_delimiters = "{";
    CHECK(length_at(r, "{1", 1, def) == 1);
}

TEST_CASE("Int matches digits after a boundary and stops at the first non-digit") {
    const Rule r = rule_of(RuleKind::Int);
    CHECK(length_at(r, "123", 0) == 3);
    CHECK(length_at(r, "x=42;", 2) == 2);
    CHECK(length_at(r, "123abc", 0) == 3);
    CHECK_FALSE(length_at(r, "x123", 1).has_value());
}

TEST_CASE("Float follows KDE: a dot is required, an exponent only after it") {
    const Rule r = rule_of(RuleKind::Float);
    CHECK(length_at(r, "1.5e3", 0) == 5);
    CHECK(length_at(r, "1.5", 0) == 3);
    CHECK(length_at(r, "1.", 0) == 2);
    CHECK(length_at(r, "1.f", 0) == 2);
    CHECK(length_at(r, ".5", 0) == 2);
    CHECK(length_at(r, "1.5px", 0) == 3);
    CHECK_FALSE(length_at(r, "15", 0).has_value());
    CHECK_FALSE(length_at(r, "1e3", 0).has_value());
    CHECK_FALSE(length_at(r, ".", 0).has_value());
}

TEST_CASE("HlCOct matches a leading zero and octal digits") {
    const Rule r = rule_of(RuleKind::HlCOct);
    CHECK(length_at(r, "017", 0) == 3);
    CHECK(length_at(r, "017x", 0) == 3);
    CHECK_FALSE(length_at(r, "0x1F", 0).has_value());
}

TEST_CASE("HlCHex matches 0x and hexadecimal digits") {
    const Rule r = rule_of(RuleKind::HlCHex);
    CHECK(length_at(r, "0x1F", 0) == 4);
    CHECK(length_at(r, "0X1f;", 0) == 4);
    CHECK_FALSE(length_at(r, "0x", 0).has_value());
}

TEST_CASE("HlCStringChar matches one escape sequence") {
    const Rule r = rule_of(RuleKind::HlCStringChar);
    CHECK(length_at(r, R"(a\n)", 1) == 2);
    CHECK(length_at(r, R"(\x7F)", 0) == 4);
    CHECK_FALSE(length_at(r, R"(\q)", 0).has_value());
}

TEST_CASE("HlCChar matches a character literal") {
    const Rule r = rule_of(RuleKind::HlCChar);
    CHECK(length_at(r, "'a'", 0) == 3);
    CHECK(length_at(r, R"('\n')", 0) == 4);
    CHECK_FALSE(length_at(r, "'ab'", 0).has_value());
}

TEST_CASE("RangeDetect matches from char0 to char1 on one line") {
    Rule r = rule_of(RuleKind::RangeDetect);
    r.char0 = '<';
    r.char1 = '>';
    CHECK(length_at(r, "a<b>c", 1) == 3);
    CHECK_FALSE(length_at(r, "a<b", 1).has_value());
}

TEST_CASE("LineContinue matches the backslash only at the end of the line") {
    Rule r = rule_of(RuleKind::LineContinue);
    r.char0 = '\\';
    CHECK(length_at(r, "x\\", 1) == 1);
    CHECK_FALSE(length_at(r, "x\\y", 1).has_value());
}

TEST_CASE("DetectSpaces matches a run of spaces") {
    const Rule r = rule_of(RuleKind::DetectSpaces);
    CHECK(length_at(r, "  x", 0) == 2);
    CHECK_FALSE(length_at(r, "x ", 0).has_value());
}

TEST_CASE("DetectIdentifier matches a name that does not start with a digit") {
    const Rule r = rule_of(RuleKind::DetectIdentifier);
    CHECK(length_at(r, "_ab1 ", 0) == 4);
    CHECK_FALSE(length_at(r, "9ab", 0).has_value());
}

TEST_CASE("DetectIdentifier takes Unicode letters and numbers, and stops at other symbols") {
    const Rule r = rule_of(RuleKind::DetectIdentifier);
    CHECK(length_at(r, "a\xC3\xB1" "b\xC2\xBB\xC2\xBB", 0) == 4);
    CHECK(length_at(r, "\xCE\xB1\xCF\x89 x", 0) == 4);
    CHECK(length_at(r, "x\xC3\xA9" "1;", 0) == 4);
    CHECK_FALSE(length_at(r, "\xC2\xBB" "x", 0).has_value());
    CHECK_FALSE(length_at(r, "\xE2\x82\xAC" "5", 0).has_value());
}

TEST_CASE("DetectIdentifier needs no boundary before it") {
    const Rule r = rule_of(RuleKind::DetectIdentifier);
    CHECK(length_at(r, "$HOME", 1) == 4);
}

TEST_CASE("RegExpr matches anchored at the column") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "[0-9]+";
    CHECK(length_at(r, "ab123", 2) == 3);
    CHECK_FALSE(length_at(r, "ab123", 0).has_value());
}

TEST_CASE("RegExpr minimal is non-greedy") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "<.+>";
    CHECK(length_at(r, "<a><b>", 0) == 6);
    r.minimal = true;
    CHECK(length_at(r, "<a><b>", 0) == 3);
}

TEST_CASE("RegExpr dynamic substitutes the captures of the enclosing match") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "%1end";
    r.dynamic = true;
    CHECK(length_at(r, "xend!", 0, toy(), {"x"}) == 4);
    CHECK_FALSE(length_at(r, "yend!", 0, toy(), {"x"}).has_value());
}

TEST_CASE("DetectChar dynamic matches the first character of a capture") {
    Rule r = rule_of(RuleKind::DetectChar);
    r.char0 = '1';
    r.dynamic = true;
    CHECK(length_at(r, "xa", 0, toy(), {"x"}) == 1);
    CHECK_FALSE(length_at(r, "ya", 0, toy(), {"x"}).has_value());
    CHECK_FALSE(length_at(r, "xa", 0, toy(), {""}).has_value());
    CHECK_FALSE(length_at(r, "xa", 0, toy(), {}).has_value());
}

TEST_CASE("RegExpr with lookAhead matches with length zero") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "a";
    r.look_ahead = true;
    CHECK(length_at(r, "ab", 0) == 0);
}

TEST_CASE("RegExpr that does not compile never matches and does not stop the others") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "(";
    const Compiled compiled;
    CHECK_FALSE(match_rule(r, toy(), "(x", 0, {}, compiled).has_value());
    CHECK_FALSE(match_rule(r, toy(), "(x", 0, {}, compiled).has_value());
}

TEST_CASE("column restricts a rule to that column") {
    Rule r = rule_of(RuleKind::DetectChar);
    r.char0 = 'a';
    r.column = 0;
    CHECK(length_at(r, "ab", 0) == 1);
    CHECK_FALSE(length_at(r, "ba a", 2).has_value());
}

TEST_CASE("firstNonSpace matches only after leading spaces") {
    Rule r = rule_of(RuleKind::DetectChar);
    r.char0 = '#';
    r.first_non_space = true;
    CHECK(length_at(r, "  #x", 2) == 1);
    CHECK_FALSE(length_at(r, "a #", 2).has_value());
}

TEST_CASE("IncludeRules is never matched by a rule itself") {
    Rule r = rule_of(RuleKind::IncludeRules);
    r.include = "Other";
    CHECK_FALSE(length_at(r, "x", 0).has_value());
}

TEST_CASE("next_candidate: a failed keyword skips the rest of its word") {
    Definition def = toy();
    def.keyword_lists["kw"] = {"if"};
    Rule r = rule_of(RuleKind::keyword);
    r.string = "kw";
    const Compiled compiled;
    CHECK(next_candidate(r, def, "xif y", 0, {}, compiled) == 3);
}

TEST_CASE("next_candidate: a regex is retried only where it matches, never when it cannot") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "[0-9]+";
    const Compiled compiled;
    CHECK(next_candidate(r, toy(), "ab 12", 0, {}, compiled) == 3);
    CHECK(next_candidate(r, toy(), "abc", 0, {}, compiled) == std::string::npos);
}

TEST_CASE("an empty regex match is flagged, a lookAhead keeps its zero length") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "(?=a)";
    const Compiled compiled;
    const auto m = match_rule(r, toy(), "ab", 0, {}, compiled);
    REQUIRE(m.has_value());
    CHECK(m->empty);
}

TEST_CASE("a pattern using \\C does not compile, so its rule never matches") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "\\C";
    const Compiled compiled;
    CHECK_FALSE(match_rule(r, toy(), "abc", 0, {}, compiled).has_value());
}

TEST_CASE("a regex tried inside a UTF-8 character never matches there, checked or not") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = ".";
    const Compiled compiled;
    const std::string line = "\xC3\xA9x";
    CHECK_FALSE(match_rule(r, toy(), line, 1, {}, compiled, true).has_value());
    CHECK_FALSE(match_rule(r, toy(), line, 1, {}, compiled, false).has_value());
    CHECK(match_rule(r, toy(), line, 2, {}, compiled, true).has_value());
    CHECK(next_candidate(r, toy(), line, 1, {}, compiled, true) == 1);
}

TEST_CASE("HlCChar rejects an empty literal") {
    const Rule r = rule_of(RuleKind::HlCChar);
    CHECK_FALSE(length_at(r, "'''", 0).has_value());
}

TEST_CASE("a reference to a capture that does not exist stays as written") {
    Rule r = rule_of(RuleKind::RegExpr);
    r.string = "%2x";
    r.dynamic = true;
    CHECK(length_at(r, "%2x", 0, toy(), {"a"}) == 3);
}
