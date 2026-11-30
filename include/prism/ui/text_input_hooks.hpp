#pragma once

#include <prism/core/connection.hpp>
#include <prism/input/input_event.hpp>

#include <functional>
#include <string_view>

namespace prism::ui {

// Extra keys a Python handle can give to a single-line text field. A handle holds the Field, not
// the node its delegate edits, so the hooks are keyed by the field's address.
core::Connection on_text_submit(const void* field, std::function<void(std::string_view)> cb);
core::Connection on_text_key(const void* field, std::function<bool(const input::KeyPress&)> cb);

// Run the submission hooks; false when none is registered (Enter keeps doing nothing).
bool text_submit(const void* field, std::string_view text);

// True when a hook took the key.
bool text_key(const void* field, const input::KeyPress& kp);

// Whether a key hook is registered for `field`: then its field keeps the hooked keys (the page
// keys would otherwise scroll the container).
bool has_text_key_hook(const void* field);

// The name a key hook receives: "Up", "Down", "PageUp", "PageDown"; empty for any other key.
std::string_view text_key_name(const input::KeyPress& kp);

} // namespace prism::ui
