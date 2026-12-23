#pragma once

#include <prism/app/platform_services.hpp>
#include <prism/core/mpsc_queue.hpp>

#include <atomic>
#include <functional>
#include <string>
#include <variant>

namespace prism::backends {

// Platform services for backends whose dialogs belong to one thread (SDL: the main thread).
// Requests queue and wake that thread from anywhere, without blocking; the owning thread calls
// drain() and shows each one, in order. Backend-neutral: only showing them is SDL, as with
// QueuedClipboard.
class QueuedPlatformServices final : public app::PlatformServices {
public:
    struct FileRequest {
        app::WindowId parent;
        app::FileDialog dialog;
        std::function<void(app::FileDialogResult)> done;
    };
    struct MessageRequest {
        app::WindowId parent;
        app::MessageKind kind;
        std::string title;
        std::string text;
    };

    struct MenuBarRequest {
        app::WindowId window;
        std::vector<app::MenuBarMenu> menus;
    };

    struct AttentionRequest {
        app::WindowId window;
    };

    explicit QueuedPlatformServices(std::function<void()> wake) : wake_(std::move(wake)) {}

    void show_file_dialog(app::WindowId parent, app::FileDialog dialog,
                          std::function<void(app::FileDialogResult)> done) override {
        push(FileRequest{parent, std::move(dialog), std::move(done)});
    }
    void show_message(app::WindowId parent, app::MessageKind kind, std::string title, std::string text) override {
        push(MessageRequest{parent, kind, std::move(title), std::move(text)});
    }

    void request_attention(app::WindowId window) override { push(AttentionRequest{window}); }
    // From the windowing system's focus events.
    void set_in_front(bool on) { in_front_ = on; }
    bool in_front() const override { return in_front_; }

    // Known once the windowing system is up: set before the logic thread starts.
    void set_has_menu_bar(bool on) { has_menu_bar_ = on; }
    bool has_menu_bar() const override { return has_menu_bar_; }
    void set_menu_bar(app::WindowId window, std::vector<app::MenuBarMenu> menus) override {
        push(MenuBarRequest{window, std::move(menus)});
    }

    template <typename OnFile, typename OnMessage, typename OnMenuBar, typename OnAttention>
    void drain(OnFile&& on_file, OnMessage&& on_message, OnMenuBar&& on_menu_bar,
               OnAttention&& on_attention) {
        while (auto r = pending_.pop()) {
            if (auto* f = std::get_if<FileRequest>(&*r)) on_file(*f);
            else if (auto* m = std::get_if<MessageRequest>(&*r)) on_message(*m);
            else if (auto* a = std::get_if<AttentionRequest>(&*r)) on_attention(*a);
            else on_menu_bar(std::get<MenuBarRequest>(*r));
        }
    }

private:
    using Request = std::variant<FileRequest, MessageRequest, MenuBarRequest, AttentionRequest>;
    void push(Request r) {
        pending_.push(std::move(r));
        if (wake_) wake_();
    }

    core::mpsc_queue<Request> pending_;
    std::atomic<bool> has_menu_bar_{false};
    std::atomic<bool> in_front_{true};   // until told otherwise: nothing blinks for nothing
    std::function<void()> wake_;
};

} // namespace prism::backends
