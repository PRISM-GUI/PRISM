#pragma once

#include <prism/input/input_event.hpp>

#include <optional>

namespace prism::backends {

// What a paste of the system clipboard gives a window: its text (Paste), or, with no text, the
// picture on it (PasteImage). nullopt when it holds neither. On the main thread only, as SDL asks.
std::optional<input::InputEvent> read_sdl_clipboard();

} // namespace prism::backends
