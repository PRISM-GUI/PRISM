#pragma once

#include <prism/text/syntax.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Matching one KDE rule at one column of a line. Internal: the highlighting engine calls match_rule
// at each column. Columns and lengths are bytes of UTF-8.
namespace prism::text::syntax::match_detail {

struct Match {
    std::size_t length = 0;
    std::vector<std::string> captures;   // a RegExpr's groups 1..n, for dynamic rules further down
    bool empty = false;                  // a RegExpr matched no text (a lookAhead's length is 0 either way)
};

struct Pattern;

// Compiled rule data, kept between calls: one PCRE2 pattern per RegExpr rule and one word set per
// keyword rule, keyed by the rule's address. Keep one per loaded definition, and do not outlive it.
class Compiled {
public:
    // Finds the definition a `list##Name` keyword list is in; null when there is none.
    using DefinitionLookup = std::function<const Definition*(std::string_view name)>;

    explicit Compiled(DefinitionLookup lookup = {});
    ~Compiled();
    Compiled(const Compiled&) = delete;
    Compiled& operator=(const Compiled&) = delete;

    // The pattern of a RegExpr rule with %1..%9 replaced by captures. nullptr when it does not
    // compile; each failing pattern text is reported once.
    [[nodiscard]] std::shared_ptr<const Pattern> pattern(const Rule& rule, std::span<const std::string> captures) const;

    // The words of a keyword rule's list and of the lists it includes, also in other definitions
    // (`list##Name`). Lowercase when the definition is case-insensitive.
    [[nodiscard]] const std::set<std::string, std::less<>>& keywords(const Definition& def, const Rule& rule) const;

private:
    struct Cache;
    std::unique_ptr<Cache> cache_;
    DefinitionLookup lookup_;
};

// The match of `rule` starting exactly at `column`, or nullopt. IncludeRules never match here: the
// engine splices their contexts in instead.
[[nodiscard]] std::optional<Match> match_rule(const Rule& rule, const Definition& def, std::string_view line,
                                              std::size_t column, std::span<const std::string> captures,
                                              const Compiled& compiled, bool utf_checked = false);

// After match_rule found nothing at `column`: the first column where `rule` can match next. `column`
// itself when unknown, npos when it cannot match anywhere on this line. KDE's "skip offsets": the
// engine does not retry a keyword inside the word it just rejected, nor a regex before its next hit.
[[nodiscard]] std::size_t next_candidate(const Rule& rule, const Definition& def, std::string_view line,
                                         std::size_t column, std::span<const std::string> captures,
                                         const Compiled& compiled, bool utf_checked = false);

// `line` with each byte that is not valid UTF-8 replaced by '?' (same length, so columns stay), or
// nullopt when it is valid already. A line passed through this may be matched with `utf_checked`
// true: PCRE2 then skips validating the whole line on every call, which is quadratic on a long one.
[[nodiscard]] std::optional<std::string> utf8_sanitized(std::string_view line);

} // namespace prism::text::syntax::match_detail
