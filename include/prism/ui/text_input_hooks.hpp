#pragma once

#include <prism/core/connection.hpp>
#include <prism/input/input_event.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::ui {

// When the keyboard was asked for: of those that waited for their widget, the last one asked for gets it.
using FocusAsk = std::uint64_t;   // never 0
using FocusCallback = std::function<void(FocusAsk)>;
[[nodiscard]] FocusAsk next_focus_ask();

// Extra keys an app can give to a text field or a text area. A handle holds the Field, not
// the node its delegate edits, so the hooks are keyed by the field's address.
core::Connection on_text_submit(const void* field, std::function<void(std::string_view)> cb);

// The keys a hook is for: the others of a field that has it do what they do elsewhere (the page keys
// scroll the container).
enum class HookedKeys { ArrowsAndPages, Arrows };
core::Connection on_text_key(const void* field, std::function<bool(const input::KeyPress&)> cb,
                             HookedKeys keys = HookedKeys::ArrowsAndPages);

// Run the submission hooks; false when none is registered (Enter does nothing in a field, and a
// new line in an area).
bool text_submit(const void* field, std::string_view text);

// True when a hook took the key.
bool text_key(const void* field, const input::KeyPress& kp);

// Whether a hook of `field` is for this key: then the field keeps it, be it one the hook leaves alone.
bool has_text_key_hook(const void* field, const input::KeyPress& kp);

// `cb(text, caret)` after each edit or caret move of the user's, the caret in bytes, just before the
// field takes the new text: a completion watching the field knows which word is being typed.
core::Connection on_text_caret(const void* field, std::function<void(std::string_view, std::size_t)> cb);
void text_caret_moved(const void* field, std::string_view text, std::size_t caret);

// Where the caret goes when the program sets the field to `text`, instead of its end. Call it
// before setting the field; it holds for that text only, until the user's next edit.
void place_text_caret(const void* field, std::string text, std::size_t caret);
std::optional<std::size_t> placed_text_caret(const void* field, std::string_view text);

// Gives the keyboard focus to the widget showing `field`; the text of a one-line field is selected,
// so typing replaces it. Asked before the widget exists (its panel is being opened), it is done
// when the widget appears.
void focus_text(const void* field);
core::Connection on_text_focus(const void* field, FocusCallback cb);

// A picture pasted into the field, which can only hold text: the app keeps it. False, and nothing
// happens, when no hook is registered.
core::Connection on_paste_image(const void* field, std::function<void(const input::PasteImage&)> cb);
bool image_pasted(const void* field, const input::PasteImage& image);

// Files dropped on the field from outside the app (a file manager): the app says what to do with them, attach
// them, say. False, and nothing happens, when no hook is registered. The window's own drop callback
// (AppContext::on_file_drop) hears every drop as before.
core::Connection on_files_dropped(const void* field, std::function<void(const std::vector<std::string>&)> cb);
bool files_dropped(const void* field, const std::vector<std::string>& paths);

// A test's file drop on the field's widget: the tree that shows it delivers it there, as a window's drop on it would
// (the widget's own handling, its on_files_dropped hook). False when no widget shows the field.
core::Connection on_drop_asked(const void* field, std::function<void(const std::vector<std::string>&)> cb);
bool drop_files_on(const void* field, const std::vector<std::string>& paths);

// Files pasted into the field (copied in a file manager): the app says what to do with them. Without a hook their
// paths are pasted as text. False when no hook is registered.
core::Connection on_paste_files(const void* field, std::function<void(const std::vector<std::string>&)> cb);
bool files_pasted(const void* field, const std::vector<std::string>& paths);

// The name a key hook receives: "Up", "Down", "PageUp", "PageDown"; empty for any other key.
std::string_view text_key_name(const input::KeyPress& kp);

} // namespace prism::ui
