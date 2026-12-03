#pragma once

#include <prism/app/window.hpp>
#include <prism/ui/clipboard.hpp>

#include <functional>
#include <mutex>
#include <string>

namespace prism::app {

// The clipboard of the headless backends: text a test reads and fills. A paste request sends the
// Paste to the event callback the backend's run() attached, on the calling thread, where SDL
// would have sent it from its main thread. Nothing is attached before run(): a paste is dropped.
class HeadlessClipboard final : public ui::Clipboard {
public:
    void set_text(std::string utf8) const override;
    void request_paste(ui::WindowId window) const override;

    // Where pastes go; an empty callback detaches (run() does so when it returns).
    void attach(std::function<void(const WindowEvent&)> deliver);
    [[nodiscard]] std::string text() const;

private:
    mutable std::mutex mutex_;
    mutable std::string text_;
    std::function<void(const WindowEvent&)> deliver_;
};

} // namespace prism::app
