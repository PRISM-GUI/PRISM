#include <prism/text/editor.hpp>
#include <prism/text/fuzzy.hpp>
#include <prism/text/markdown_typing.hpp>
#include <prism/text/pairs.hpp>

#include <algorithm>
#include <string>

// The brackets and quotes an editor closes as they are typed (EditorOptions::close_pairs).
namespace prism::text {

namespace {

bool is_quote(char c) { return c == '"' || c == '\''; }

char closer_or_quote(char typed) { return is_quote(typed) ? typed : closer_of(typed); }

// Python's f"", rb'': up to two of these letters and no other word character before them.
bool is_string_prefix(std::string_view before) {
    std::size_t letters = 0;
    while (letters < before.size() && std::string_view("rRbBfFuUL").contains(before[before.size() - 1 - letters])) ++letters;
    const std::size_t start = before.size() - letters;
    return letters >= 1 && letters <= 2 && (start == 0 || !is_word_before(before, start));
}

bool within_quotes(std::string_view before, char quote) {
    bool open = false;
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (before[i] == '\\') ++i;
        else if (before[i] == quote) open = !open;
    }
    return open;
}

bool quote_opens(std::string_view before, char quote) {
    if (before.empty()) return true;
    if (before.back() == quote || before.back() == '\\' || within_quotes(before, quote)) return false;
    return !is_word_before(before, before.size()) || is_string_prefix(before);
}

// Rust's lifetimes are one quote and a name: &'a str, <'a, 'b>, T: 'a, impl X + 'a. After anything else a quote
// opens a character.
bool begins_lifetime(std::string_view before) {
    const std::size_t last = before.find_last_not_of(' ');
    if (last == std::string_view::npos) return false;
    if (std::string_view("<&+:").contains(before[last])) return true;
    return before[last] == ',' && std::ranges::count(before, '<') > std::ranges::count(before, '>');
}

bool is_rust(std::string_view language) { return language == "rust" || language == "Rust"; }

} // namespace

char closer_typed(std::string_view line, std::size_t at, char typed) {
    if (at < line.size() && !std::string_view(" \t)]},;:").contains(line[at])) return '\0';
    if (is_quote(typed)) return quote_opens(line.substr(0, at), typed) ? typed : '\0';
    const char closer = closer_of(typed);
    return closer && std::ranges::count(line, closer) <= std::ranges::count(line, typed) ? closer : '\0';
}

// How far the caret is from its line's end: what is typed inside the pairs open around it changes no other distance.
std::size_t Editor::to_line_end() const { return doc_[caret_.block].text.size() - caret_.byte; }

// Whether the character after the caret is one the editor added; those the caret has left are forgotten.
bool Editor::before_own_closer() {
    if (own_closers_block_ != caret_.block) own_closers_.clear();
    own_closers_block_ = caret_.block;
    while (!own_closers_.empty() && own_closers_.back() > to_line_end()) own_closers_.pop_back();
    return caret_ == anchor_ && !own_closers_.empty() && own_closers_.back() == to_line_end();
}

bool Editor::type_pair(std::string_view text) {
    if (options_.read_only || !options_.close_pairs || !doc_.close_pairs() || text.size() != 1) return false;
    const char typed = text.front();
    if (before_own_closer() && doc_[caret_.block].text[caret_.byte] == typed) {
        own_closers_.pop_back();
        set_caret(next_char(caret_));
        return true;
    }
    if (caret_ != anchor_) return surround(typed);
    if (is_quote(typed) && caret_.byte > 0 && view.in_comment_or_string({caret_.block, caret_.byte - 1})) return false;
    const std::string_view line = doc_[caret_.block].text;
    if (typed == '\'' && is_rust(doc_.language()) && begins_lifetime(line.substr(0, caret_.byte))) return false;
    const char closer = closer_typed(line, caret_.byte, typed);
    if (!closer) return false;
    const Position inside{caret_.block, caret_.byte + 1};
    doc_.replace({caret_, caret_}, std::string{typed, closer});
    set_caret(inside);
    own_closers_.push_back(to_line_end());
    return true;
}

// A bracket or a quote typed over a selection goes around it, in Markdown a star or a backquote too; the selection stays on the same text.
bool Editor::surround(char typed) {
    const bool emphasis = is_markdown(doc_.language()) && std::string_view("*_`~").contains(typed);
    const char closer = emphasis ? typed : closer_or_quote(typed);
    if (!closer) return false;
    const Range sel = selection();
    const bool backwards = caret_ < anchor_;
    doc_.break_undo_group();
    doc_.replace(sel, typed + doc_.text(sel) + closer);
    const Position begin{sel.begin.block, sel.begin.byte + 1};
    const Position end{sel.end.block, sel.end.byte + (sel.begin.block == sel.end.block ? 1 : 0)};
    set_caret(backwards ? end : begin);
    set_caret(backwards ? begin : end, true);
    return true;
}

// Backspace in a pair just opened takes both.
bool Editor::erase_pair() {
    if (options_.read_only || caret_.byte == 0 || !before_own_closer()) return false;
    const std::string_view line = doc_[caret_.block].text;
    if (closer_or_quote(line[caret_.byte - 1]) != line[caret_.byte]) return false;
    own_closers_.pop_back();
    erase({{caret_.block, caret_.byte - 1}, {caret_.block, caret_.byte + 1}});
    return true;
}

} // namespace prism::text
