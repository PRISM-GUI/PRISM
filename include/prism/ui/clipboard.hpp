#pragma once

#include <cstdint>
#include <string>

namespace prism::ui {

using WindowId = std::uint32_t;   // as app/window.hpp declares it; that header is not needed here

// Where copied text goes. Backends implement it (the system clipboard usually belongs to one
// thread) and hand it to the widget tree through Theme::clipboard. set_text is called on the
// logic thread and must not block. Pasting comes the other way, as an input::Paste event the
// backend produces, so no widget ever waits for the clipboard. request_paste asks for the same
// Paste that Ctrl/Cmd+V gives the window: the backend reads the clipboard and sends it.
struct Clipboard {
    virtual ~Clipboard() = default;
    virtual void set_text(std::string utf8) const = 0;
    virtual void request_paste(WindowId) const {}
};

} // namespace prism::ui
