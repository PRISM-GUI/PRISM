#pragma once

#include <prism/app/backend.hpp>
#include <prism/backends/frame_pacer.hpp>
#include <prism/backends/sdl_window.hpp>
#include <prism/backends/sdl_text_measurer.hpp>
#include <prism/backends/queued_clipboard.hpp>
#include <prism/backends/queued_platform_services.hpp>
#include <prism/core/atomic_cell.hpp>
#include <prism/core/mpsc_queue.hpp>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <string>
#include <vector>

namespace prism::backends {
using namespace prism::app;

class WindowPicture;

struct PendingWindowRequest {
    WindowConfig cfg;
    Window* result = nullptr;
    bool done = false;
    std::mutex m;
    std::condition_variable cv;
};

class SoftwareBackend final : public BackendBase {
public:
    explicit SoftwareBackend(RenderConfig cfg);
    ~SoftwareBackend() override;

    SoftwareBackend(const SoftwareBackend&) = delete;
    SoftwareBackend& operator=(const SoftwareBackend&) = delete;

    Window& create_window(WindowConfig cfg) override;
    Window* request_window(WindowConfig cfg) override;
    void close_window(WindowId id) override;
    void raise_window(WindowId id) override;
    void run(std::function<void(const WindowEvent&)> event_cb) override;
    void submit(WindowId window, std::shared_ptr<const SceneSnapshot> snap) override;
    void wake() override;
    void quit() override;
    void wait_ready() override;
    std::optional<PresentStats> present_stats(WindowId id) const override;
    const ui::TextMeasurer* text_measurer() const override { return measurer_.get(); }
    const ui::Clipboard* clipboard() const override { return &clipboard_; }
    const ui::UrlOpener* url_opener() const override { return &url_opener_; }
    app::PlatformServices* platform_services() override { return &platform_; }
    bool opens_windows() const override;
    void set_zoom(float factor) override;
    bool set_mono_font(const std::string& path) override;
    std::chrono::nanoseconds frame_interval() const override { return std::chrono::nanoseconds{frame_ns_.load()}; }

private:
    RenderConfig render_config_;
    mutable std::mutex windows_mutex_;
    std::unordered_map<WindowId, std::unique_ptr<SdlWindow>> windows_;
    uint32_t next_id_ = 0;
    SdlFontSet fonts_;   // render thread only; their size is whatever the last text-cache miss set
    std::unique_ptr<SdlTextMeasurer> measurer_;   // logic thread's own font; see the class
    // Those before the last set_mono_font, their fonts closed: a layout kept by a widget says which measurer it was
    // made with by its address, which no other may take.
    std::vector<std::unique_ptr<SdlTextMeasurer>> retired_measurers_;
    std::optional<std::string> chosen_mono_;   // asked for, until run() opens it; guarded by windows_mutex_
    void open_fonts(const std::string& chosen_mono);
    void open_chosen_mono();
    // SDL's clipboard is main-thread only: copies queue here and are applied in run().
    QueuedClipboard clipboard_{[this] { wake(); }};
    QueuedUrlOpener url_opener_{[this] { wake(); }};
    // SDL's dialogs and message boxes start on the main thread too: requests queue here.
    QueuedPlatformServices platform_{[this] { wake(); }};
    // The menus each window gave the system's menu bar, which shows those of the focused window.
    // Render thread only, as is everything the system's bar calls.
    std::unordered_map<WindowId, std::vector<MenuBarMenu>> menu_bars_;
    WindowId menu_bar_window_ = 0;
    std::vector<WindowEvent> menu_choices_;
    void show_menu_bar(WindowId window);
    void show_platform_requests();   // run(): shows what platform_ queued
    std::atomic<float> zoom_{1.f};   // asked for; run() gives it to the windows
    std::atomic<bool> running_{true};
    std::atomic<bool> ready_{false};
    WindowId pressed_window_ = 0;
    WindowId pointer_window_ = 0;   // whose content the pointer is over: one MouseLeave per exit
    // Shared by every window drawing with WebGPU (RenderConfig::renderer); render thread only.
    // Owned: released after the windows, whose surfaces belong to it.
    WgpuContext* wgpu_ = nullptr;
    bool wants_webgpu() const;
    std::unique_ptr<WindowPicture> picture_;   // PRISM_SCREENSHOT: run() ends once it is saved
    void save_picture();
    // A window in the map, with its snapshot slot: what create_window() and a drained request share.
    SdlWindow& add_window(WindowConfig cfg);
    void prepare_window(SdlWindow& win);   // before ensure_created()

    // Frame pacing — see doc/design/render-backend.md "Present Cadence".
    // nullopt pacer_ = unpaced (RenderConfig::frame_pacing == false).
    std::optional<FramePacer> pacer_;
    // The display's frame, measured in run(); the logic thread reads it, so atomic.
    std::atomic<std::int64_t> frame_ns_{16'666'667};
    // Last snapshot actually presented per window; a window presents only when the
    // slot's shared_ptr differs (or force_redraw_ contains it). Guarded by windows_mutex_.
    std::unordered_map<WindowId, std::shared_ptr<const SceneSnapshot>> last_presented_;
    std::unordered_set<WindowId> force_redraw_;

    // Per-window snapshot storage — guarded by windows_mutex_ except for
    // per-slot atomic snapshot pointer itself.
    struct WindowSnapshot {
        core::atomic_shared_ptr<const SceneSnapshot> snapshot;
        // Present statistics (see BackendBase::present_stats); written by the render
        // thread, read via present_stats() under windows_mutex_.
        std::atomic<uint64_t> present_count{0};
        std::atomic<int64_t> last_present_ns{0};  // steady_clock epoch ns
        std::atomic<double> last_present_ms{0.0};
    };
    std::unordered_map<WindowId, WindowSnapshot> snapshots_;

    prism::core::mpsc_queue<std::shared_ptr<PendingWindowRequest>> window_requests_;
    void drain_window_requests();

    prism::core::mpsc_queue<WindowId> close_requests_;
    void drain_close_requests();

    prism::core::mpsc_queue<WindowId> raise_requests_;
    void drain_raise_requests();

    WindowId sdl_id_to_prism_id(uint32_t sdl_window_id) const;

    std::string ui_font_path() const;
    std::string mono_font_path() const;
    std::string symbols_font_path() const;
};

} // namespace prism::backends
