#pragma once

#include <prism/core/connection.hpp>
#include <prism/core/field.hpp>
#include <prism/ui/delegate.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::ui {

// What a one-line field remembers of what was entered in it, as a shell remembers its commands: Up
// walks back through the lines, Down forward, and the line being typed is there again once the
// newest is passed. Plain data, touched on one thread at a time (the logic thread, by keep_history).
class TextHistory {
public:
    // The entries kept: one more makes the oldest go.
    static constexpr std::size_t most = 1000;

    // `text` becomes the newest entry, unless it is empty or the one just before it.
    void add(std::string text);

    // The entry before the one shown last, or the newest one when nothing was walked yet; `typing`
    // is what the field holds now, kept as the draft newer() comes back to when no entry says it, be
    // it an entry that was edited since it was shown. Nothing at the oldest.
    std::optional<std::string> older(std::string_view typing);

    // The entry after the one shown, or the draft once past the newest, which ends the walk there.
    // Nothing when nothing was walked, or when the draft just came back. `typing` as in older().
    std::optional<std::string> newer(std::string_view typing);

    [[nodiscard]] std::size_t size() const { return entries_.size(); }
    // Oldest first.
    [[nodiscard]] const std::vector<std::string>& entries() const { return entries_; }

private:
    void keep_draft(std::string_view typing);

    std::vector<std::string> entries_;
    std::string draft_;
    std::size_t shown_ = 0;   // the entry shown; entries_.size(): the draft
    bool walking_ = false;
};

// Up and Down walk `history` and leave what it gives in `field`; Enter adds the line submitted to it.
// One Connection ends both. What Enter adds is the text the field was submitted with, so an app whose
// own on_submit empties the field first (a prompt) still gets the line remembered.
// The Connection holds the field's address: it goes before the field does (a member after it).
[[nodiscard]] core::Connection keep_history(core::Field<TextField<>>& field, std::shared_ptr<TextHistory> history);

} // namespace prism::ui
