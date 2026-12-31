#pragma once

#include <prism/input/input_event.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prism::backends {

// What a paste of the system clipboard gives a window: its text (Paste), with the paths of the files on it when
// some were copied in a file manager (Paste::paths), or, with neither, the picture on it (PasteImage). nullopt when
// it holds none of them. On the main thread only, as SDL asks.
std::optional<input::InputEvent> read_sdl_clipboard();
// Its text alone; "" when it holds none. On the main thread too.
std::string read_sdl_clipboard_text();
// The paths of the local files a text/uri-list names (RFC 2483: a URI a line, # a comment), %-escapes decoded;
// another scheme's or another host's are left out.
std::vector<std::string> paths_of_uri_list(std::string_view list);

} // namespace prism::backends
