#include <prism/text/syntax_match.hpp>

#include <prism/core/utf8.hpp>

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <map>
#include <utility>

namespace prism::text::syntax::match_detail {

struct Pattern {
    pcre2_code* code;

    explicit Pattern(pcre2_code* c) : code(c) {}
    ~Pattern() { pcre2_code_free(code); }
    Pattern(const Pattern&) = delete;
    Pattern& operator=(const Pattern&) = delete;
};

struct Compiled::Cache {
    std::map<std::pair<const Rule*, std::string>, std::shared_ptr<const Pattern>> patterns;
    std::map<const Rule*, std::set<std::string, std::less<>>> keyword_sets;
};

Compiled::Compiled(DefinitionLookup lookup) : cache_(std::make_unique<Cache>()), lookup_(std::move(lookup)) {}
Compiled::~Compiled() = default;

namespace {

using std::string;
using std::string_view;

constexpr std::size_t npos = string::npos;

// KDE's default word delimiters, plus space and tab.
constexpr string_view default_delimiters = ".():!+,-<=>%&*/;?[]^{|}~\\ \t";
constexpr string_view simple_escapes = "abefnrtv'\"?\\";

struct Decoded {
    char32_t cp;
    std::size_t len;
};

// The code point at byte i of s (i < s.size()) and its length in bytes.
Decoded decode_at(string_view s, std::size_t i) {
    const std::size_t end = core::utf8::next(s, i);
    const std::size_t len = end > i ? std::min<std::size_t>(end - i, 4) : 1;
    char32_t cp = static_cast<unsigned char>(s[i]);
    if (len > 1) cp &= 0xFFu >> (len + 1);
    for (std::size_t k = 1; k < len; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    return {cp, len};
}

std::optional<Decoded> first_of(string_view s) {
    if (s.empty()) return std::nullopt;
    return decode_at(s, 0);
}

bool contains_cp(string_view set, char32_t cp) {
    for (std::size_t i = 0; i < set.size();) {
        const auto d = decode_at(set, i);
        if (d.cp == cp) return true;
        i += d.len;
    }
    return false;
}

// KDE's word delimiters for a rule: the defaults, plus the definition's additional ones, less its weak ones;
// then the rule's additional ones, less its weak ones. The order matters: a rule can add back what the definition removed.
bool is_delimiter(const Definition& def, const Rule& rule, char32_t cp) {
    const bool of_definition = (contains_cp(default_delimiters, cp) || contains_cp(def.additional_delimiters, cp)) &&
                               !contains_cp(def.weak_delimiters, cp);
    return (of_definition || contains_cp(rule.additional_delimiters, cp)) && !contains_cp(rule.weak_delimiters, cp);
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_octal(char c) { return c >= '0' && c <= '7'; }
bool is_hex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }
bool is_space(char c) { return c == ' ' || c == '\t'; }

bool is_ascii_identifier_part(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool is_ascii(char c) { return static_cast<unsigned char>(c) < 0x80; }

// Index of the first byte at or after `from` that fails `pred`.
template <class Pred>
std::size_t run_end(string_view s, std::size_t from, Pred pred) {
    while (from < s.size() && pred(s[from])) ++from;
    return from;
}

// simplify: ASCII case folding only. Upgrade path: Unicode simple case folding, once a definition
// needs case-insensitive non-ASCII words.
char fold(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

string lowercase(string_view s) {
    string out(s);
    for (char& c : out) c = fold(c);
    return out;
}

bool starts_with_text(string_view text, string_view prefix, bool insensitive) {
    if (text.size() < prefix.size()) return false;
    const auto head = text.substr(0, prefix.size());
    if (!insensitive) return head == prefix;
    return std::ranges::equal(head, prefix, [](char a, char b) { return fold(a) == fold(b); });
}

// KDE escapes the captures that go into a regular expression: ASCII punctuation gets a backslash.
string escape_regex(string_view s) {
    string out;
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x80 && !std::isalnum(u) && c != '_') out += '\\';
        out += c;
    }
    return out;
}

// "%1end" with captures {"x"} becomes "xend". %1 is the first capture, %9 the ninth.
string substitute(string_view text, std::span<const string> captures, bool escape) {
    string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const bool reference = text[i] == '%' && i + 1 < text.size() && text[i + 1] >= '1' && text[i + 1] <= '9';
        if (!reference) {
            out += text[i];
            continue;
        }
        const std::size_t index = static_cast<std::size_t>(text[i + 1] - '1');
        ++i;
        if (index < captures.size())
            out += escape ? escape_regex(captures[index]) : captures[index];
        else
            out += {text[i - 1], text[i]};   // KDE leaves a reference to a missing capture as it is
    }
    return out;
}

// Where a rule is tried: the definition, the line, the column, and the captures of the enclosing match.
struct Site {
    const Definition& def;
    const Compiled& compiled;
    string_view line;
    std::size_t column;
    std::span<const string> captures;
    bool utf_checked = false;   // the caller validated the line: PCRE2 need not scan it on every call

