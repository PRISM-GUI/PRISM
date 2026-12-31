#pragma once

#include <prism/app/window.hpp>
#include <prism/ui/clipboard.hpp>

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace prism::app {

// The clipboard of the headless backends: text a test reads and fills. A paste request sends the
// Paste to the event callback the backend's run() attached, on the calling thread, where SDL
// would have sent it from its main thread. Nothing is attached before run(): a paste is dropped.
class HeadlessClipboard final : public ui::Clipboard {
public:
    void set_text(std::string utf8) const override;
    void request_paste(ui::WindowId window) const override;
    void request_text(std::function<void(std::string)> done) const override;

    // Where pastes go; an empty callback detaches (run() does so when it returns).
    void attach(std::function<void(const WindowEvent&)> deliver);
    [[nodiscard]] std::string text() const;
    // A picture instead of the text: what a paste then sends (until the next set_text).
    void set_image(input::PasteImage image) const;
    // Files copied in a file manager: a paste sends their paths, and `text`, what the clipboard says of them.
    void set_files(std::vector<std::string> paths, std::string text = {}) const;

private:
    mutable std::mutex mutex_;
    mutable std::string text_;
    mutable std::optional<input::PasteImage> image_;
    mutable std::vector<std::string> files_;
    std::function<void(const WindowEvent&)> deliver_;
};

} // namespace prism::app
