#include <prism/text/line_edits.hpp>

#include <prism/core/utf8.hpp>

#include <algorithm>
#include <numeric>
#include <string_view>
#include <vector>

namespace prism::text {
namespace {

using Selections = std::vector<Selection>;

struct Lines {
    std::size_t first, last;   // both included
};

Lines lines_of(const Selection& s) {
    const Position begin = std::min(s.anchor, s.caret), end = std::max(s.anchor, s.caret);
    return {begin.block, end.block - (end.byte == 0 && end.block > begin.block ? 1 : 0)};
}

std::size_t margin_of(std::string_view line) { return leading_space(line).size(); }

bool blank(std::string_view line) { return margin_of(line) == line.size(); }

// The lines with something on them; all of them when none has.
std::vector<std::size_t> written(const Document& doc, Lines lines) {
    std::vector<std::size_t> every, some;
    for (std::size_t i = lines.first; i <= lines.last; ++i) {
        every.push_back(i);
        if (!blank(doc[i].text)) some.push_back(i);
    }
    return some.empty() ? every : some;
}

// `p` after the bytes [at, at + removed) of its line became `added` others. What is typed at the very place of a
// lone caret goes before it; the start of a selection stays.
Position moved(Position p, const Range& edit, std::size_t added, bool alone) {
    if (p.block != edit.begin.block || p.byte < edit.begin.byte || (p.byte == edit.begin.byte && !alone)) return p;
    return {p.block, (p.byte > edit.end.byte ? p.byte - edit.end.byte : 0) + edit.begin.byte + (p.byte >= edit.end.byte ? added : 0)};
}

Selection moved(const Selection& s, const Range& edit, std::size_t added) {
    const bool alone = s.anchor == s.caret;
    return {moved(s.anchor, edit, added, alone), moved(s.caret, edit, added, alone)};
}

Selections replace_in_lines(Document& doc, Selections all, const std::vector<Range>& edits, std::string_view with) {
    for (Selection& s : all)
        for (const Range& e : edits) s = moved(s, e, with.size());
    doc.replace_each(edits, with);
    return all;
}

// The same for one of several edits that undo together.
Selections replace_one(Document& doc, Selections all, const Range& edit, std::string_view with) {
    doc.replace(edit, with);
    for (Selection& s : all) s = moved(s, edit, with.size());
    return all;
}

Selections indent(Document& doc, Selections s, Lines lines) {
    std::vector<Range> edits;
    for (const std::size_t i : written(doc, lines)) edits.push_back({{i, 0}, {i, 0}});
    return replace_in_lines(doc, s, edits, indent_at(doc, {lines.first, 0}));
}

Selections unindent(Document& doc, Selections s, Lines lines) {
    std::vector<Range> edits;
    for (std::size_t i = lines.first; i <= lines.last; ++i) {
        const std::string& line = doc[i].text;
        std::size_t n = 0;
        while (n < line.size() && line[n] == ' ' && n < static_cast<std::size_t>(doc.indent().width)) ++n;
        if (n == 0 && line.starts_with('\t')) n = 1;
        if (n > 0) edits.push_back({{i, 0}, {i, n}});
    }
    return edits.empty() ? s : replace_in_lines(doc, s, edits, "");
}

// How much of `line` from `at` the mark takes, with the space after it; 0 without it.
std::size_t mark_size(std::string_view line, std::size_t at, std::string_view mark) {
    if (!line.substr(at).starts_with(mark)) return 0;
    return mark.size() + (line.substr(at + mark.size()).starts_with(' ') ? 1 : 0);
}

Selections line_comments(Document& doc, Selections s, Lines lines, const std::string& mark) {
    const auto rows = written(doc, lines);
    std::vector<Range> marked;
    std::size_t column = std::string::npos;
    for (const std::size_t i : rows) {
        const std::size_t at = margin_of(doc[i].text);
        column = std::min(column, at);
        if (const std::size_t n = mark_size(doc[i].text, at, mark)) marked.push_back({{i, at}, {i, at + n}});
    }
    if (marked.size() == rows.size()) return replace_in_lines(doc, s, marked, "");
    std::vector<Range> edits;
    for (const std::size_t i : rows) edits.push_back({{i, column}, {i, column}});
    return replace_in_lines(doc, s, edits, mark + " ");
}

// A language with no comment to the line's end: one comment around the lines.
Selections block_comment(Document& doc, Selections s, Lines lines, const CommentMarks& marks) {
    const auto rows = written(doc, lines);
    const std::string &top = doc[rows.front()].text, &bottom = doc[rows.back()].text;
    const Position open{rows.front(), margin_of(top)};
    const Position close{rows.back(), bottom.find_last_not_of(" \t") == std::string::npos ? bottom.size() : bottom.find_last_not_of(" \t") + 1};
    const std::size_t opened = mark_size(top, open.byte, marks.open);
    const bool closed = std::string_view(bottom).substr(0, close.byte).ends_with(marks.close)
                     && (open.block != close.block || close.byte >= open.byte + opened + marks.close.size());
    if (opened == 0 || !closed) {
        s = replace_one(doc, s, {close, close}, " " + marks.close);
        return replace_one(doc, s, {open, open}, marks.open + " ");
    }
    std::size_t from = close.byte - marks.close.size();
    if (from > 0 && bottom[from - 1] == ' ' && (open.block != close.block || from > open.byte + opened)) --from;
    s = replace_one(doc, s, {{close.block, from}, close}, "");
    return replace_one(doc, s, {open, {open.block, open.byte + opened}}, "");
}

Selections comment(Document& doc, Selections s, Lines lines, const CommentMarks& marks) {
    if (!marks.line.empty()) return line_comments(doc, s, lines, marks.line);
    if (!marks.open.empty() && !marks.close.empty()) return block_comment(doc, s, lines, marks);
    return s;
}

Position end_of(const Document& doc, std::size_t line) { return {line, doc[line].text.size()}; }

Selections shifted(Selections all, std::ptrdiff_t by) {
    for (Selection& s : all)
        for (Position* p : {&s.anchor, &s.caret}) p->block = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(p->block) + by);
    return all;
}

// What a closed fold under the last line hides goes with it.
Lines with_folded(const Document& doc, Lines lines) {
    if (lines.last + 1 < doc.size())
        if (const Fold* f = doc.fold_at(lines.last + 1); f && f->of_section) lines.last = f->first + f->count - 1;
    return lines;
}

Selections move_up(Document& doc, Selections s, Lines lines) {
    lines = with_folded(doc, lines);
    if (lines.first == 0) return s;
    const std::string above = doc[lines.first - 1].text;
    doc.insert(end_of(doc, lines.last), "\n" + above);
    doc.erase({{lines.first - 1, 0}, {lines.first, 0}});
    return shifted(s, -1);
}

Selections move_down(Document& doc, Selections s, Lines lines) {
    lines = with_folded(doc, lines);
    if (lines.last + 1 >= doc.size()) return s;
    const std::string below = doc[lines.last + 1].text;
    doc.erase({end_of(doc, lines.last), end_of(doc, lines.last + 1)});
    doc.insert({lines.first, 0}, below + "\n");
    return shifted(s, 1);
}

Selections duplicate(Document& doc, Selections s, Lines lines) {
    lines = with_folded(doc, lines);
    doc.insert(end_of(doc, lines.last), "\n" + doc.text({{lines.first, 0}, end_of(doc, lines.last)}));
    return shifted(s, static_cast<std::ptrdiff_t>(lines.last - lines.first + 1));
}

Selections remove(Document& doc, Selections s, Lines lines) {
    lines = with_folded(doc, lines);
    if (lines.last + 1 < doc.size()) doc.erase({{lines.first, 0}, {lines.last + 1, 0}});
    else if (lines.first > 0) doc.erase({end_of(doc, lines.first - 1), end_of(doc, lines.last)});
    else doc.erase({{0, 0}, doc.end()});
    const std::size_t line = std::min(lines.first, doc.size() - 1);
    for (Selection& one : s) one.caret = one.anchor = {line, core::utf8::snap(doc[line].text, std::min(one.caret.byte, doc[line].text.size()))};
    return s;
}

Selections edit_group(Document& doc, Selections s, Lines lines, LineEdit what, const CommentMarks& marks) {
    switch (what) {
    case LineEdit::indent: return indent(doc, std::move(s), lines);
    case LineEdit::unindent: return unindent(doc, std::move(s), lines);
    case LineEdit::comment: return comment(doc, std::move(s), lines, marks);
    case LineEdit::move_up: return move_up(doc, std::move(s), lines);
    case LineEdit::move_down: return move_down(doc, std::move(s), lines);
    case LineEdit::duplicate: return duplicate(doc, std::move(s), lines);
    case LineEdit::remove: return remove(doc, std::move(s), lines);
    }
    return s;
}

// Selections whose lines are the same or follow each other: edited as one.
struct Group {
    Lines lines;
    std::vector<std::size_t> members;   // indices of selections
};

std::vector<Group> groups_of(const Selections& all) {
    std::vector<std::size_t> order(all.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::sort(order, {}, [&](std::size_t i) { return lines_of(all[i]).first; });
    std::vector<Group> groups;
    for (const std::size_t i : order) {
        const Lines lines = lines_of(all[i]);
        if (groups.empty() || lines.first > groups.back().lines.last + 1) groups.push_back({lines, {}});
        groups.back().lines.last = std::max(groups.back().lines.last, lines.last);
        groups.back().members.push_back(i);
    }
    return groups;
}

Selections picked(const Selections& all, const std::vector<std::size_t>& members) {
    Selections out;
    for (const std::size_t i : members) out.push_back(all[i]);
    return out;
}

void put_back(Selections& all, const std::vector<std::size_t>& members, const Selections& edited) {
    for (std::size_t k = 0; k < members.size(); ++k) all[members[k]] = edited[k];
}

} // namespace

std::string_view leading_space(std::string_view line) {
    const std::size_t code = line.find_first_not_of(" \t");
    return line.substr(0, code == std::string_view::npos ? line.size() : code);
}

std::string indent_at(const Document& doc, Position at) {
    if (doc.indent().tabs) return "\t";
    const auto width = static_cast<std::size_t>(doc.indent().width);
    std::size_t column = 0;
    const std::string& line = doc[at.block].text;
    for (std::size_t i = 0; i < at.byte; i = core::utf8::next(line, i)) column += line[i] == '\t' ? width - column % width : 1;
    return std::string(width - column % width, ' ');
}

Selection edit_lines(Document& doc, Selection s, LineEdit what, const CommentMarks& marks) {
    return edit_lines_each(doc, Selections{s}, what, marks).front();
}

std::vector<Selection> edit_lines_each(Document& doc, std::vector<Selection> all, LineEdit what, const CommentMarks& marks) {
    const auto groups = groups_of(all);
    doc.break_undo_group();
    doc.together({}, [&] {
        for (auto g = groups.rbegin(); g != groups.rend(); ++g) {   // from the last: the lines above stay where they are
            const auto before = static_cast<std::ptrdiff_t>(doc.size());
            put_back(all, g->members, edit_group(doc, picked(all, g->members), g->lines, what, marks));
            const auto grown = static_cast<std::ptrdiff_t>(doc.size()) - before;
            for (auto below = groups.rbegin(); below != g; ++below)
                put_back(all, below->members, shifted(picked(all, below->members), grown));
        }
        return std::vector<Range>{};
    });
    doc.break_undo_group();
    return all;
}

} // namespace prism::text
