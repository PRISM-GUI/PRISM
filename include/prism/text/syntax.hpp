#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// KDE syntax definitions (the XML files of KSyntaxHighlighting, syntax-highlighting.org), read into
// a plain model. Nothing here highlights text yet: the engine that runs these contexts over a
// document comes after the model. Only the files' own format is read; PRISM's style names stand in
// for KDE's default styles.
//
//   auto def = syntax::parse_definition(xml_text);
//   if (def) use(def->contexts);
namespace prism::text::syntax {

// KDE's default styles (dsNormal ... dsError), in KDE's order.
enum class DefaultStyle : std::uint8_t {
    normal, keyword, function, variable, control_flow, operator_, built_in, extension, preprocessor,
    attribute, character, special_char, string, verbatim_string, special_string, import, data_type,
    dec_val, base_n, floating, constant, comment, documentation, annotation, comment_var,
    region_marker, information, warning, alert, others, error,
};

// An item data: a named style of a definition, mapped to one of KDE's default styles.
struct ItemData {
    std::string name;
    DefaultStyle style = DefaultStyle::normal;
};

// One element of a context's rule list, named as in KDE's language.xsd.
enum class RuleKind : std::uint8_t {
    DetectChar, Detect2Chars, AnyChar, StringDetect, WordDetect, RegExpr, keyword, Int, Float,
    HlCOct, HlCHex, HlCStringChar, HlCChar, RangeDetect, LineContinue, DetectSpaces,
    DetectIdentifier, IncludeRules,
};

// Where a rule or a context goes next: drop `pops` contexts, then enter the context named `push`.
// `push` keeps KDE's raw target ("Name", "Name##Def") until the engine resolves it.
struct ContextSwitch {
    int pops = 0;
    std::string push;

    bool operator==(const ContextSwitch&) const = default;
};

struct Rule {
    RuleKind kind = RuleKind::DetectChar;
    std::string attribute;
    ContextSwitch context;
    std::string string;                 // String, or a keyword list's name (keyword)
    char32_t char0 = 0, char1 = 0;
    bool insensitive = false, dynamic = false, look_ahead = false, first_non_space = false, minimal = false;
    int column = -1;
    std::string include;                // IncludeRules: the context it includes
    bool include_attrib = false;        // IncludeRules: matches take the host context's attribute
    std::string weak_delimiters, additional_delimiters;
    std::vector<Rule> children;         // nested rules, e.g. the suffix rules under Int
};

struct Context {
    std::string name;
    std::string attribute;
    ContextSwitch line_end, line_empty, fallthrough;
    bool has_fallthrough = false;
    std::vector<Rule> rules;
};

struct Definition {
    std::string name, section;
    std::vector<std::string> extensions, mimetypes;
    int priority = 0;
    int version = 0;
    std::string license;
    bool case_sensitive = true;
    std::string weak_delimiters, additional_delimiters;
    std::map<std::string, std::vector<std::string>> keyword_lists, list_includes;
    std::vector<Context> contexts;
    std::vector<ItemData> item_datas;
};

// The whole definition. On a malformed file: nullopt, and `error` (when given) says why.
[[nodiscard]] std::optional<Definition> parse_definition(std::string_view xml, std::string* error = nullptr);

// The header only (name, section, extensions, mimetypes, priority, version, license): no contexts.
[[nodiscard]] std::optional<Definition> parse_header(std::string_view xml);

} // namespace prism::text::syntax
