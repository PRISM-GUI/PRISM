#include <prism/ui/text_history.hpp>

#include <prism/ui/text_input_hooks.hpp>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace prism::ui {

void TextHistory::add(std::string text) {
    walking_ = false;   // the entries move: the walk starts again from the newest
    if (text.empty() || (!entries_.empty() && entries_.back() == text)) return;
    entries_.push_back(std::move(text));
    if (entries_.size() > most) entries_.erase(entries_.begin());
}

void TextHistory::keep_draft(std::string_view typing) {
    if (!walking_ || typing != entries_[shown_]) draft_ = typing;
}

std::optional<std::string> TextHistory::older(std::string_view typing) {
    if (entries_.empty()) return std::nullopt;
    keep_draft(typing);
    if (!walking_) shown_ = entries_.size();
    walking_ = true;
    if (shown_ == 0) return std::nullopt;
    --shown_;
    return entries_[shown_];
}

std::optional<std::string> TextHistory::newer(std::string_view typing) {
    if (!walking_) return std::nullopt;
    keep_draft(typing);
    if (shown_ + 1 < entries_.size()) {
        ++shown_;
        return entries_[shown_];
    }
    shown_ = entries_.size();
    walking_ = false;
    return draft_;
}

namespace {

namespace text_history_detail {

// The two hooks as one Connection, as a board's two signals are (app/node_board.cpp's on_either):
// letting go of it leaves Enter and the arrows alike.
core::Connection joined(core::Connection first, core::Connection second) {
    auto both = std::make_shared<std::array<core::Connection, 2>>(std::array{std::move(first), std::move(second)});
    return core::Connection{std::make_shared<std::function<void()>>([both] {
        for (auto& hook : *both) hook.disconnect();
    })};
}

// Whether the key walked the history, and what it gave left in the field: only Up and Down do. The
// caret goes to the end of the line recalled, so typing continues it, as a shell's does.
bool walk(const std::shared_ptr<TextHistory>& history, core::Field<TextField<>>& field, std::string_view key) {
    if (key != "Up" && key != "Down") return false;
    const auto& typing = field.get().value;
    const auto text = key == "Up" ? history->older(typing) : history->newer(typing);
    if (!text) return false;
    place_text_caret(&field, *text, text->size());
    field.update([&text](TextField<>& line) { line.value = *text; });
    return true;
}

} // namespace text_history_detail

} // namespace

core::Connection keep_history(core::Field<TextField<>>& field, std::shared_ptr<TextHistory> history) {
    auto submit = on_text_submit(&field, [history](std::string_view text) { history->add(std::string{text}); });
    auto arrows = on_text_key(&field, [&field, history](const input::KeyPress& key) {
        return text_history_detail::walk(history, field, text_key_name(key));
    }, HookedKeys::Arrows);
    return text_history_detail::joined(std::move(submit), std::move(arrows));
}

} // namespace prism::ui
