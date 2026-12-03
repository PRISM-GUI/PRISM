#include <prism/app/headless_clipboard.hpp>

namespace prism::app {

void HeadlessClipboard::set_text(std::string utf8) const {
    std::lock_guard lk(mutex_);
    text_ = std::move(utf8);
}

void HeadlessClipboard::request_paste(ui::WindowId window) const {
    std::function<void(const WindowEvent&)> deliver;
    std::string text;
    {
        // Copied out of the lock: delivering may run a handler that copies, which takes it again.
        std::lock_guard lk(mutex_);
        if (!deliver_ || text_.empty()) return;
        deliver = deliver_;
        text = text_;
    }
    deliver(WindowEvent{window, input::Paste{std::move(text)}});
}

void HeadlessClipboard::attach(std::function<void(const WindowEvent&)> deliver) {
    std::lock_guard lk(mutex_);
    deliver_ = std::move(deliver);
}

std::string HeadlessClipboard::text() const {
    std::lock_guard lk(mutex_);
    return text_;
}

} // namespace prism::app
