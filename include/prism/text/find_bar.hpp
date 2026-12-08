#pragma once

#include <prism/text/find.hpp>
#include <prism/ui/text_edit.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// The find bar's state and logic, with no widget (text::Editor shows it). The query and the
// replacement are UTF-8 text edits; matches are byte ranges on character boundaries.
namespace prism::text {

struct FindBar {
    enum class Focus { query, replacement, text };
    ui::TextEdit query{}, replacement{};
    FindOptions options{.case_sensitive = false};
    bool replacing = false;   // the second row shown
    Focus focus = Focus::query;
    std::vector<Range> matches{};   // at most find_limit, until step walks past the end
    std::optional<std::size_t> current{};
};

// Matches found again for the query; current = the first at or after `from` (wrapping), none if no matches.
void refresh(FindBar& bar, const Document& doc, Position from);

// Matches found again after an edit, keeping the current match's index when it still exists (clamped).
void refresh_keep(FindBar& bar, const Document& doc);

// Next (+1) or previous (-1), wrapping. No-op with no matches. Past the end of a capped list it
// finds the rest of the matches instead of wrapping.
// simplify: stepping back from the first match of a capped list wraps to the last of the list;
// the true last match needs a full search.
void step(FindBar& bar, const Document& doc, int direction);

// "3 of 12", "No results", "10000+" when capped, "" for an empty query.
[[nodiscard]] std::string count_label(const FindBar& bar);

// Replace the current match, then current = the next match after it. False when fuzzy or none.
bool replace_current(FindBar& bar, Document& doc);

// Every match (not only the listed ones), one undo step; returns how many (0 when fuzzy).
std::size_t replace_every(FindBar& bar, Document& doc);

} // namespace prism::text
