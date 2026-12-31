#include <prism/app/headless_clipboard.hpp>

namespace prism::app {

void HeadlessClipboard::set_text(std::string utf8) const {
    std::lock_guard lk(mutex_);
    text_ = std::move(utf8);
    image_.reset();
    files_.clear();
}

void HeadlessClipboard::set_files(std::vector<std::string> paths, std::string text) const {
    std::lock_guard lk(mutex_);
    text_ = std::move(text);
    image_.reset();
    files_ = std::move(paths);
}

void HeadlessClipboard::set_image(input::PasteImage image) const {
    std::lock_guard lk(mutex_);
    text_.clear();
    files_.clear();
    image_ = std::move(image);
}

void HeadlessClipboard::request_paste(ui::WindowId window) const {
    std::function<void(const WindowEvent&)> deliver;
    input::InputEvent pasted;
    {
        // Copied out of the lock: delivering may run a handler that copies, which takes it again.
        std::lock_guard lk(mutex_);
        if (!deliver_ || (text_.empty() && !image_ && files_.empty())) return;
        deliver = deliver_;
        if (image_) pasted = *image_;
        else pasted = input::Paste{text_, files_};
    }
    deliver(WindowEvent{window, std::move(pasted)});
}

void HeadlessClipboard::request_text(std::function<void(std::string)> done) const { done(text()); }

void HeadlessClipboard::attach(std::function<void(const WindowEvent&)> deliver) {
    std::lock_guard lk(mutex_);
    deliver_ = std::move(deliver);
}

std::string HeadlessClipboard::text() const {
    std::lock_guard lk(mutex_);
    return text_;
}

} // namespace prism::app
