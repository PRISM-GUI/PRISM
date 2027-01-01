#include <prism/app/window_registry.hpp>

namespace prism::app {

void WindowRegistry::set_clipboard(const Clipboard* c) {
    clipboard_ = c;
    for (auto& [id, entry] : entries_) entry.tree->set_clipboard(c);
}

void WindowRegistry::set_url_opener(const UrlOpener* o) {
    url_opener_ = o;
    for (auto& [id, entry] : entries_) entry.tree->set_url_opener(o);
}

void WindowRegistry::set_text_measurer(const TextMeasurer* m) {
    measurer_ = m;
    for (auto& [id, entry] : entries_) entry.tree->set_text_measurer(m);
}

void WindowRegistry::set_waker(std::function<void()> waker) {
    waker_ = std::move(waker);
    for (auto& [id, entry] : entries_) entry.tree->bind_waker(waker_);
}

WindowRegistry::Entry* WindowRegistry::find(WindowId id) {
    auto it = entries_.find(id);
    return it != entries_.end() ? &it->second : nullptr;
}

void WindowRegistry::configure(WidgetTree& tree) const {
    if (waker_) tree.bind_waker(waker_);
    tree.set_text_measurer(measurer_);
    tree.set_clipboard(clipboard_);
    tree.set_url_opener(url_opener_);
}

} // namespace prism::app
