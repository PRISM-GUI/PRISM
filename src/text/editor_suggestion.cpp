#include <prism/core/utf8.hpp>
#include <prism/text/editor.hpp>
#include <prism/text/fuzzy.hpp>

#include <algorithm>
#include <string>
#include <string_view>

// The text proposed for what comes next (Document::suggest): when it shows, and the keys that take it.
namespace prism::text {

namespace keys = input::keys;
namespace mods = input::mods;

namespace {

// Its spaces, then one word, or what is no word up to the next one.
std::string_view next_part(std::string_view text) {
    std::size_t end = std::min(text.find_first_not_of(" \t\n"), text.size());
    if (end == text.size()) return text;
    const bool word = is_word_at(text, end);
    while (end < text.size() && is_word_at(text, end) == word && !std::string_view(" \t\n").contains(text[end])) end = core::utf8::next(text, end);
    return text.substr(0, end);
}

} // namespace

// None while a list is open, whose Tab takes a name, nor while something is selected or typed at several places.
std::string Editor::suggested() const {
    const auto& s = doc_.suggestion();
    const bool here = s && s->at == caret_ && anchor_ == caret_ && others_.empty() && preedit_.empty() && !completing_ && !in_find_box();
    return here && !options_.read_only ? s->text : std::string{};
}

void Editor::show_suggestion(bool focused) {
    if (view.marks) view.marks->suggestion = focused ? suggested() : std::string{};
}

bool Editor::suggestion_key(const input::KeyPress& pressed) {
    const std::string text = suggesting() ? suggested() : std::string{};
    if (text.empty()) return false;
    const input::KeyPress k = input::editing_key(pressed);
    const bool plain = (k.mods & (mods::shift | mods::ctrl | mods::alt | mods::gui)) == 0;
    if (k.key == keys::escape) {
        doc_.suggest({}, {});
        return true;
    }
    const bool all = k.key == keys::tab && plain, part = k.key == keys::right && (k.mods & mods::ctrl) != 0 && (k.mods & mods::shift) == 0;
    if (!all && !part) return false;
    doc_.break_undo_group();
    caret_ = anchor_ = doc_.insert(caret_, all ? std::string_view(text) : next_part(text));
    doc_.break_undo_group();
    show();
    return true;
}

} // namespace prism::text