    // NO_UTF_CHECK is undefined from inside a character: there PCRE2 keeps its own check, which
    // rejects the start offset, so the rule does not match mid-character.
    std::uint32_t match_options() const {
        return utf_checked && !mid_character() ? PCRE2_NO_UTF_CHECK : 0u;
    }
    bool mid_character() const {
        return column < line.size() && (static_cast<unsigned char>(line[column]) & 0xC0) == 0x80;
    }

    string_view rest() const { return line.substr(column); }
};

// A word starts at the site: the column is the line's start or follows a delimiter.
bool word_starts(const Rule& rule, const Site& s) {
    if (s.column == 0) return true;
    return is_delimiter(s.def, rule, decode_at(s.line, core::utf8::prev(s.line, s.column)).cp);
}

// KDE's WordDetect left edge: the line's start, a delimiter before the site, or a delimiter starting the word.
bool word_edge_before(const Rule& rule, const Site& s) {
    if (s.column == 0) return true;
    const auto before = decode_at(s.line, core::utf8::prev(s.line, s.column)).cp;
    const bool first_is_delimiter = s.column < s.line.size() && is_delimiter(s.def, rule, decode_at(s.line, s.column).cp);
    return is_delimiter(s.def, rule, before) || first_is_delimiter;
}

// KDE's WordDetect right edge: the line's end, a delimiter after the word, or a delimiter ending the word.
bool word_edge_after(const Rule& rule, const Site& s, std::size_t end) {
    if (end == s.line.size() || is_delimiter(s.def, rule, decode_at(s.line, end).cp)) return true;
    return end > s.column && is_delimiter(s.def, rule, decode_at(s.line, core::utf8::prev(s.line, end)).cp);
}

// The end of the word that starts at the site: the first delimiter after it, or the line's end.
std::size_t word_end(const Rule& rule, const Site& s) {
    std::size_t end = s.column;
    while (end < s.line.size()) {
        const auto d = decode_at(s.line, end);
        if (is_delimiter(s.def, rule, d.cp)) break;
        end += d.len;
    }
    return end;
}

// The text of a String rule, with the captures substituted when the rule is dynamic.
std::optional<std::size_t> string_length(const Rule& rule, const Site& s) {
    const string substituted = rule.dynamic ? substitute(rule.string, s.captures, false) : string();
    const string_view word = rule.dynamic ? string_view(substituted) : string_view(rule.string);
    if (!starts_with_text(s.rest(), word, rule.insensitive)) return std::nullopt;
    return word.size();
}

// A dynamic DetectChar names a capture: char="1" is the first capture, and so on. Nullopt when there is none.
std::optional<char32_t> named_capture_char(const Rule& rule, std::span<const string> captures) {
    if (rule.char0 < U'1' || rule.char0 > U'9') return std::nullopt;
    const auto index = static_cast<std::size_t>(rule.char0 - U'1');
    if (index >= captures.size() || captures[index].empty()) return std::nullopt;
    return decode_at(captures[index], 0).cp;
}

std::optional<std::size_t> detect_char_length(const Rule& rule, const Site& s) {
    const auto first = first_of(s.rest());
    if (!first) return std::nullopt;
    const auto expected = rule.dynamic ? named_capture_char(rule, s.captures) : std::optional<char32_t>(rule.char0);
    if (!expected || first->cp != *expected) return std::nullopt;
    return first->len;
}

std::optional<std::size_t> detect_2chars_length(const Rule& rule, string_view rest) {
    const auto first = first_of(rest);
    if (!first || first->cp != rule.char0 || first->len >= rest.size()) return std::nullopt;
    const auto second = decode_at(rest, first->len);
    if (second.cp != rule.char1) return std::nullopt;
    return first->len + second.len;
}

std::optional<std::size_t> any_char_length(const Rule& rule, string_view rest) {
    const auto first = first_of(rest);
    if (!first || string_view(rule.string).find(rest.substr(0, first->len)) == npos) return std::nullopt;
    return first->len;
}

std::optional<std::size_t> word_length(const Rule& rule, const Site& s) {
    const auto len = string_length(rule, s);
    if (!len || *len == 0 || !word_edge_before(rule, s) || !word_edge_after(rule, s, s.column + *len))
        return std::nullopt;
    return len;
}

// A keyword rule that states insensitive overrides the definition's case sensitivity.
bool folds_case(const Rule& rule, const Definition& def) {
    return rule.has_insensitive ? rule.insensitive : !def.case_sensitive;
}

// KDE's keyword rule has no left boundary check: the engine skips the columns inside a word.
std::optional<std::size_t> keyword_length(const Rule& rule, const Site& s) {
    const std::size_t end = word_end(rule, s);
    if (end == s.column) return std::nullopt;
    const string_view word = s.line.substr(s.column, end - s.column);
    const bool fold_case = folds_case(rule, s.def);
    const string folded = fold_case ? lowercase(word) : string();
    const string_view key = fold_case ? string_view(folded) : word;
    const auto& words = s.compiled.keywords(s.def, rule);
    if (words.find(key) == words.end()) return std::nullopt;
    return word.size();
}

// KDE checks a boundary before a number only: whatever follows it is left to the next rule.
std::optional<std::size_t> number_length(const Rule& rule, const Site& s, std::size_t end) {
    if (end == s.column || !word_starts(rule, s)) return std::nullopt;
    return end - s.column;
}

std::optional<std::size_t> int_length(const Rule& rule, const Site& s) {
    return number_length(rule, s, run_end(s.line, s.column, is_digit));
}

// The end of an exponent ("e3", "E-2") at `at`, or `at` when there is none.
std::size_t exponent_end(string_view line, std::size_t at) {
    if (at >= line.size() || (line[at] != 'e' && line[at] != 'E')) return at;
    std::size_t p = at + 1;
    if (p < line.size() && (line[p] == '+' || line[p] == '-')) ++p;
    const std::size_t digits_end = run_end(line, p, is_digit);
    return digits_end > p ? digits_end : at;
}

// KDE's Float shape: digits, then a dot (required), then digits, then an exponent only after the dot.
// "1." and "1.f" are floats, "1e3" is not, and a lone dot is not.
std::optional<std::size_t> float_end(string_view line, std::size_t from) {
    const std::size_t int_end = run_end(line, from, is_digit);
    if (int_end >= line.size() || line[int_end] != '.') return std::nullopt;
    const std::size_t frac_end = run_end(line, int_end + 1, is_digit);
    if (frac_end == from + 1) return std::nullopt;
    return exponent_end(line, frac_end);
}

std::optional<std::size_t> float_length(const Rule& rule, const Site& s) {
    const auto end = float_end(s.line, s.column);
    if (!end) return std::nullopt;
    return number_length(rule, s, *end);
}

std::optional<std::size_t> oct_length(const Rule& rule, const Site& s) {
    if (!s.rest().starts_with('0')) return std::nullopt;
    const std::size_t digits_end = run_end(s.line, s.column + 1, is_octal);
    if (digits_end == s.column + 1) return std::nullopt;
    return number_length(rule, s, digits_end);
}

std::optional<std::size_t> hex_length(const Rule& rule, const Site& s) {
    if (!s.rest().starts_with("0x") && !s.rest().starts_with("0X")) return std::nullopt;
    const std::size_t digits_end = run_end(s.line, s.column + 2, is_hex);
    if (digits_end == s.column + 2) return std::nullopt;
    return number_length(rule, s, digits_end);
}

// The length of the escape sequence at the start of s (a backslash and what it escapes), or nullopt.
std::optional<std::size_t> escape_length(string_view s) {
    if (s.size() < 2 || !s.starts_with('\\')) return std::nullopt;
    const char c = s[1];
    if (simple_escapes.find(c) != npos) return 2;
    if (is_octal(c)) return 1 + std::min<std::size_t>(run_end(s, 1, is_octal) - 1, 3);
    if (c == 'x') {
        const std::size_t digits = std::min<std::size_t>(run_end(s, 2, is_hex) - 2, 2);
        if (digits == 0) return std::nullopt;
        return 2 + digits;
    }
    return std::nullopt;
}

std::optional<std::size_t> char_literal_length(const Site& s) {
    const string_view rest = s.rest();
    if (rest.size() < 3 || !rest.starts_with('\'') || rest[1] == '\'') return std::nullopt;
    const auto body = rest[1] == '\\' ? escape_length(rest.substr(1)) : std::optional<std::size_t>(decode_at(rest, 1).len);
    if (!body) return std::nullopt;
    const std::size_t close = 1 + *body;
    if (close >= rest.size() || rest[close] != '\'') return std::nullopt;
    return close + 1;
}

std::optional<std::size_t> range_length(const Rule& rule, string_view rest) {
    const auto first = first_of(rest);
    if (!first || first->cp != rule.char0) return std::nullopt;
    for (std::size_t i = first->len; i < rest.size();) {
        const auto d = decode_at(rest, i);
        if (d.cp == rule.char1) return i + d.len;
        i += d.len;
    }
    return std::nullopt;
}

std::optional<std::size_t> line_continue_length(const Rule& rule, const Site& s) {
    const char32_t marker = rule.char0 ? rule.char0 : U'\\';   // KDE's default marker
    const auto first = first_of(s.rest());
    if (!first || first->cp != marker || first->len != s.rest().size()) return std::nullopt;
    return first->len;
}

// simplify: spaces and tabs only, where KDE takes every Unicode space. Upgrade path: decode and test
// PCRE2's \p{Z}, once a definition's indentation uses non-ASCII spaces.
std::optional<std::size_t> spaces_length(string_view rest) {
    const std::size_t n = run_end(rest, 0, is_space);
    if (n == 0) return std::nullopt;
    return n;
}

std::optional<Match> regex_match(const Rule& rule, const Site& s);

// KDE tests QChar::isLetter and isLetterOrNumber on UTF-16 units; PCRE2's \p{L} and \p{N} work on code points.
// simplify: a letter beyond the BMP counts as a letter here and not in KDE. Upgrade path: none wanted, a name made of
// such letters is better highlighted as a name.
const Rule& unicode_identifier_rule() {
    static const Rule rule = [] {
        Rule r;
        r.kind = RuleKind::RegExpr;
        r.string = "[\\p{L}_][\\p{L}\\p{N}_]*";
        return r;
    }();
    return rule;
}

// KDE's DetectIdentifier has no left boundary check either. ASCII names are scanned directly,
// a name with a non-ASCII character goes to PCRE2.
std::optional<std::size_t> identifier_length(const Site& s) {
    const string_view rest = s.rest();
    if (rest.empty() || is_digit(rest[0])) return std::nullopt;
    const std::size_t ascii_end = run_end(rest, 0, is_ascii_identifier_part);
    const bool stopped_at_non_ascii = ascii_end < rest.size() && !is_ascii(rest[ascii_end]);
    if (stopped_at_non_ascii) {
        const auto match = regex_match(unicode_identifier_rule(), s);
        return match ? std::optional<std::size_t>(match->length) : std::nullopt;
    }
    return ascii_end == 0 ? std::nullopt : std::optional<std::size_t>(ascii_end);
}

// The length of a rule that is not a regular expression, or nullopt.
std::optional<std::size_t> match_length(const Rule& rule, const Site& s) {
    switch (rule.kind) {
    case RuleKind::DetectChar: return detect_char_length(rule, s);
    case RuleKind::Detect2Chars: return detect_2chars_length(rule, s.rest());
    case RuleKind::AnyChar: return any_char_length(rule, s.rest());
    case RuleKind::StringDetect: return string_length(rule, s);
    case RuleKind::WordDetect: return word_length(rule, s);
    case RuleKind::keyword: return keyword_length(rule, s);
    case RuleKind::Int: return int_length(rule, s);
    case RuleKind::Float: return float_length(rule, s);
    case RuleKind::HlCOct: return oct_length(rule, s);
    case RuleKind::HlCHex: return hex_length(rule, s);
    case RuleKind::HlCStringChar: return escape_length(s.rest());
    case RuleKind::HlCChar: return char_literal_length(s);
    case RuleKind::RangeDetect: return range_length(rule, s.rest());
    case RuleKind::LineContinue: return line_continue_length(rule, s);
    case RuleKind::DetectSpaces: return spaces_length(s.rest());
    case RuleKind::DetectIdentifier: return identifier_length(s);
    case RuleKind::RegExpr:
    case RuleKind::IncludeRules: return std::nullopt;
    }
    return std::nullopt;
}

// The column and firstNonSpace attributes: whether the rule may start at this column at all.
bool column_allowed(const Rule& rule, string_view line, std::size_t column) {
    if (rule.column >= 0 && static_cast<std::size_t>(rule.column) != column) return false;
    return !rule.first_non_space || line.substr(0, column).find_first_not_of(" \t") == npos;
}

// Compiles a pattern; on failure `why` holds PCRE2's message.
std::shared_ptr<const Pattern> compile(string_view text, const Rule& rule, string& why) {
    const std::uint32_t options = PCRE2_UTF | PCRE2_UCP | PCRE2_NEVER_BACKSLASH_C | (rule.insensitive ? PCRE2_CASELESS : 0u) |
                                  (rule.minimal ? PCRE2_UNGREEDY : 0u);
    int error = 0;
    PCRE2_SIZE offset = 0;
    pcre2_code* code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(text.data()), text.size(), options, &error,
                                     &offset, nullptr);
    if (code) return std::make_shared<Pattern>(code);
    PCRE2_UCHAR message[256];
    pcre2_get_error_message(error, message, sizeof message);
    why = reinterpret_cast<const char*>(message);
    return nullptr;
}

void report_bad_pattern(string_view text, const string& why) {
    std::fprintf(stderr, "prism: syntax: regular expression \"%.*s\" does not compile (%s); its rule is skipped\n",
                 static_cast<int>(text.size()), text.data(), why.c_str());
}

// The groups 1..count-1 of a match, empty for a group that did not take part.
std::vector<string> groups_of(string_view line, const PCRE2_SIZE* ov, int count) {
    std::vector<string> out;
    for (int i = 1; i < count; ++i) {
        const PCRE2_SIZE start = ov[2 * i];
        const PCRE2_SIZE end = ov[2 * i + 1];
        out.push_back(start == PCRE2_UNSET ? string() : string(line.substr(start, end - start)));
    }
    return out;
}

// The match of the pattern anchored at column, or nullopt.
std::optional<Match> run_pattern(const Pattern& pattern, string_view line, std::size_t column, std::uint32_t options) {
    pcre2_match_data* data = pcre2_match_data_create_from_pattern(pattern.code, nullptr);
    const int count = pcre2_match(pattern.code, reinterpret_cast<PCRE2_SPTR>(line.data()), line.size(), column,
                                  PCRE2_ANCHORED | options, data, nullptr);
    std::optional<Match> result;
    if (count > 0) {
        const PCRE2_SIZE* ov = pcre2_get_ovector_pointer(data);
        result = Match{ov[1] - ov[0], groups_of(line, ov, count)};
    }
    pcre2_match_data_free(data);
    return result;
}

std::optional<Match> regex_match(const Rule& rule, const Site& s) {
    const auto pattern = s.compiled.pattern(rule, s.captures);
    if (!pattern) return std::nullopt;
    auto match = run_pattern(*pattern, s.line, s.column, s.match_options());
    if (match) match->empty = match->length == 0;
    if (match && rule.look_ahead) match->length = 0;
    return match;
}

// The first column from `column` where the pattern matches at all: where an anchored try can succeed next.
std::size_t regex_next_candidate(const Rule& rule, const Site& s) {
    if (s.mid_character()) return s.column;
    const auto pattern = s.compiled.pattern(rule, s.captures);
    if (!pattern) return npos;
    pcre2_match_data* data = pcre2_match_data_create_from_pattern(pattern->code, nullptr);
    const int count = pcre2_match(pattern->code, reinterpret_cast<PCRE2_SPTR>(s.line.data()), s.line.size(),
                                  s.column, s.match_options(), data, nullptr);
    const std::size_t start = count > 0 ? pcre2_get_ovector_pointer(data)[0] : npos;
    pcre2_match_data_free(data);
    return start;
}

using Words = std::set<string, std::less<>>;
using Visited = std::set<std::pair<const Definition*, string>>;

// `list` is "Name" in `def`, or "Name##Other" in the definition Other. Lists it includes are read the same way.
// Lists include lists a few levels deep; a hostile chain of thousands would overflow the stack in this recursion.
constexpr std::size_t max_list_include_depth = 64;

void collect_words(const Definition& def, const string& list, bool fold_case, Words& words, Visited& visited,
                   const Compiled::DefinitionLookup& lookup, std::size_t depth = 0) {
    if (depth >= max_list_include_depth) {
        std::fprintf(stderr, "prism: syntax: keyword list includes nested deeper than %zu in \"%s\" are skipped\n",
                     max_list_include_depth, def.name.c_str());
        return;
    }
    const auto hash = list.find("##");
    const Definition* owner = hash == npos ? &def : (lookup ? lookup(string_view(list).substr(hash + 2)) : nullptr);
    if (!owner) return;
    const string name = list.substr(0, hash);
    if (!visited.insert({owner, name}).second) return;
    if (const auto items = owner->keyword_lists.find(name); items != owner->keyword_lists.end())
        for (const auto& item : items->second) words.insert(fold_case ? lowercase(item) : item);
    if (const auto includes = owner->list_includes.find(name); includes != owner->list_includes.end())
        for (const auto& included : includes->second) collect_words(*owner, included, fold_case, words, visited, lookup, depth + 1);
}

} // namespace

