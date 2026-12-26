#include <prism/text/editor.hpp>
#include <prism/text/line_edits.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

// A snippet put in an editor, and its stops gone through.
namespace prism::text {

namespace keys = input::keys;
namespace mods = input::mods;

namespace {

std::string replaced(std::string text, std::string_view from, std::string_view to) {
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
    return text;
}

// Before each line but the first; an empty one stays empty.
std::string with_margin(std::string_view text, std::string_view margin) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        out += text[i];
        if (text[i] == '\n' && !text.substr(i + 1).starts_with('\n')) out += margin;
    }
    return out;
}

// The snippet as written on the line of `at`: its tabs in the document's indent, its lines under that one's first word.
ParsedSnippet snippet_at(const Document& doc, std::string_view source, Position at) {
    const std::string_view line = std::string_view(doc[at.block].text).substr(0, at.byte);
    const std::string margin(line.substr(0, std::min(line.find_first_not_of(" \t"), line.size())));
    const std::string indent = doc.indent().tabs ? "\t" : std::string(static_cast<std::size_t>(doc.indent().width), ' ');
    std::string text = replaced(std::string(source), "\r\n", "\n");
    if (!doc.indent().tabs) text = replaced(std::move(text), "\t", indent);
    return parse_snippet(with_margin(text, margin));
}

// Where a text that now ends at `end` starts.
Position start_of(const Document& doc, std::string_view text, Position end) {
    const auto breaks = static_cast<std::size_t>(std::ranges::count(text, '\n'));
    if (breaks == 0) return {end.block, end.byte - text.size()};
    const std::size_t block = end.block - breaks;
    return {block, doc[block].text.size() - text.find('\n')};
}

} // namespace

void Editor::insert_snippet(std::string_view source) {
    insert_snippet(source, [this] { return selection(); });
}

void Editor::insert_snippet(std::string_view source, const std::function<Range()>& over) {
    if (options_.read_only) return;
    close_completion();
    std::vector<ParsedSnippet> put(others_.size() + 1);
    doc_.break_undo_group();
    at_each([&](std::size_t i) {
        const Range r = over();
        put[i] = snippet_at(doc_, source, r.begin);
        caret_ = anchor_ = doc_.replace(r, put[i].text);
        column_x_ = -1.f;
    });
    doc_.break_undo_group();
    std::vector<Range> ends = selections();
    std::ranges::sort(ends, {}, &Range::end);
    SnippetStops stops;
    for (std::size_t i = 0; i < put.size() && i < ends.size(); ++i) stops.add(put[i], start_of(doc_, put[i].text, ends[i].end));
    fill_snippet(std::move(stops));
}

// One put outside the stop being filled ends the others.
void Editor::fill_snippet(SnippetStops stops) {
    while (!snippets_.empty() && !snippets_.back().holds(caret_)) snippets_.pop_back();
    snippets_.push_back(std::move(stops));
    // simplify: an undo, or a text set as a whole, ends it; upgrade: the stops kept with each undo step.
    follow_snippets_ = doc_.on_replaced().connect([this](const Replaced& edit) {
        if (!edit.exact) snippets_.clear();
        for (SnippetStops& s : snippets_) s.follow(edit);
    });
    select_stop();
}

void Editor::select_stop() {
    std::vector<Range> places = snippets_.back().current();
    if (snippets_.back().at_last()) snippets_.pop_back();
    if (snippets_.empty()) end_snippets();
    std::ranges::rotate(places, places.begin() + (places.empty() ? 0 : 1));   // the first is the main caret's
    doc_.break_undo_group();
    set_selections(places);
}

void Editor::end_snippets() {
    snippets_.clear();
    follow_snippets_ = {};
}

bool Editor::in_snippet() const {
    return std::ranges::any_of(snippets_, [this](const SnippetStops& s) { return s.holds(caret_); });
}

bool Editor::snippet_key(const input::KeyPress& k) {
    const bool escape = k.key == keys::escape, tab = k.key == keys::tab && (k.mods & (mods::ctrl | mods::alt | mods::gui)) == 0;
    if ((!escape && !tab) || !in_snippet()) return false;
    if (escape) {
        end_snippets();
        set_caret(caret_);
        return true;
    }
    close_completion();
    while (!snippets_.back().holds(caret_)) snippets_.pop_back();
    snippets_.back().step((k.mods & mods::shift) != 0 ? -1 : 1);
    select_stop();
    return true;
}

} // namespace prism::text
