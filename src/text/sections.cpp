#include "sections.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace prism::text {

namespace {
std::size_t indent_width(const Document& doc) { return static_cast<std::size_t>(doc.indent().width); }

// Nothing for a blank line.
std::optional<std::size_t> indent_of(std::string_view line, std::size_t tab) {
    std::size_t at = 0;
    for (const char c : line) {
        if (c == '\t') at += tab - at % tab;
        else if (c == ' ') ++at;
        else return c == '\r' ? std::nullopt : std::optional{at};
    }
    return std::nullopt;
}

// What a line says of the sections: how far in it is, the braces it ends that were open before it, and those it leaves
// open for the lines after. A line leaves some open only when it ends with one, a comment aside: a brace in a text
// ("{") says nothing.
struct Shape {
    std::size_t indent = 0, ends = 0, opens = 0;
    bool operator==(const Shape&) const = default;
};

bool ends_with_brace(std::string_view line) {
    const std::size_t brace = line.rfind('{');
    if (brace == std::string_view::npos) return false;
    const std::string_view after = line.substr(brace + 1);
    const std::size_t next = after.find_first_not_of(" \t\r");
    return next == std::string_view::npos || after.substr(next).starts_with("//") || after.substr(next).starts_with("/*");
}

std::optional<Shape> shape_of(std::string_view line, std::size_t tab) {
    const auto indent = indent_of(line, tab);
    if (!indent) return std::nullopt;
    Shape shape{.indent = *indent};
    const bool starts_with_end = line[line.find_first_not_of(" \t")] == '}';
    for (const char c : line) {
        if (c == '{') ++shape.opens;
        else if (c == '}' && shape.opens > 0) --shape.opens;
        else if (c == '}') ++shape.ends;
    }
    if (!starts_with_end) shape.ends = 0;
    if (!ends_with_brace(line)) shape.opens = 0;
    return shape;
}

// A line whose followers may be under it: those further in, and with braces left open those as far in too, up to the
// one ending them (a namespace's content, a class's "public:"). `last_further_in`: where it ends if none does.
struct Open {
    std::size_t head = 0, indent = 0, braces = 0;
    std::optional<std::size_t> last_further_in{};
};

class SectionFinder {
public:
    void line(std::size_t at, const Shape& shape) {
        leave_further_in_than(shape.indent);
        end_braces(shape.indent, shape.ends);
        if (as_far_in(shape.indent) && open_.back().braces == 0) leave();
        if (as_far_in(shape.indent) && !open_.back().last_further_in) open_.back().last_further_in = last_;
        open_.push_back({at, shape.indent, shape.opens});
        last_ = at;
    }
    std::vector<Section> found() && {
        while (!open_.empty()) leave();
        std::ranges::sort(out_, {}, &Section::head);
        return std::move(out_);
    }

private:
    void add(std::size_t head, std::size_t end) {
        if (end > head) out_.push_back({.head = head, .count = end - head});
    }
    void leave() {
        add(open_.back().head, open_.back().last_further_in.value_or(last_));
        open_.pop_back();
    }
    void leave_further_in_than(std::size_t indent) {
        while (!open_.empty() && open_.back().indent > indent) leave();
    }
    bool as_far_in(std::size_t indent) const { return !open_.empty() && open_.back().indent == indent; }
    void end_braces(std::size_t indent, std::size_t ends) {
        while (ends > 0 && as_far_in(indent)) {
            Open& top = open_.back();
            const std::size_t ended = std::min(ends, top.braces);
            ends -= ended;
            top.braces -= ended;
            if (top.braces > 0) return;
            if (ended > 0) top.last_further_in.reset();   // all of it, up to here
            leave();
        }
    }

    std::vector<Section> out_;
    std::vector<Open> open_;
    std::size_t last_ = 0;   // the last line that is not blank
};
} // namespace

std::vector<Section> sections_by_indent(const Document& doc) {
    SectionFinder finder;
    const std::size_t tab = indent_width(doc);
    for (std::size_t i = 0; i < doc.size(); ++i)
        if (const auto shape = shape_of(doc[i].text, tab)) finder.line(i, *shape);
    return std::move(finder).found();
}