std::shared_ptr<const Pattern> Compiled::pattern(const Rule& rule, std::span<const string> captures) const {
    const string text = rule.dynamic ? substitute(rule.string, captures, true) : rule.string;
    auto& cache = cache_->patterns;
    const auto key = std::pair(&rule, text);
    if (const auto cached = cache.find(key); cached != cache.end()) return cached->second;
    string why;
    auto compiled = compile(text, rule, why);
    if (!compiled) report_bad_pattern(text, why);
    // simplify: dynamic patterns are cached without a bound, one entry per distinct capture text.
    // Upgrade path: an LRU bound, once a long file shows the cache growing.
    cache.emplace(key, compiled);
    return compiled;
}

const std::set<string, std::less<>>& Compiled::keywords(const Definition& def, const Rule& rule) const {
    auto& cache = cache_->keyword_sets;
    if (const auto cached = cache.find(&rule); cached != cache.end()) return cached->second;
    Words words;
    Visited visited;
    collect_words(def, rule.string, folds_case(rule, def), words, visited, lookup_);
    return cache.emplace(&rule, std::move(words)).first->second;
}

std::optional<Match> match_rule(const Rule& rule, const Definition& def, string_view line, std::size_t column,
                                std::span<const string> captures, const Compiled& compiled, bool utf_checked) {
    if (column > line.size() || !column_allowed(rule, line, column)) return std::nullopt;
    const Site site{def, compiled, line, column, captures, utf_checked};
    if (rule.kind == RuleKind::RegExpr) return regex_match(rule, site);
    const auto length = match_length(rule, site);
    if (!length) return std::nullopt;
    return Match{*length, {}};
}

