#include <prism/text/syntax.hpp>

#include <prism/core/utf8.hpp>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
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

// "" stays, "#pop#pop!Name" is two pops and then Name, "Name##Def" keeps its raw text.
ContextSwitch parse_switch(string_view s) {
    if (s.empty() || s == "#stay") return {};
    ContextSwitch out;
    while (s.starts_with("#pop")) {
        ++out.pops;
        s.remove_prefix(4);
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

void replace_all(string& s, const string& from, const string& to) {
    for (auto at = s.find(from); at != npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
}

// pugixml does not expand entities declared in a DOCTYPE, so they are substituted before parsing.
string expand_entities(string xml) {
    for (const auto& [name, value] : entities_in(xml)) replace_all(xml, "&" + name + ";", value);
    return xml;
}

Rule read_rule(pugi::xml_node n, RuleKind kind);

std::vector<Rule> read_rules(pugi::xml_node parent) {
    std::vector<Rule> out;
    for (const auto child : parent.children())
        if (const auto kind = rule_kind_of(child.name())) out.push_back(read_rule(child, *kind));
    return out;
}

Rule read_rule(pugi::xml_node n, RuleKind kind) {
    Rule r;
    r.kind = kind;
    r.attribute = n.attribute("attribute").as_string();
    r.context = parse_switch(n.attribute("context").as_string());
    r.string = n.attribute("String").as_string();
    r.char0 = first_code_point(n.attribute("char").as_string());
    r.char1 = first_code_point(n.attribute("char1").as_string());
    r.insensitive = is_true(n.attribute("insensitive"));
    r.dynamic = is_true(n.attribute("dynamic"));
    r.look_ahead = is_true(n.attribute("lookAhead"));
    r.first_non_space = is_true(n.attribute("firstNonSpace"));
    r.minimal = is_true(n.attribute("minimal"));
    r.column = n.attribute("column").as_int(-1);
    if (kind == RuleKind::IncludeRules) r.include = n.attribute("context").as_string();
    r.children = read_rules(n);
    return r;
}

Context read_context(pugi::xml_node n) {
    Context c;
    c.name = n.attribute("name").as_string();
    c.attribute = n.attribute("attribute").as_string();
    c.line_end = parse_switch(n.attribute("lineEndContext").as_string());
    c.line_empty = parse_switch(n.attribute("lineEmptyContext").as_string());
    c.fallthrough = parse_switch(n.attribute("fallthroughContext").as_string());
    c.has_fallthrough = is_true(n.attribute("fallthrough"));
    c.rules = read_rules(n);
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
    read_highlighting(lang.child("highlighting"), d);
    return d;
}

// Parses the document and hands its <language> element to `read`.
template <class Read>
std::optional<Definition> with_language(string_view xml, string* error, Read read) {
    pugi::xml_document doc;
    const string expanded = expand_entities(string(xml));
    const auto result = doc.load_string(expanded.c_str());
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
    return with_language(xml, nullptr, read_header);
}

} // namespace prism::text::syntax
