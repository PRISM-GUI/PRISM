#pragma once

#include <prism/core/mpsc_queue.hpp>
#include <prism/ui/clipboard.hpp>
#include <prism/ui/url_opener.hpp>

#include <functional>
#include <string>

namespace prism::backends {

// Clipboard for backends whose system clipboard belongs to one thread (SDL: the main thread).
// set_text() queues and wakes that thread from anywhere, without blocking; the owning thread
// calls drain() and applies each text in order. Backend-neutral: only the apply step is SDL.
class QueuedClipboard final : public ui::Clipboard {
public:
    explicit QueuedClipboard(std::function<void()> wake) : wake_(std::move(wake)) {}

    void set_text(std::string utf8) const override {
        pending_.push(std::move(utf8));
        if (wake_) wake_();
    }

    void request_paste(ui::WindowId window) const override {
        pending_pastes_.push(window);
        if (wake_) wake_();
    }

    template <typename Apply>
    void drain(Apply&& apply) {
        while (auto text = pending_.pop()) apply(*text);
    }

    void request_text(std::function<void(std::string)> done) const override {
        pending_reads_.push(std::move(done));
        if (wake_) wake_();
    }

    // Reads once for all those that wait, and not at all when none does.
    template <typename Read>
    void drain_text_requests(Read&& read) {
        auto done = pending_reads_.pop();
        if (!done) return;
        const std::string text = read();
        for (; done; done = pending_reads_.pop()) (*done)(text);
    }

    template <typename Apply>
    void drain_paste_requests(Apply&& apply) {
        while (auto window = pending_pastes_.pop()) apply(*window);
    }

private:
    mutable core::mpsc_queue<std::string> pending_;
    mutable core::mpsc_queue<ui::WindowId> pending_pastes_;
    mutable core::mpsc_queue<std::function<void(std::string)>> pending_reads_;
    std::function<void()> wake_;
};

// The same for opening URLs (SDL_OpenURL runs on the main thread): open() queues and wakes.
class QueuedUrlOpener final : public ui::UrlOpener {
public:
    explicit QueuedUrlOpener(std::function<void()> wake) : wake_(std::move(wake)) {}

    void open(std::string url) const override {
        pending_.push(std::move(url));
        if (wake_) wake_();
    }

    template <typename Apply>
    void drain(Apply&& apply) {
        while (auto url = pending_.pop()) apply(*url);
    }

private:
    mutable core::mpsc_queue<std::string> pending_;
    std::function<void()> wake_;
};

} // namespace prism::backends
