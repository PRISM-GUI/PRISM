#pragma once

#include <prism/text/highlight.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// KDE syntax definitions (the XML files of KSyntaxHighlighting, syntax-highlighting.org), read into
// a plain model, and KdeHighlighter, the engine that runs their contexts over text. PRISM's style
// names stand in for KDE's default styles.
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
    bool has_insensitive = false;       // the rule says insensitive, true or false: it overrides the definition's case sensitivity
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
    bool stop_empty_line_loop = false;   // stopEmptyLineContextSwitchLoop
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
    CommentMarks comments;
};

// The whole definition. On a malformed file: nullopt, and `error` (when given) says why.
[[nodiscard]] std::optional<Definition> parse_definition(std::string_view xml, std::string* error = nullptr);

// The header only (name, section, extensions, mimetypes, priority, version, license): no contexts.
[[nodiscard]] std::optional<Definition> parse_header(std::string_view xml);

// A stretch of a line in one item data (null: the context has no attribute), in bytes of the line.
// An empty line gives one empty run, in the item data of the context it ends in.
struct Run {
    std::size_t begin = 0, end = 0;
    const ItemData* item = nullptr;
};

// The definition a "##Name" include or a context switch names, or null when there is none.
using IncludeResolver = std::function<std::shared_ptr<const Definition>(std::string_view name)>;

// Highlights with a definition: the state is the stack of contexts the line ends in (and the
// captures of dynamic rules), interned to a number. Equal stacks give equal numbers.
// Follows KSyntaxHighlighting's AbstractHighlighter::highlightLine.
//
//   text::syntax::KdeHighlighter h(std::make_shared<const Definition>(*def));
//   auto state = h.highlight(line, 0, spans);
//
// Logic thread only: the interning tables and the compiled rules are mutated by const calls.
class KdeHighlighter final : public Highlighter {
public:
    explicit KdeHighlighter(std::shared_ptr<const Definition> def, IncludeResolver resolve = {});
    ~KdeHighlighter() override;

    State highlight(std::string_view line, State before, std::vector<Span>& out) const override;
    State runs(std::string_view line, State before, std::vector<Run>& out) const;
    [[nodiscard]] CommentMarks comment_marks() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// One definition of a repository: its header (for names and file globs), its file, and the parsed
// definition and highlighter, made on first use.
struct RepositoryEntry {
    Definition header;
    std::filesystem::path file;
    mutable bool parsed = false;
    mutable std::shared_ptr<const Definition> full;
    mutable std::unique_ptr<KdeHighlighter> highlighter;
};

// The KDE definitions of some folders, by name (case-insensitive) and by file name.
// Logic thread only: the parsed definitions and highlighters are cached in mutable members, with no lock.
// Holds `this` in each highlighter's resolver, so it cannot move.
class Repository {
public:
    Repository() = default;
    Repository(Repository&&) = delete;
    Repository& operator=(Repository&&) = delete;

    // Reads the headers of the *.xml files in `dir`. A file that does not read or parse is skipped. Added again, a
    // folder costs little: a file of the same size and date is not read a second time.
    void add_folder(const std::filesystem::path& dir);
    // Forgets the definitions of `dir`, added before with this path; those it stood in front of are back. The views
    // using one lose its colours.
    void remove_folder(const std::filesystem::path& dir);
    // The highlighter of the definition with this name, or null.
    [[nodiscard]] const KdeHighlighter* by_name(std::string_view name) const;
    // The name of the definition whose file globs match `file_name`; highest priority wins.
    [[nodiscard]] std::optional<std::string> name_for_file(std::string_view file_name) const;
    [[nodiscard]] std::vector<std::string> names() const;

private:
    struct FileStamp {
        std::uintmax_t size;
        std::filesystem::file_time_type written;
        bool operator==(const FileStamp&) const = default;
    };
    // Whether the file is new, or changed since it was read.
    [[nodiscard]] bool is_news(const std::filesystem::path& file);
    void retire_highlighters();
    void read_folder(const std::filesystem::path& dir);
    // The parsed definition with this name, or null (also for an unknown name).
    [[nodiscard]] std::shared_ptr<const Definition> definition(std::string_view name) const;

    std::map<std::string, RepositoryEntry, std::less<>> entries_;   // keyed by lowercase name
    std::map<std::filesystem::path::string_type, FileStamp> seen_;
    std::vector<std::filesystem::path> folders_;   // in the order they were added
    std::vector<std::unique_ptr<KdeHighlighter>> retired_;          // replaced ones, kept for open views
};

// The process's one repository, read by install_repository_lookup.
[[nodiscard]] Repository& repository();

// Makes text::highlighter (and so every code view) find the repository's definitions by name.
void install_repository_lookup();

} // namespace prism::text::syntax