std::size_t next_candidate(const Rule& rule, const Definition& def, string_view line, std::size_t column,
                          std::span<const string> captures, const Compiled& compiled, bool utf_checked) {
    if (column > line.size() || !column_allowed(rule, line, column)) return column;
    const Site site{def, compiled, line, column, captures, utf_checked};
    if (rule.kind == RuleKind::RegExpr) return regex_next_candidate(rule, site);
    if (rule.kind == RuleKind::keyword) return word_end(rule, site);
    return column;
}

// The length of the well-formed UTF-8 sequence at s[i], 0 when there is none (PCRE2's own rules:
// no overlong forms, no surrogates, nothing above U+10FFFF).
std::size_t valid_sequence_length(string_view s, std::size_t i) {
    const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned char lead = byte(i);
    if (lead < 0x80) return 1;
    const std::size_t len = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC2 ? 2 : 0;
    if (len == 0 || lead > 0xF4 || i + len > s.size()) return 0;
    for (std::size_t k = 1; k < len; ++k)
        if ((byte(i + k) & 0xC0) != 0x80) return 0;
    const unsigned char second = byte(i + 1);
    if (lead == 0xE0 && second < 0xA0) return 0;
    if (lead == 0xED && second > 0x9F) return 0;
    if (lead == 0xF0 && second < 0x90) return 0;
    if (lead == 0xF4 && second > 0x8F) return 0;
    return len;
}

std::optional<string> utf8_sanitized(string_view line) {
    std::optional<string> clean;
    for (std::size_t i = 0; i < line.size();) {
        if (const auto len = valid_sequence_length(line, i)) {
            i += len;
            continue;
        }
        if (!clean) clean = string(line);
        (*clean)[i++] = '?';
    }
    return clean;
}

} // namespace prism::text::syntax::match_detail