namespace {
std::string_view trimmed(std::string_view line) {
    const std::size_t from = line.find_first_not_of(" \t\r");
    if (from == std::string_view::npos) return {};
    return line.substr(from, line.find_last_not_of(" \t\r") + 1 - from);
}

bool is_lone_brace(std::string_view code) { return code.starts_with('{') && ends_with_brace(code); }

bool is_access(std::string_view code) {
    constexpr std::string_view words[] = {"public", "private", "protected", "signals", "Q_SIGNALS"};
    return code.ends_with(':') && std::ranges::any_of(words, [&](std::string_view word) { return code.starts_with(word); });
}

// What a brace on the next line can belong to: not the end of another statement, a comment or a directive.
bool may_name(std::string_view line) {
    const std::string_view code = trimmed(line.substr(0, line.find("//")));
    return !code.empty() && !std::string_view{";{},"}.contains(code.back()) && !std::string_view{"#/*"}.contains(code.front());
}

int unopened(std::string_view code) {
    return static_cast<int>(std::ranges::count(code, ')')) - static_cast<int>(std::ranges::count(code, '('));
}

std::optional<std::size_t> line_above(const Document& doc, std::size_t line) {
    while (line-- > 0)
        if (indent_of(doc[line].text, indent_width(doc))) return line;
    return std::nullopt;
}

// `line` goes on with what a line above began: it closes parentheses opened there, or is further in than the brace after it.
bool goes_on(std::string_view text, int unopened, std::optional<std::size_t> brace_indent, std::size_t tab) {
    if (unopened > 0) return true;
    const std::string_view code = trimmed(text);
    return brace_indent && (indent_of(text, tab).value_or(0) > *brace_indent || code.starts_with(',') || (code.starts_with(':') && !code.starts_with("::")));
}
} // namespace

std::optional<std::size_t> named_by(const Document& doc, std::size_t head) {
    const std::string_view text = doc[head].text;
    if (is_access(trimmed(text))) return std::nullopt;
    const std::size_t tab = indent_width(doc);
    std::optional<std::size_t> brace_indent, line = head;
    if (is_lone_brace(trimmed(text))) {
        brace_indent = indent_of(text, tab);
        line = line_above(doc, head);
        if (!line || !may_name(trimmed(doc[*line].text))) return std::nullopt;
    }
    const auto nearest = line;
    int open = unopened(doc[*line].text);
    while (goes_on(doc[*line].text, open, brace_indent, tab)) {
        line = line_above(doc, *line);
        if (!line || head - *line > furthest_name) return nearest;
        open += unopened(doc[*line].text);
    }
    return line;
}

bool same_indent(const std::vector<Block>& before, const std::vector<Block>& after, std::size_t tab) {
    return before.size() == 1 && after.size() == 1 && shape_of(before[0].text, tab) == shape_of(after[0].text, tab);
}

std::vector<Section> shifted_sections(std::vector<Section> sections, std::size_t first, std::size_t removed,
                                      std::size_t inserted) {
    const std::size_t past = first + removed;
    std::vector<Section> kept;
    for (Section s : sections) {
        const std::size_t end = s.head + 1 + s.count;
        if (first < end && past > s.head) {   // the edit is on it
            const bool only_its_head = first == s.head && removed == 1 && inserted == 1;
            if (!only_its_head) {
                if (first < s.head || past > end || (inserted == 0 && first == s.head)) continue;   // over one of its ends
                const std::size_t count = s.count + inserted;
                if (count <= removed) continue;
                s.count = count - removed;
                s.closed = false;
            }
        } else if (first <= s.head) {
            s.head = s.head - removed + inserted;
        }
        kept.push_back(s);
    }
    return kept;
}

std::vector<Fold> folds_with(std::vector<Fold> given, const std::vector<Section>& sections) {
    std::erase_if(given, [](const Fold& f) { return f.of_section; });
    for (const Section& s : sections)
        if (s.closed) given.push_back({.first = s.head + 1, .count = s.count, .label = {}, .of_section = true});
    std::ranges::sort(given, {}, &Fold::first);
    std::vector<Fold> apart;
    for (Fold& f : given) {
        if (apart.empty() || f.first > apart.back().first + apart.back().count) {
            apart.push_back(std::move(f));
            continue;
        }
        Fold& last = apart.back();
        last.count = std::max(last.first + last.count, f.first + f.count) - last.first;
        last.label.clear();   // it counted fewer
        last.of_section = last.of_section && f.of_section;
    }
    return apart;
}

} // namespace prism::text
