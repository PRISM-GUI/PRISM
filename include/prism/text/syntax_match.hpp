#pragma once

#include <prism/text/syntax.hpp>

#include <cstddef>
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
};

struct Pattern;

// Compiled rule data, kept between calls: one PCRE2 pattern per RegExpr rule and one word set per
// keyword rule, keyed by the rule's address. Keep one per loaded definition, and do not outlive it.
class Compiled {
public:
    Compiled();
    ~Compiled();
    Compiled(const Compiled&) = delete;
    Compiled& operator=(const Compiled&) = delete;

    // The pattern of a RegExpr rule with %1..%9 replaced by captures (dynamic rules compile each
    // time). nullptr when it does not compile; a static pattern that fails is reported once.
    [[nodiscard]] std::shared_ptr<const Pattern> pattern(const Rule& rule, std::span<const std::string> captures) const;

    // The words of a keyword rule's list and of the lists it includes. Lowercase when the definition
    // is case-insensitive.
    [[nodiscard]] const std::set<std::string, std::less<>>& keywords(const Definition& def, const Rule& rule) const;

private:
    struct Cache;
    std::unique_ptr<Cache> cache_;
};

// The match of `rule` starting exactly at `column`, or nullopt. IncludeRules never match here: the
// engine splices their contexts in instead.
[[nodiscard]] std::optional<Match> match_rule(const Rule& rule, const Definition& def, std::string_view line,
                                              std::size_t column, std::span<const std::string> captures,
                                              const Compiled& compiled);

} // namespace prism::text::syntax::match_detail
