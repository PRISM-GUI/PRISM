#include <prism/ui/text_edit.hpp>

namespace prism::ui::text_edit::word_detail {

std::size_t forward(std::string_view t, std::size_t i, bool word) {
    while (i < t.size() && word_at(t, i) == word) i = core::utf8::next(t, i);
    return i;
}

std::size_t back(std::string_view t, std::size_t i, bool word) {
    while (i > 0 && word_at(t, core::utf8::prev(t, i)) == word) i = core::utf8::prev(t, i);
    return i;
}

} // namespace prism::ui::text_edit::word_detail

namespace prism::ui::text_edit {

std::string_view selected(const TextEdit& e) {
    auto [lo, hi] = selection(e);
    return std::string_view(e.text).substr(lo, hi - lo);
}

TextEdit move_to(TextEdit e, std::size_t pos, bool extend) {
    e.cursor = core::utf8::snap(e.text, pos);
    if (!extend) e.anchor = e.cursor;
    return e;
}

TextEdit select_all(TextEdit e) {
    e.anchor = 0;
    e.cursor = e.text.size();
    return e;
}

TextEdit select_word(TextEdit e, std::size_t i) {
    i = core::utf8::snap(e.text, i);
    e.anchor = word_detail::back(e.text, i, true);
    e.cursor = word_detail::forward(e.text, i, true);
    return e;
}

TextEdit replace_selection(TextEdit e, std::string_view with) {
    auto [lo, hi] = selection(e);
    e.text.replace(lo, hi - lo, with);
    e.cursor = e.anchor = lo + with.size();
    return e;
}

TextEdit insert(TextEdit e, std::string_view s, std::size_t max_length) {
    if (max_length > 0) {
        std::size_t kept = core::utf8::count(e.text) - core::utf8::count(selected(e));
        std::size_t room = kept < max_length ? max_length - kept : 0;
        if (room == 0 && !s.empty()) return e;   // no room: keep the selection, insert nothing
        s = s.substr(0, core::utf8::offset(s, room));
    }
    return replace_selection(std::move(e), s);
}

TextEdit erase_back(TextEdit e) {
    if (!has_selection(e)) e.anchor = prev_grapheme(e.text, e.cursor);
    return replace_selection(std::move(e), "");
}

TextEdit erase_forward(TextEdit e) {
    if (!has_selection(e)) e.anchor = next_grapheme(e.text, e.cursor);
    return replace_selection(std::move(e), "");
}

std::size_t common_prefix(std::string_view a, std::string_view b, std::size_t limit) {
    constexpr std::size_t block = 256;
    std::size_t n = 0;
    while (n + block <= limit && a.substr(n, block) == b.substr(n, block)) n += block;
    while (n < limit && a[n] == b[n]) ++n;
    return n;
}

std::size_t common_suffix(std::string_view a, std::string_view b, std::size_t limit) {
    constexpr std::size_t block = 256;
    std::size_t n = 0;
    while (n + block <= limit && a.substr(a.size() - n - block, block) == b.substr(b.size() - n - block, block)) n += block;
    while (n < limit && a[a.size() - 1 - n] == b[b.size() - 1 - n]) ++n;
    return n;
}

TextChange change_between(const TextEdit& before, const TextEdit& after) {
    std::string_view a = before.text, b = after.text;
    auto edit_start = std::min({selection(before).first, selection(after).first, a.size(), b.size()});
    auto prefix = common_prefix(a, b, edit_start);
    auto suffix = common_suffix(a, b, std::min(a.size(), b.size()) - prefix);
    return {.at = prefix,
            .removed = std::string(a.substr(prefix, a.size() - prefix - suffix)),
            .inserted = std::string(b.substr(prefix, b.size() - prefix - suffix)),
            .cursor_before = before.cursor, .anchor_before = before.anchor,
            .cursor_after = after.cursor, .anchor_after = after.anchor};
}

TextEdit undo_change(TextEdit e, const TextChange& c) {
    e.text.replace(c.at, c.inserted.size(), c.removed);
    e.cursor = c.cursor_before;
    e.anchor = c.anchor_before;
    return e;
}

TextEdit redo_change(TextEdit e, const TextChange& c) {
    e.text.replace(c.at, c.removed.size(), c.inserted);
    e.cursor = c.cursor_after;
    e.anchor = c.anchor_after;
    return e;
}

} // namespace prism::ui::text_edit

namespace prism::ui {

void EditHistory::record(const TextEdit& before, const TextEdit& after, Kind kind) {
    if (before.text == after.text) { break_group(); return; }   // caret/selection only
    redo_.clear();
    auto change = text_edit::change_between(before, after);
    if (!(kind == Kind::Typing && typing_ && merge_typing(change))) push(undo_, std::move(change));
    typing_ = kind == Kind::Typing;
    last_text_ = after.text;
}

std::optional<TextEdit> EditHistory::undo(const TextEdit& current) {
    return step(undo_, redo_, [&](const TextChange& c) { return text_edit::undo_change(current, c); });
}

std::optional<TextEdit> EditHistory::redo(const TextEdit& current) {
    return step(redo_, undo_, [&](const TextChange& c) { return text_edit::redo_change(current, c); });
}

std::size_t EditHistory::stored_bytes() const {
    std::size_t n = 0;
    for (auto* v : {&undo_, &redo_})
        for (auto& c : *v) n += c.removed.size() + c.inserted.size();
    return n;
}

void EditHistory::push(std::vector<TextChange>& v, TextChange c) {
    v.push_back(std::move(c));
    if (v.size() > capacity) v.erase(v.begin());
}

bool EditHistory::merge_typing(const TextChange& c) {
    if (undo_.empty()) return false;
    auto& last = undo_.back();
    if (!c.removed.empty() || c.at != last.at + last.inserted.size()) return false;
    last.inserted += c.inserted;
    last.cursor_after = c.cursor_after;
    last.anchor_after = c.anchor_after;
    return true;
}

} // namespace prism::ui
