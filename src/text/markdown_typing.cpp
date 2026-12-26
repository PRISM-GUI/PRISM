#include <prism/text/markdown_typing.hpp>

#include <prism/text/document.hpp>
#include <prism/text/editor.hpp>
#include <prism/text/web_address.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>

namespace prism::text {

namespace {

constexpr std::string_view blanks = " \t";

std::size_t skip(std::string_view line, std::size_t from, std::string_view any) {
    return std::min(line.find_first_not_of(any, from), line.size());
}

// A line of stars or dashes alone parts two sections: no item.
bool is_rule(std::string_view line) {
    const std::size_t first = skip(line, 0, blanks);
    if (first == line.size() || !std::string_view("*-_").contains(line[first])) return false;
    const char mark = line[first];
    return line.find_first_not_of(std::string{' ', '\t', mark}, first) == std::string_view::npos && std::ranges::count(line, mark) >= 3;
}

struct Marker {
    std::size_t end;     // past the bullet, or the number and what follows it
    std::string next;
};

std::optional<Marker> marker_at(std::string_view line, std::size_t at) {
    if (at == line.size()) return std::nullopt;
    if (std::string_view("-*+").contains(line[at])) return Marker{at + 1, std::string(1, line[at])};
    const std::size_t end = skip(line, at, "0123456789");
    if (end == at || end - at > 9 || end == line.size() || (line[end] != '.' && line[end] != ')')) return std::nullopt;
    std::uint64_t number = 0;
    std::from_chars(line.data() + at, line.data() + end, number);
    return Marker{end + 1, std::to_string(number + 1) + line[end]};
}

// Past "[ ] " or "[x] ", or `at`.
std::size_t past_box(std::string_view line, std::size_t at) {
    const std::string_view box = line.substr(at, 3);
    const bool is_box = box == "[ ]" || box == "[x]" || box == "[X]";
    return is_box && at + 3 < line.size() && blanks.contains(line[at + 3]) ? at + 4 : at;
}

struct Fence {
    char mark;
    std::size_t length;
    bool closes;   // nothing follows it
};

std::optional<Fence> fence_of(std::string_view line) {
    const std::size_t start = skip(line, 0, blanks);
    if (start == line.size() || (line[start] != '`' && line[start] != '~')) return std::nullopt;
    const char mark = line[start];
    const std::size_t end = skip(line, start, std::string_view(&mark, 1));
    if (end - start < 3) return std::nullopt;
    return Fence{mark, end - start, skip(line, end, blanks) == line.size()};
}

} // namespace

bool is_markdown(std::string_view language) { return language == "markdown" || language == "Markdown"; }

std::optional<ListMark> list_mark(std::string_view line) {
    if (is_rule(line)) return std::nullopt;
    std::size_t at = skip(line, 0, blanks);
    bool quoted = false;
    while (at < line.size() && line[at] == '>') {
        quoted = true;
        at = skip(line, at + 1, blanks);
    }
    const std::string before(line.substr(0, at));
    if (const auto marker = marker_at(line, at); marker && marker->end < line.size() && blanks.contains(line[marker->end])) {
        const std::size_t text = skip(line, marker->end, blanks), box = past_box(line, text);
        const std::string gap(line.substr(marker->end, text - marker->end));
        return ListMark{box, before + marker->next + gap + (box > text ? "[ ] " : ""), true};
    }
    if (quoted) return ListMark{at, before, false};
    return std::nullopt;
}

bool in_fenced_code(const Document& doc, std::size_t block) {
    std::optional<Fence> open;
    for (std::size_t i = 0; i < block; ++i) {
        const auto fence = fence_of(doc[i].text);
        if (!fence) continue;
        if (!open) open = fence;
        else if (fence->mark == open->mark && fence->length >= open->length && fence->closes) open.reset();
    }
    return open.has_value();
}

std::string markdown_link(std::string_view words, std::string_view address) {
    const bool is_one = is_web_address(address) && address.find_first_of(" \t\r\n<>") == std::string_view::npos;
    if (!is_one || words.empty() || words.find_first_of("[]\n") != std::string_view::npos || is_web_address(words)) return {};
    const bool brackets = address.find_first_of("()") != std::string_view::npos;
    return "[" + std::string(words) + "](" + (brackets ? "<" : "") + std::string(address) + (brackets ? ">" : "") + ")";
}

// Enter in a list or a quote goes on with it; with nothing written in it, leaves it.
bool Editor::continue_list() {
    const Range sel = selection();
    const std::size_t at = sel.begin.block;
    if (!is_markdown(doc_.language())) return false;
    const std::string line = doc_[at].text;
    const auto mark = list_mark(line);
    if (!mark || sel.begin.byte < mark->size || in_fenced_code(doc_, at)) return false;
    if (sel.empty() && line.find_first_not_of(" \t", mark->size) == std::string::npos) erase({{at, 0}, {at, line.size()}});
    else type("\n" + mark->next);
    return true;
}

// Tab at an item with nothing written in it yet makes it one of the item above.
bool Editor::deepens_item() const {
    if (!is_markdown(doc_.language()) || !selection().empty()) return false;
    const std::string_view line = doc_[caret_.block].text;
    const auto mark = list_mark(line);
    return mark && mark->is_item && caret_.byte >= mark->size && skip(line, mark->size, blanks) == line.size() && !in_fenced_code(doc_, caret_.block);
}

} // namespace prism::text
