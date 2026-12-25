#pragma once

#include <prism/input/input_event.hpp>
#include <prism/render/scene_snapshot.hpp>
#include <prism/app/window.hpp>
#include <prism/app/platform_services.hpp>
#include <prism/ui/clipboard.hpp>
#include <prism/ui/url_opener.hpp>
#include <prism/ui/text_metrics.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace prism::app {
using namespace prism::render;
using namespace prism::input;


// Present-side statistics, reported by backends that actually present frames
// (SoftwareBackend). Pull-based — no cross-thread callbacks. Backends that don't
// present (Null/Test/Capturing/headless) return std::nullopt.
struct PresentStats {
    uint64_t present_count = 0;                          // since run() start
    std::chrono::steady_clock::time_point last_present_at{};
    double last_present_ms = 0.0;                        // duration of last render+present
};

class BackendBase {
public:
    virtual ~BackendBase();

    virtual Window& create_window(WindowConfig cfg) = 0;
    virtual Window* request_window(WindowConfig cfg) { return &create_window(std::move(cfg)); }
    virtual void close_window(WindowId) {}
    virtual void raise_window(WindowId) {}   // in front of the others, un-minimised, with the focus
    virtual void run(std::function<void(const WindowEvent&)> event_cb) = 0;
    virtual void submit(WindowId window, std::shared_ptr<const SceneSnapshot> snap) = 0;
    virtual void wake() = 0;
    virtual void quit() = 0;
    virtual void wait_ready() {}
    virtual std::optional<PresentStats> present_stats(WindowId) const { return std::nullopt; }
    // Measures text for the logic thread; owned by the backend. Null = monospace estimate.
    virtual const ui::TextMeasurer* text_measurer() const { return nullptr; }
    // Copy/cut target, owned by the backend. Null = no system clipboard.
    virtual const ui::Clipboard* clipboard() const { return nullptr; }
    // Opens links' URLs, owned by the backend. Null = links only count their clicks.
    virtual const ui::UrlOpener* url_opener() const { return nullptr; }
    // File dialogs and message boxes, owned by the backend. Null = none (AppContext then
    // answers file requests with an error).
    virtual PlatformServices* platform_services() { return nullptr; }
    // Whether windows past the first can open; false where the page is the only one (the
    // browser): what would open one then does without (a dock floats its panels as cards).
    virtual bool opens_windows() const { return true; }
    // Everything in every window this much larger (1 = as designed); each window then gets a
    // WindowResize, since it holds less. Ignored by backends that draw nothing. Any thread.
    virtual void set_zoom(float) {}
    // The font file of the mono role (editors, logs, terminals), "" for the backend's own; text_measurer() is another
    // one after it. False: not a font, and nothing changes. Ignored by backends without fonts. Logic thread.
    virtual bool set_mono_font(const std::string&) { return true; }
    // How long one frame on screen lasts: the app's animation clock ticks once per frame. 60 Hz
    // unless the backend knows the display's rate.
    virtual std::chrono::nanoseconds frame_interval() const { return std::chrono::nanoseconds{16'666'667}; }
};

class Backend {
    std::unique_ptr<BackendBase> impl_;

public:
    explicit Backend(std::unique_ptr<BackendBase> impl)
        : impl_(std::move(impl)) {}

    static Backend software(RenderConfig cfg);

    Window& create_window(WindowConfig cfg) { return impl_->create_window(std::move(cfg)); }
    Window* request_window(WindowConfig cfg) { return impl_->request_window(std::move(cfg)); }
    void close_window(WindowId id) { impl_->close_window(id); }
    void raise_window(WindowId id) { impl_->raise_window(id); }
    void run(std::function<void(const WindowEvent&)> cb) { impl_->run(std::move(cb)); }
    void submit(WindowId w, std::shared_ptr<const SceneSnapshot> s) { impl_->submit(w, std::move(s)); }
    void wake() { impl_->wake(); }
    void quit() { impl_->quit(); }
    void wait_ready() { impl_->wait_ready(); }
    std::optional<PresentStats> present_stats(WindowId w) const { return impl_->present_stats(w); }
    const ui::TextMeasurer* text_measurer() const { return impl_->text_measurer(); }
    const ui::Clipboard* clipboard() const { return impl_->clipboard(); }
    const ui::UrlOpener* url_opener() const { return impl_->url_opener(); }
    PlatformServices* platform_services() { return impl_->platform_services(); }
    bool opens_windows() const { return impl_->opens_windows(); }
    void set_zoom(float factor) { impl_->set_zoom(factor); }
    bool set_mono_font(const std::string& path) { return impl_->set_mono_font(path); }
    std::chrono::nanoseconds frame_interval() const { return impl_->frame_interval(); }

    Backend(Backend&&) noexcept = default;
    Backend& operator=(Backend&&) noexcept = default;
};

} // namespace prism::app
