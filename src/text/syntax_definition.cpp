#include <prism/text/syntax.hpp>

#include <prism/core/utf8.hpp>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <functional>
#include <map>
#include <ranges>
#include <string>
#include <utility>

namespace prism::text::syntax {

namespace {

using std::string;
using std::string_view;

constexpr std::size_t npos = string::npos;

// KDE's XML name of each default style, in DefaultStyle's order.
constexpr std::array<std::pair<string_view, DefaultStyle>, 31> style_names{{
    {"dsNormal", DefaultStyle::normal},
    {"dsKeyword", DefaultStyle::keyword},
    {"dsFunction", DefaultStyle::function},
    {"dsVariable", DefaultStyle::variable},
    {"dsControlFlow", DefaultStyle::control_flow},
    {"dsOperator", DefaultStyle::operator_},
    {"dsBuiltIn", DefaultStyle::built_in},
    {"dsExtension", DefaultStyle::extension},
    {"dsPreprocessor", DefaultStyle::preprocessor},
    {"dsAttribute", DefaultStyle::attribute},
    {"dsChar", DefaultStyle::character},
    {"dsSpecialChar", DefaultStyle::special_char},
    {"dsString", DefaultStyle::string},
    {"dsVerbatimString", DefaultStyle::verbatim_string},
    {"dsSpecialString", DefaultStyle::special_string},
    {"dsImport", DefaultStyle::import},
    {"dsDataType", DefaultStyle::data_type},
    {"dsDecVal", DefaultStyle::dec_val},
    {"dsBaseN", DefaultStyle::base_n},
    {"dsFloat", DefaultStyle::floating},
    {"dsConstant", DefaultStyle::constant},
    {"dsComment", DefaultStyle::comment},
    {"dsDocumentation", DefaultStyle::documentation},
    {"dsAnnotation", DefaultStyle::annotation},
    {"dsCommentVar", DefaultStyle::comment_var},
    {"dsRegionMarker", DefaultStyle::region_marker},
    {"dsInformation", DefaultStyle::information},
    {"dsWarning", DefaultStyle::warning},
    {"dsAlert", DefaultStyle::alert},
    {"dsOthers", DefaultStyle::others},
    {"dsError", DefaultStyle::error},
}};

// The XML element name of each rule kind.
constexpr std::array<std::pair<string_view, RuleKind>, 18> rule_names{{
    {"DetectChar", RuleKind::DetectChar},
    {"Detect2Chars", RuleKind::Detect2Chars},
    {"AnyChar", RuleKind::AnyChar},
    {"StringDetect", RuleKind::StringDetect},
    {"WordDetect", RuleKind::WordDetect},
    {"RegExpr", RuleKind::RegExpr},
    {"keyword", RuleKind::keyword},
    {"Int", RuleKind::Int},
    {"Float", RuleKind::Float},
    {"HlCOct", RuleKind::HlCOct},
    {"HlCHex", RuleKind::HlCHex},
    {"HlCStringChar", RuleKind::HlCStringChar},
    {"HlCChar", RuleKind::HlCChar},
    {"RangeDetect", RuleKind::RangeDetect},
    {"LineContinue", RuleKind::LineContinue},
    {"DetectSpaces", RuleKind::DetectSpaces},
    {"DetectIdentifier", RuleKind::DetectIdentifier},
    {"IncludeRules", RuleKind::IncludeRules},
}};

template <class Key, class Value, std::size_t N>
std::optional<Value> lookup(const std::array<std::pair<Key, Value>, N>& table, string_view key) {
    for (const auto& [k, v] : table)
        if (k == key) return v;
    return std::nullopt;
}

DefaultStyle style_of(string_view xml_name) {
    return lookup(style_names, xml_name).value_or(DefaultStyle::normal);
}

std::optional<RuleKind> rule_kind_of(string_view element_name) { return lookup(rule_names, element_name); }

// KDE writes booleans as "true" or "1".
bool is_true(const pugi::xml_attribute a) {
    const string_view v = a.as_string();
    return v == "true" || v == "1";
}

string_view trim(string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

// "*.toy;*.ty" -> {"*.toy", "*.ty"}
std::vector<string> split_semicolons(string_view s) {
    std::vector<string> out;
    for (const auto part : s | std::views::split(';'))
        if (!part.empty()) out.push_back(std::ranges::to<string>(part));
    return out;
}

// The first code point of a UTF-8 string, 0 for an empty one.
char32_t first_code_point(string_view s) {
    if (s.empty()) return 0;
    const std::size_t len = std::min<std::size_t>(core::utf8::next(s, 0), 4);
    char32_t cp = static_cast<unsigned char>(s[0]);
    if (len > 1) cp &= 0xFFu >> (len + 1);
    for (std::size_t i = 1; i < len; ++i) cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
    return cp;
}

// "#pop(N)", N of one or two digits, is N pops; a bare "#pop" is one. Returns the pops and the text it covers.
std::pair<int, std::size_t> pop_token(string_view s) {
    constexpr std::size_t bare = 4;
    const auto digit = [&](std::size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
    if (s.size() > bare + 2 && s[bare] == '(' && digit(bare + 1)) {
        const bool two = digit(bare + 2);
        const std::size_t close = bare + (two ? 3 : 2);
        if (close < s.size() && s[close] == ')') {
            const int n = s[bare + 1] - '0';
            return {two ? n * 10 + (s[bare + 2] - '0') : n, close + 1};
        }
    }
    return {1, bare};
}

// "" stays, "#pop#pop!Name" is two pops and then Name, "#pop(3)" three pops, "A!B" pushes A then B,
// "Name##Def" keeps its raw text.
ContextSwitch parse_switch(string_view s) {
    if (s.empty() || s == "#stay") return {};
    ContextSwitch out;
    while (s.starts_with("#pop")) {
        const auto [pops, length] = pop_token(s);
        out.pops += pops;
        s.remove_prefix(length);
    }
    if (s.starts_with('!')) s.remove_prefix(1);
    out.push = string(s);
    return out;
}

// Entity declarations of a DOCTYPE: <!ENTITY name "value">
struct Entity {
    string name, value;
};

std::vector<Entity> entities_in(string_view xml) {
    constexpr string_view tag = "<!ENTITY ";
    std::vector<Entity> out;
    for (auto at = xml.find(tag); at != npos; at = xml.find(tag, at + 1)) {
        const auto rest = xml.substr(at + tag.size());
        const auto name_end = rest.find(' ');
        if (name_end == npos) continue;
        const auto open = rest.find_first_of("\"'", name_end);
        if (open == npos) continue;
        const auto close = rest.find(rest[open], open + 1);
        if (close == npos) continue;
        out.push_back({string(rest.substr(0, name_end)), string(rest.substr(open + 1, close - open - 1))});
    }
    return out;
}

// KDE definitions declare few entities; the bounds keep a hostile file from blowing up the text.
constexpr std::size_t max_entities = 1000;
constexpr std::size_t max_expansion_factor = 4;
constexpr std::size_t min_expanded_bytes = 1024 * 1024;   // a small definition may reuse its entities many times
constexpr std::size_t max_expanded_bytes = 8 * 1024 * 1024;
constexpr std::size_t max_entity_depth = 16;

bool is_name_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.';
}

// The name of the entity reference `&name;` that starts at amp, or empty when there is none.
string_view reference_name(string_view xml, std::size_t amp) {
    auto end = amp + 1;
    while (end < xml.size() && is_name_char(xml[end])) ++end;
    const bool closed = end < xml.size() && xml[end] == ';' && end > amp + 1;
    return closed ? xml.substr(amp + 1, end - amp - 1) : string_view{};
}

using EntityMap = std::map<string, string, std::less<>>;

// What the expansion has produced so far, and what it may still cost: every reference counts as one byte,
// so entities that multiply into nothing stop too.
struct Expansion {
    const EntityMap& entities;
    std::size_t limit;
    string out;
    std::size_t references = 0;

    bool within_limit() const { return out.size() + references <= limit; }
};

// A quote in an entity's value must not end the attribute the value lands in: an XML parser
// substitutes a value after it has found the end of the attribute, this textual pass before.
void append_escaped(string& out, string_view text) {
    for (const char c : text) {
        if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&apos;";
        else out.push_back(c);
    }
}

// Appends `text` with its entity references replaced, the replacement text in turn.
// False when the output passes the limit or the entities nest too deeply (they refer to each other).
bool expand_into(Expansion& x, string_view text, std::size_t depth) {
    for (std::size_t pos = 0; pos < text.size();) {
        const auto amp = text.find('&', pos);
        const auto plain = text.substr(pos, amp - pos);
        if (depth == 0) x.out.append(plain); else append_escaped(x.out, plain);
        if (amp == npos) break;
        const auto name = reference_name(text, amp);
        const auto entity = x.entities.find(name);
        if (entity == x.entities.end()) {
            x.out += '&';
            pos = amp + 1;
        } else {
            ++x.references;
            if (depth >= max_entity_depth || !expand_into(x, entity->second, depth + 1)) return false;
            pos = amp + name.size() + 2;
        }
        if (!x.within_limit()) return false;
    }
    return true;
}

// pugixml does not expand entities declared in a DOCTYPE, so they are substituted before parsing.
// Nullopt (and `error`) when there are too many entities, they nest too deeply, or the result is larger
// than four times the input (but at least 1 MB), or 8 MB, whichever is smaller.
std::optional<string> expand_entities(string_view xml, string& error) {
    const auto declared = entities_in(xml);
    if (declared.size() > max_entities) {
        error = "more than 1000 entity declarations";
        return std::nullopt;
    }
    EntityMap by_name;
    for (const auto& [name, value] : declared) by_name.emplace(name, value);
    const std::size_t limit = std::min(std::max(max_expansion_factor * xml.size(), min_expanded_bytes), max_expanded_bytes);
    Expansion x{by_name, limit, {}};
    if (expand_into(x, xml, 0)) return std::move(x.out);
    error = "entity expansion is larger than the limit, or the entities refer to each other";
    return std::nullopt;
}

// KDE nests a rule's children one level deep (Int, then its suffix rules). Deeper rules are dropped,
// so a hostile file cannot exhaust the stack.
constexpr int max_rule_depth = 2;

Rule read_rule(pugi::xml_node n, RuleKind kind, int depth);

std::vector<Rule> read_rules(pugi::xml_node parent, int depth) {
    std::vector<Rule> out;
    for (const auto child : parent.children())
        if (const auto kind = rule_kind_of(child.name())) out.push_back(read_rule(child, *kind, depth));
    return out;
}

Rule read_rule(pugi::xml_node n, RuleKind kind, int depth) {
    Rule r;
    r.kind = kind;
    r.attribute = n.attribute("attribute").as_string();
    r.context = parse_switch(n.attribute("context").as_string());
    r.string = n.attribute("String").as_string();
    r.char0 = first_code_point(n.attribute("char").as_string());
    r.char1 = first_code_point(n.attribute("char1").as_string());
    r.has_insensitive = static_cast<bool>(n.attribute("insensitive"));
    r.insensitive = is_true(n.attribute("insensitive"));
    r.dynamic = is_true(n.attribute("dynamic"));
    r.look_ahead = is_true(n.attribute("lookAhead"));
    r.first_non_space = is_true(n.attribute("firstNonSpace"));
    r.minimal = is_true(n.attribute("minimal"));
    r.column = n.attribute("column").as_int(-1);
    if (kind == RuleKind::IncludeRules) r.include = n.attribute("context").as_string();
    r.include_attrib = is_true(n.attribute("includeAttrib"));
    r.weak_delimiters = n.attribute("weakDeliminator").as_string();
    r.additional_delimiters = n.attribute("additionalDeliminator").as_string();
    if (depth < max_rule_depth) r.children = read_rules(n, depth + 1);
    return r;
}

Context read_context(pugi::xml_node n) {
    Context c;
    c.name = n.attribute("name").as_string();
    c.attribute = n.attribute("attribute").as_string();
    c.line_end = parse_switch(n.attribute("lineEndContext").as_string());
    c.line_empty = parse_switch(n.attribute("lineEmptyContext").as_string());
    c.fallthrough = parse_switch(n.attribute("fallthroughContext").as_string());
    // KDE 5.62 made the fallthrough attribute always true: a non-#stay fallthroughContext is the switch.
    const string_view fallthrough = n.attribute("fallthroughContext").as_string();
    c.has_fallthrough = !fallthrough.empty() && fallthrough != "#stay";
    c.stop_empty_line_loop = is_true(n.attribute("stopEmptyLineContextSwitchLoop"));
    c.rules = read_rules(n, 0);
    return c;
}

ItemData read_item_data(pugi::xml_node n) {
    return {n.attribute("name").as_string(), style_of(n.attribute("defStyleNum").as_string())};
}

void read_list(pugi::xml_node n, Definition& d) {
    const string name = n.attribute("name").as_string();
    auto& items = d.keyword_lists[name];
    for (const auto item : n.children("item")) items.emplace_back(trim(item.text().as_string()));
    auto& includes = d.list_includes[name];
    for (const auto include : n.children("include")) includes.emplace_back(trim(include.text().as_string()));
}

void read_keywords(pugi::xml_node n, Definition& d) {
    if (n.attribute("casesensitive")) d.case_sensitive = is_true(n.attribute("casesensitive"));
    d.weak_delimiters = n.attribute("weakDeliminator").as_string();
    d.additional_delimiters = n.attribute("additionalDeliminator").as_string();
}

CommentMarks read_comments(pugi::xml_node comments) {
    CommentMarks marks;
    for (const auto comment : comments.children("comment")) {
        const string_view name = comment.attribute("name").as_string();
        if (name == "singleLine") marks.line = comment.attribute("start").as_string();
        if (name != "multiLine") continue;
        marks.open = comment.attribute("start").as_string();
        marks.close = comment.attribute("end").as_string();
    }
    return marks;
}

void read_highlighting(pugi::xml_node hl, Definition& d) {
    for (const auto list : hl.children("list")) read_list(list, d);
    for (const auto context : hl.child("contexts").children("context")) d.contexts.push_back(read_context(context));
    for (const auto item : hl.child("itemDatas").children("itemData")) d.item_datas.push_back(read_item_data(item));
}

Definition read_header(pugi::xml_node lang) {
    Definition d;
    d.name = lang.attribute("name").as_string();
    d.section = lang.attribute("section").as_string();
    d.extensions = split_semicolons(lang.attribute("extensions").as_string());
    d.mimetypes = split_semicolons(lang.attribute("mimetype").as_string());
    d.priority = lang.attribute("priority").as_int(0);
    d.version = lang.attribute("version").as_int(0);
    d.license = lang.attribute("license").as_string();
    return d;
}

Definition read_definition(pugi::xml_node lang) {
    Definition d = read_header(lang);
    read_keywords(lang.child("general").child("keywords"), d);
    d.comments = read_comments(lang.child("general").child("comments"));
    read_highlighting(lang.child("highlighting"), d);
    return d;
}

// The document up to the end of the <language> start tag, closed: the DOCTYPE with its entities and the header
// attributes, without the contexts that make up nearly all of a definition.
string header_prefix(string_view xml) {
    const auto start = xml.find("<language");
    if (start == npos) return string(xml);
    char quote = 0;
    for (std::size_t i = start; i < xml.size(); ++i) {
        if (quote) quote = xml[i] == quote ? 0 : quote;
        else if (xml[i] == '"' || xml[i] == '\'') quote = xml[i];
        else if (xml[i] == '>') {
            const string_view tag = xml.substr(0, i + 1);
            return string(tag) + (tag.ends_with("/>") ? "" : "</language>");
        }
    }
    return string(xml);
}

// Parses the document and hands its <language> element to `read`.
template <class Read>
std::optional<Definition> with_language(string_view xml, string* error, Read read) {
    string why;
    const auto expanded = expand_entities(xml, why);
    if (!expanded) {
        if (error) *error = why;
        return std::nullopt;
    }
    pugi::xml_document doc;
    const auto result = doc.load_buffer(expanded->data(), expanded->size());
    if (!result) {
        if (error) *error = result.description();
        return std::nullopt;
    }
    const auto lang = doc.child("language");
    if (!lang) {
        if (error) *error = "no <language> element";
        return std::nullopt;
    }
    return read(lang);
}

} // namespace

std::optional<Definition> parse_definition(string_view xml, string* error) {
    return with_language(xml, error, read_definition);
}

std::optional<Definition> parse_header(string_view xml) {
    const string head = header_prefix(xml);
    return with_language(head, nullptr, read_header);
}

} // namespace prism::text::syntax
