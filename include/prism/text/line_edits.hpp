#pragma once

#include <prism/text/document.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace prism::text {

struct Selection {
    Position anchor{}, caret{};
    bool operator==(const Selection&) const = default;
};

// Edits the whole lines a selection touches, or the caret's; a selection that ends before a line's first
// character does not touch that line. One undo step. Returns the selection, on the same text as before (on the
// copy after `duplicate`). `comment` puts the lines in comments, or takes them out when they all are; without
// marks it does nothing.
//
//   auto [anchor, caret] = text::edit_lines(doc, {{3, 0}, {5, 0}}, text::LineEdit::indent);
Selection edit_lines(Document& doc, Selection selection, LineEdit what, const CommentMarks& marks = {});
// The same for several selections, in any order: lines more than one touches, or that follow each other, are
// edited once, together. One undo step for all.
std::vector<Selection> edit_lines_each(Document& doc, std::vector<Selection> selections, LineEdit what, const CommentMarks& marks = {});

// The indentation typed at a column: a tab, or the spaces up to the next stop.
[[nodiscard]] std::string indent_at(const Document& doc, Position at);

// The spaces and tabs a line starts with: what a new line under, or a snippet on, that one starts with.
[[nodiscard]] std::string_view leading_space(std::string_view line);

} // namespace prism::text
