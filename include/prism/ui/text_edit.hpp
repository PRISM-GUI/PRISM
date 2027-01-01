#pragma once

#include <prism/ui/text_segmentation.hpp>
#include <prism/core/utf8.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::ui {

// Editable text with a caret and a selection, as plain data. The selection is the span between
// `anchor` (where it started) and `cursor` (where the caret is); they are equal when nothing is
// selected. Both are byte offsets on character boundaries. Widgets map keys and clicks onto the
// pure functions below, so editing behaviour is tested without any widget.
struct TextEdit {
    std::string text;
    std::size_t cursor = 0;
    std::size_t anchor = 0;
    bool operator==(const TextEdit&) const = default;
};

namespace text_edit {

inline bool has_selection(const TextEdit& e) { return e.cursor != e.anchor; }

inline std::pair<std::size_t, std::size_t> selection(const TextEdit& e) {
    return std::minmax(e.cursor, e.anchor);
}

std::string_view selected(const TextEdit& e);

// Moves the caret; `extend` keeps the anchor (shift held), otherwise the selection collapses.
TextEdit move_to(TextEdit e, std::size_t pos, bool extend);

TextEdit select_all(TextEdit e);

namespace word_detail {
inline bool word_at(std::string_view t, std::size_t i) { return is_word_character(t.substr(i, core::utf8::next(t, i) - i)); }
std::size_t forward(std::string_view t, std::size_t i, bool word);
std::size_t back(std::string_view t, std::size_t i, bool word);
}

// The end of the next word, and the start of the one before: what lies between words is skipped first.
inline std::size_t next_word(std::string_view t, std::size_t i) {
    return word_detail::forward(t, word_detail::forward(t, i, false), true);
}
inline std::size_t prev_word(std::string_view t, std::size_t i) {
    return word_detail::back(t, word_detail::back(t, i, false), true);
}

// The word at byte `i` selected, as a double click does.
TextEdit select_word(TextEdit e, std::size_t i);

TextEdit replace_selection(TextEdit e, std::string_view with);

// Types `s` over the selection. max_length (characters, 0 = no limit) applies to the result;
// `s` is cut on a character boundary to fit.
TextEdit insert(TextEdit e, std::string_view s, std::size_t max_length);

// Backspace: the selection if any, else the character before the caret.
TextEdit erase_back(TextEdit e);

// Delete: the selection if any, else the character after the caret.
TextEdit erase_forward(TextEdit e);

} // namespace text_edit

// One edit as what it changed: at byte `at`, `removed` became `inserted`, with the caret and
// selection before and after. Undo and redo replay it on the text as it is.
struct TextChange {
    std::size_t at = 0;
    std::string removed, inserted;
    std::size_t cursor_before = 0, anchor_before = 0, cursor_after = 0, anchor_after = 0;
};

namespace text_edit {

// How many bytes `a` and `b` share at their start (at their end: common_suffix), at most `limit`.
// Whole blocks are compared first, with memcmp, then single bytes.
std::size_t common_prefix(std::string_view a, std::string_view b, std::size_t limit);

std::size_t common_suffix(std::string_view a, std::string_view b, std::size_t limit);

// The bytes that differ between `before` and `after`: their common start and end are left out.
// The start is taken no later than the caret or selection, where an edit begins: in "aaa" a
// typed "a" is the one at the caret, so the next one typed joins it.
TextChange change_between(const TextEdit& before, const TextEdit& after);

TextEdit undo_change(TextEdit e, const TextChange& c);

TextEdit redo_change(TextEdit e, const TextChange& c);

} // namespace text_edit

// Undo/redo for one edited text. Each step keeps only what the edit changed (TextChange), and
// the caret and selection around it, so undo also restores the selection that was replaced.
// Consecutive typing merges into one step until the caret moves (break_group) or another kind
// of edit happens.
class EditHistory {
public:
    enum class Kind { Typing, Other };
    static constexpr std::size_t capacity = 100;

    void record(const TextEdit& before, const TextEdit& after, Kind kind);

    void break_group() { typing_ = false; }

    std::optional<TextEdit> undo(const TextEdit& current);
    std::optional<TextEdit> redo(const TextEdit& current);

    // False when the text was changed by someone else since this history last touched it: the
    // stored steps no longer apply.
    bool tracks(std::string_view text) const { return !last_text_ || *last_text_ == text; }
    void clear() { *this = {}; }

    // The text the steps keep, in bytes (both directions).
    std::size_t stored_bytes() const;

private:
    static void push(std::vector<TextChange>& v, TextChange c);

    // Typing right after the last typed text joins its step.
    bool merge_typing(const TextChange& c);

    std::optional<TextEdit> step(std::vector<TextChange>& from, std::vector<TextChange>& to, auto apply) {
        if (from.empty()) return std::nullopt;
        TextEdit target = apply(from.back());
        push(to, std::move(from.back()));
        from.pop_back();
        typing_ = false;
        last_text_ = target.text;
        return target;
    }

    std::vector<TextChange> undo_, redo_;
    bool typing_ = false;
    std::optional<std::string> last_text_;
};

} // namespace prism::ui
