#pragma once

#include <prism/ui/animation.hpp>
#include <prism/app/backend.hpp>
#include <prism/core/exec.hpp>
#include <prism/input/input_event.hpp>
#include <prism/app/picture_look.hpp>
#include <prism/app/widget_tree.hpp>
#include <prism/ui/window_chrome.hpp>
#include <prism/app/window_registry.hpp>
#include <prism/app/window_geometry.hpp>
#include <prism/app/deadline_timer.hpp>
#ifdef PRISM_DEBUG_TOOLS_ENABLED
#include <prism/widgets/debug/tree_inspector.hpp>
#endif

#include <cstdint>
#include <optional>
#include <thread>
#include <vector>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <prism/core/mpsc_queue.hpp>
#include <prism/core/pending_flag.hpp>

namespace prism::app {
using namespace prism::core;
using namespace prism::input;
using namespace prism::ui;

// Defined once, in libprism (src/core/shared_state.cpp): an inline variable gets one copy per
// shared object that hides its symbols (a Python extension does), and the copies disagree. A
// function, not an extern thread_local: a Windows DLL cannot export a thread_local.
bool& detail_is_logic_thread();
bool& detail_in_mutation_batch();
// True on the thread running model_app()'s initial view build, until it returns. That build runs
// on the caller's thread, before the logic thread exists and before any post handle can: a
// wait for the handle made from inside it can only time out.
bool& detail_building_first_view();

class AppContext {
public:
    using scheduler_type = decltype(std::declval<stdexec::run_loop>().get_scheduler());

    explicit AppContext(scheduler_type s, AnimationClock& c, Window& w, Backend& b,
                         WindowRegistry& r, std::function<void(const KeyPress&)>& key_handler,
                         std::function<void()>& post_dispatch_hook,
                         std::shared_ptr<mpsc_queue<std::function<void()>>> q,
                         std::shared_ptr<core::PendingFlag> scheduled,
                         std::shared_ptr<std::atomic<bool>> closed,
                         std::shared_ptr<std::function<void()>> drain_publish,
                         std::shared_ptr<std::function<void(std::function<void()>)>> logic_wrapper = nullptr)
        : sched_(s), clock_(&c), window_(&w), backend_(&b), registry_(&r),
          key_handler_(&key_handler), post_dispatch_hook_(&post_dispatch_hook),
          queue_(std::move(q)), scheduled_(std::move(scheduled)),
          closed_(std::move(closed)), drain_publish_(std::move(drain_publish)),
          logic_wrapper_(std::move(logic_wrapper)) {}

    // With a queue of its own that nothing drains: what is posted to it never runs.
    explicit AppContext(scheduler_type s, AnimationClock& c, Window& w, Backend& b,
                         WindowRegistry& r, std::function<void(const KeyPress&)>& key_handler,
                         std::function<void()>& post_dispatch_hook)
        : AppContext(s, c, w, b, r, key_handler, post_dispatch_hook,
                     std::make_shared<mpsc_queue<std::function<void()>>>(),
                     std::make_shared<core::PendingFlag>(),
                     std::make_shared<std::atomic<bool>>(false),
                     std::make_shared<std::function<void()>>()) {}

    AppContext(const AppContext&) = delete;              // wake_gate_ points at this object
    AppContext& operator=(const AppContext&) = delete;
    ~AppContext() { wake_gate_->close(); }

    scheduler_type scheduler() const { return sched_; }
    AnimationClock& clock() { return *clock_; }
    Window& window() { return *window_; }
    Backend& backend() { return *backend_; }
    WindowRegistry& registry() { return *registry_; }
    void set_global_key_handler(std::function<void(const KeyPress&)> fn) {
        *key_handler_ = std::move(fn);
    }
    void set_post_dispatch_hook(std::function<void()> fn) {
        *post_dispatch_hook_ = std::move(fn);
    }
    // Shows a file dialog (see PlatformServices); `done` runs on the logic thread with the
    // chosen paths -- empty when cancelled, or with `error` set when the platform has no file
    // dialogs or the dialog failed. Does not block. Not called if the app quits first.
    void choose_files(FileDialog dialog, std::function<void(FileDialogResult)> done);

    // Called on the logic thread with every file drop (the paths and where they were dropped),
    // after the widget under the drop has seen it.
    void on_file_drop(std::function<void(const FileDrop&)> fn) { file_drop_ = std::move(fn); }

    // Opens a window showing `model` with its own view, and returns its id (0 if the backend
    // could not make one). The model may read other models' fields; it must outlive the window.
    // When the user closes it, it goes; the app goes on. Logic thread.
    template <typename Model>
    WindowId open_window(Model& model, WindowConfig config) {
        Window* win = backend_->request_window(std::move(config));
        if (!win) return 0;
        WindowId id = registry_->add(*win, model);
        if (auto* e = registry_->find(id)) e->tree->set_theme(theme_);   // also gets it published
        return id;
    }
    [[nodiscard]] bool window_open(WindowId id) const { return registry_->find(id) != nullptr; }
    // Closes a window open_window opened (not the main one: closing that ends the app).
    void close_window(WindowId id);

    // Brings the main window to the front, un-minimised. The system may only make it ask for
    // attention instead (Wayland). Logic thread.
    void raise_main_window() { backend_->raise_window(window_->id()); }

    // Asked when the user closes the main window or quits the app (Cmd+Q, a termination signal);
    // false keeps it open: show a question, then close_main_window(). Logic thread.
    void on_close_request(std::function<bool()> may_close) { may_close_ = std::move(may_close); }
    [[nodiscard]] bool may_close() const { return !may_close_ || may_close_(); }

    // Ends the app, without asking on_close_request: AppRun routes this to its end of the
    // primary window. Logic thread.
    void close_main_window();

    // How close_main_window() ends the app; AppRun installs its primary-window close path.
    void set_main_window_close_handler(std::function<void()> fn) { main_window_close_ = std::move(fn); }

    // Sends an input event into the running app as the window would (a test typing into the
    // focused widget). AppRun installs the path; ignored before it does.
    void set_input_injector(std::function<void(const InputEvent&)> fn) { input_injector_ = std::move(fn); }
    void inject_input(const InputEvent& event) { if (input_injector_) input_injector_(event); }
    [[nodiscard]] bool can_inject_input() const { return bool(input_injector_); }

    // Lets the widgets of `tree` ask for windows of their own (a dock's floating panels,
    // WidgetTree::request_window). Requests run after the current frame, never inside one.
    void serve_window_requests(WidgetTree& tree);

    // From the event loop: the user closed window `id` (already gone from the registry).
    void window_closed(WindowId id);

    // Every window's look: ui::light_theme(), ui::dark_theme() or the app's own. Stops following
    // the OS's preference.
    void set_theme(const Theme& t);
    // Light or dark as the OS is set (dark until the backend says), now and whenever it changes.
    void follow_system_theme();
    // Tighter margins and gaps (ui::compact_spacing) in every window, whatever the theme: for a
    // tool that is mostly panels.
    void set_compact(bool on);
    // Everything larger or smaller in every window, text staying sharp: 1.25 is 25% larger. Kept
    // between min_zoom and max_zoom. Logic thread.
    static constexpr float min_zoom = 0.5f, max_zoom = 3.f;
    void set_zoom(float factor);
    [[nodiscard]] float zoom() const { return zoom_; }
    // The font of the code editors, logs, terminals and mono text areas of every window: a font file
    // (backends::mono_fonts() lists the installed ones), or "" for the one the app started with. What it lacks comes from
    // that one. False, and nothing changes, when the file is no font. Logic thread.
    bool set_mono_font(const std::string& path);
    // Told each new theme, once the windows have it: the app's choice, or the OS's while it is followed
    // (theme.is_dark() says which kind). For colours the app draws itself. Logic thread.
    void on_theme_change(std::function<void(const Theme&)> fn) { theme_change_ = std::move(fn); }
    [[nodiscard]] bool system_prefers_dark() const { return system_dark_; }
    [[nodiscard]] const Theme& theme() const { return theme_; }   // the windows' current one

    // Keeps `g` at the main window's size and place as the user changes them (whole window,
    // title bar included, as WindowConfig takes it). `g` must outlive the run.
    void remember_window_size(WindowGeometry& g) { geometry_ = &g; }
    // From the event loop, on the main window's WindowResize (its content size).
    void main_window_resized(const WindowResize& r);
    // From the event loop, on the main window's WindowMove.
    void main_window_moved(const WindowMove& m);
    // From the event loop, on a SystemTheme event.
    void system_theme_changed(bool dark);
    bool look_as_the_picture_asks();   // PRISM_SCREENSHOT_THEME; whether that changed the windows
    [[nodiscard]] const std::function<void(const FileDrop&)>& file_drop_handler() const { return file_drop_; }

    // A message box, for what the app cannot show in its own window. Ignored when the
    // platform has none.
    void show_message(MessageKind kind, std::string title, std::string text);
    // Calls the user to the window while they work in another app: its icon blinks, or bounces on
    // macOS, until they come. Nothing where the platform cannot. Any thread.
    void request_attention() const;
    // Whether one of the app's windows is the one the user works in. Any thread.
    [[nodiscard]] bool in_front() const;

    // The app's clipboard (the backend's; ignored when it has none). Any thread: set_text does not
    // block. request_paste sends `window` the Paste that Ctrl/Cmd+V would.
    void copy_text(std::string text) const {
        if (auto* cb = backend_->clipboard()) cb->set_text(std::move(text));
    }
    void request_paste(WindowId window) const {
        if (auto* cb = backend_->clipboard()) cb->request_paste(window);
    }
    // done(text) runs on the logic thread, soon; "" when the clipboard holds no text or there is none.
    void read_clipboard(std::function<void(std::string)> done) const;

    // Injectable wrapper for logic-thread work (e.g. GIL acquire for Python callbacks).
    // Keep SDL-free: caller provides the wrapping logic.
    void set_logic_wrapper(std::function<void(std::function<void()>)> w);
    static void apply_wrapper(const std::shared_ptr<std::function<void(std::function<void()>)>>& w,
                              std::function<void()> fn) {
        if (w && *w) (*w)(std::move(fn));
        else fn();
    }
    void run_wrapped(std::function<void()> fn) const {
        apply_wrapper(logic_wrapper_, std::move(fn));
    }

    struct PostHandle {
        std::weak_ptr<mpsc_queue<std::function<void()>>> queue;
        std::weak_ptr<std::atomic<bool>> closed;
        std::weak_ptr<std::function<void()>> drain_publish;
        scheduler_type sched;
        // Runs a post under the wake gate and says whether it did: false, and nothing run, once
        // close_waker() returned. A handle outlives the app on purpose (a worker thread holds
        // one), and sched may name a run_loop that is gone by then.
        std::function<bool(std::function<void()>)> if_open;
    };
    PostHandle post_handle() const {
        return {queue_, closed_, drain_publish_, sched_,
                [gate = wake_gate_](std::function<void()> act) { return gate->if_open(std::move(act)); }};
    }
    std::shared_ptr<std::function<void(std::function<void()>)>> logic_wrapper_ptr() const { return logic_wrapper_; }

    void post(std::function<void()> fn);

    // Queue fn for a later run_loop turn, then drain all Shared/Channel and publish -- never
    // runs inline, even on the logic thread, so it is safe to call from inside a drain.
    // Goes through the wake gate, so once close_waker() ran it is a no-op -- no enqueue can
    // reach a finished run_loop, whichever thread calls it.
    void post_deferred(std::function<void()> fn) { wake_gate_->post(std::move(fn)); }

    // Drains every Shared/Channel and publishes, now. Logic thread.
    void deliver_pending();

    // A runtime whose loop is not a stdexec run_loop (a board's frame loop, platform/run.hpp)
    // drains the queue itself each turn, so nothing may be scheduled on the never-run scheduler.
    void set_loop_drains_posts(bool on) { loop_drains_posts_ = on; }

    // Runs what other threads posted so far. The logic thread only, once per turn.
    void drain_posted()
    {
        if (queue_->empty())
            return;
        drain_queue();
    }

    // A callable any thread may invoke to wake the logic thread for a drain + publish; hand it
    // to Shared<T>/Channel<T>::set_waker(). Becomes a no-op once close_waker() ran, so it may
    // safely outlive the app (worker threads often do).
    std::function<void()> waker() const {
        return [gate = wake_gate_] { gate->wake(); };
    }

    // The same for work: any thread may call it to run `fn` on the logic thread (then publish),
    // and it may outlive the app -- after close_waker() it drops `fn`.
    std::function<void(std::function<void()>)> poster() const {
        return [gate = wake_gate_](std::function<void()> fn) { gate->post(std::move(fn)); };
    }

    // What another thread sets or sends on `source` (a Shared<T> or a Channel<T>) reaches
    // `on_value` on the logic thread: its waker posts a drain of `source`, so it needs neither a
    // set_waker() nor a drain() listing it. One post per wake, so a Shared still coalesces.
    template <typename Source, typename F>
        requires requires(Source& s) { s.drain_notifications(); }
    void receive(Source& source, F&& on_value) {
        source.observe(std::forward<F>(on_value));
        auto drain = [&source] { source.drain_notifications(); };
        source.set_waker([gate = wake_gate_, drain] { gate->post(drain); });
        post_deferred(drain);   // a value set before this call was pending with no one to wake
    }

    // After this returns no wake or cross-thread post() is in flight and none will start:
    // the run_loop may finish.
    void close_waker() { wake_gate_->close(); }

private:
    // Every cross-thread enqueue goes through here. The mutex makes close() wait for an
    // in-flight post(), so nothing ever reaches a finished or destroyed run_loop.
    // Holding the mutex across enqueue() cannot self-deadlock: run_loop never runs the
    // scheduled drain inline, so a set() inside that drain re-enters post() unlocked.
    class WakeGate {
        std::mutex mutex_;
        AppContext* ctx_;
    public:
        explicit WakeGate(AppContext& ctx) : ctx_(&ctx) {}
        // True, and `act` ran, while the app is open: close() waits on this mutex, so whatever
        // `act` enqueued or scheduled reached the run_loop before close_waker() returned. `act`
        // must not take the GIL, nor let a queued closure go: the thread holding the GIL may be
        // waiting for this mutex to post, and a closure's Python object takes it back.
        template <typename F>
        bool if_open(F&& act) {
            std::lock_guard lock{mutex_};
            if (!ctx_) return false;
            std::forward<F>(act)();
            return true;
        }
        void post(std::function<void()> fn) {
            if_open([this, fn = std::move(fn)]() mutable { ctx_->enqueue(std::move(fn)); });
        }
        void wake() { post([] {}); }
        void close() {
            std::lock_guard lock{mutex_};
            ctx_ = nullptr;
        }
    };

    void enqueue(std::function<void()> fn);

    void schedule_drain();

    // One turn: run what was queued when the turn began, publish, then queue the next turn behind
    // whatever else waits on the logic thread. Never loop here: a producer faster than the
    // logic thread keeps the queue non-empty forever, and the clock's tick and input would never
    // run again (a callback's own set() re-posts while it runs).
    void drain_queue();

    std::vector<std::function<void()>> take_queued();

    void run_mutations(std::vector<std::function<void()>> batch);

    void run_publish_tail();
    scheduler_type sched_;
    std::function<void(const FileDrop&)> file_drop_;
    std::function<bool()> may_close_;
    std::function<void(const Theme&)> theme_change_;
    std::function<void(const InputEvent&)> input_injector_;
    bool follow_system_theme_ = false;
    // What a widget asked a window to show (WidgetTree::request_window), as that window's model.
    struct RequestedView {
        std::function<void(WidgetTree::ViewBuilder&)> build;
        void view(WidgetTree::ViewBuilder& vb) { vb.vstack([&] { build(vb); }); }
    };
    std::map<WindowId, std::unique_ptr<RequestedView>> requested_;
    std::map<WindowId, std::function<void()>> on_window_closed_;
    void open_requested(const WidgetTree::WindowRequest& r);
    WindowGeometry* geometry_ = nullptr;
    bool system_dark_ = true;
    Theme asked_theme_ = dark_theme();
    bool compact_ = false;
    float zoom_ = 1.f;
    Theme theme_ = asked_theme_;   // the windows' current theme, for windows opened later
    const PictureLook picture_ = asked_picture_look();
    void apply_theme(const Theme& t);
    AnimationClock* clock_;
    Window* window_;
    Backend* backend_;
    WindowRegistry* registry_;
    std::function<void(const KeyPress&)>* key_handler_;
    std::function<void()>* post_dispatch_hook_;
    std::shared_ptr<mpsc_queue<std::function<void()>>> queue_;
    std::shared_ptr<core::PendingFlag> scheduled_;
    std::shared_ptr<std::atomic<bool>> closed_;
    std::shared_ptr<std::function<void()>> drain_publish_;
    std::shared_ptr<std::function<void(std::function<void()>)>> logic_wrapper_;
    bool loop_drains_posts_ = false;
    std::function<void()> main_window_close_;
    std::shared_ptr<WakeGate> wake_gate_ = std::make_shared<WakeGate>(*this);
};

namespace app_run_detail {

// One run of model_app(): its locals as members, the lambdas they captured as member functions.
// The member ORDER below is the locals' order -- C++ destroys members in reverse declaration
// order, exactly as it did the locals -- so keep it when adding one.
struct FirstViewScope {
    FirstViewScope() { detail_building_first_view() = true; }
    ~FirstViewScope() { detail_building_first_view() = false; }
};

template <typename Model>
WindowId add_first_window(WindowRegistry& registry, Window& window, Model& model) {
    FirstViewScope building;
    return registry.add(window, model);
}

class AppRun {
public:
    template <typename Model>
    explicit AppRun(Backend& backend, Window& window, Model& model)
        : loop_(), sched_(loop_.get_scheduler()), primary_id_(add_first_window(registry_, window, model)),
          window_(window), backend_(backend) {
        // Shared tail for §2 mutation queue: drain all Shared/Channel, publish dirty, tick.
        // Factored from tick path's for_each(drain_shared) + publish_dirty (not the
        // single-window drain_shared in the input path — secondary windows would starve).
        *mutation_drain_publish_ = [this] { drain_publish(); };

        // Heap-allocate AppContext so raw AppContext* cached by callers (tests,
        // and future Python bindings holding weak_ptr to queue) never dangles
        // when the logic thread exits and would otherwise destroy a stack `ctx`.
        // The shared_ptr is held both here and by the logic thread; raw
        // pointers observed in setup()/Backend::run remain valid until join.
        ctx_holder_ = std::make_shared<AppContext>(sched_, anim_clock_, window_, backend_, registry_,
                                                   global_key_handler_, post_dispatch_hook_,
                                                   mutation_queue_, mutation_scheduled_,
                                                   mutation_closed_, mutation_drain_publish_,
                                                   logic_wrapper_holder_);
        // close_main_window() (app::run's quit_after, a Quit menu item) ends the app as the user
        // closing the primary window does, once on_close_request agreed.
        ctx_holder_->set_main_window_close_handler([this] { end(); });
        ctx_holder_->set_input_injector([this](const InputEvent& event) {
            drain_publish();   // as in a frame: a popup opened just before the key has its focus
            dispatch(event, primary_id_, nullptr);
        });
        registry_.set_waker(ctx_holder_->waker());
        ctx_holder_->serve_window_requests(*registry_.find(primary_id_)->tree);
        registry_.set_text_measurer(backend_.text_measurer());
        registry_.set_clipboard(backend_.clipboard());
        registry_.set_url_opener(backend_.url_opener());

        // Timed wakes of the logic thread (a tooltip's delay). The timer thread only posts; the
        // ticks run on the logic thread, which then publishes and arms the next deadline.
        deadline_timer_.emplace([this] { on_deadline(); });
    }

    void run(std::function<void(AppContext&)> setup);

private:
    // The deadline timer's callback, on the timer's own thread: hand the tick to the logic thread.
    void on_deadline() { ctx_holder_->post_deferred([this] { run_due_wakes(); }); }

    // On the logic thread: run every tree's due deadlines, then arm the next one.
    void run_due_wakes();

#ifdef PRISM_DEBUG_TOOLS_ENABLED
    // Shared by the hotkey's own detach branch and the generic secondary-WindowClose
    // path below (debug window closed via its own chrome) — both must leave the
    // inspector fully dormant so the next Ctrl+Shift+I press reopens it.
    void reset_debug_inspector();

    // Ctrl+Shift+I: opens the live tree inspector, or closes it again.
    void on_inspector_hotkey(const KeyPress& kp);
#endif

    void publish_entry(WindowId id, WindowRegistry::Entry& entry);
    void publish_menu_bar(WindowId id, WindowRegistry::Entry& entry);

    void publish_dirty();

    void schedule_tick();

    // After input: one publish, queued behind the events already waiting, so a burst of
    // them (key repeat, a fast wheel, clicks queued while the logic thread was busy) is drawn
    // once with all of them applied, not once per event. A lone event still publishes at
    // once: its publish is next in the queue. Resized windows publish even if nothing is dirty.
    void publish_after_input(std::optional<WindowId> resized_window);

    // The mutation queue's shared publish tail (see the assignment in the constructor).
    void attach_blocks();

    void drain_publish();

    void arm_deadlines();

    void logic_main(std::function<void(AppContext&)> setup);

    // One backend event: schedule it onto the logic thread, wrapped like the rest of the work there.
    void pump_event(const WindowEvent& we);

    void dispatch(const InputEvent& ev, WindowId wid, const std::shared_ptr<const SceneSnapshot>& shown);

    void handle_close(WindowId wid);
    void end();

    // Resize and move before the event reaches the widgets: they set the tree's size and the
    // size the app remembers. True when the frame must be published even if nothing is dirty.
    bool update_window(const InputEvent& ev, WindowId wid, WindowRegistry::Entry& entry);

    // The sole global key handler. Returns the window's entry again: global_key_handler may have
    // destroyed entry (e.g. debug inspector hotkey toggles window).
    WindowRegistry::Entry* handle_key(const KeyPress& kp, WindowId wid);

    void deliver(WindowRegistry::Entry& entry, const InputEvent& ev, WindowId wid,
                 const std::shared_ptr<const SceneSnapshot>& shown, bool needs_publish);

    stdexec::run_loop loop_;
    AppContext::scheduler_type sched_;
#ifdef PRISM_DEBUG_TOOLS_ENABLED
    // Declared before `registry_` so it outlives the registry-owned debug WidgetTree:
    // that tree holds Connections into debug_model_'s SenderHubs, and members destruct in
    // reverse declaration order. If debug_model_ destructed before registry_ (i.e. were
    // declared after it), quitting while the inspector is still attached would leave
    // registry_'s teardown disconnecting Connections into an already-freed debug_model_ —
    // a use-after-free. See the "quit while still attached" regression test below.
    debug::TreeInspectorModel debug_model_;
    std::optional<WindowId> debug_window_id_;
    std::optional<debug::TreeInspectorController> debug_controller_;
#endif
    WindowRegistry registry_;
    WindowId primary_id_;
    AnimationClock anim_clock_;
    std::function<void(const KeyPress&)> global_key_handler_;
    std::function<void()> post_dispatch_hook_;
    bool tick_scheduled_ = false;
    AnimationClock::time_point last_tick_{};   // when the clock last ticked
    AnimationClock::time_point next_tick_{};   // when the scheduled tick is due

    // Destroyed by run() with the GIL released — queued closures must never capture nb::object.
    std::shared_ptr<mpsc_queue<std::function<void()>>> mutation_queue_ =
        std::make_shared<mpsc_queue<std::function<void()>>>();
    std::shared_ptr<core::PendingFlag> mutation_scheduled_ = std::make_shared<core::PendingFlag>();
    std::shared_ptr<std::atomic<bool>> mutation_closed_ = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::function<void()>> mutation_drain_publish_ = std::make_shared<std::function<void()>>();

    // Shared wrapper holder for logic-thread work (GIL acquire for Python). SDL-free.
    std::shared_ptr<std::function<void(std::function<void()>)>> logic_wrapper_holder_ =
        std::make_shared<std::function<void(std::function<void()>)>>();

    bool publish_queued_ = false;
    std::vector<WindowId> resized_;

    // SDL's window creation and event pump must run on the process's real main
    // thread on macOS (AppKit requirement -- Cocoa_CreateDevice() silently fails
    // off-main-thread), so Backend::run() stays on whichever thread calls model_app(),
    // and the stdexec run_loop that drives view rebuilding moves to logic_thread_.
    // This struct lives on model_app()'s stack until after logic_thread_.join(), so the
    // raw AppContext* cached by callers (tests, Python bindings) stays valid until then.
    std::shared_ptr<AppContext> ctx_holder_;

    std::optional<DeadlineTimer> deadline_timer_;
    std::thread logic_thread_;

    Window& window_;
    Backend& backend_;
};

} // namespace app_run_detail

template <typename Model>
void model_app(Backend& backend, Window& window, Model& model,
               std::function<void(AppContext&)> setup = nullptr) {
    app_run_detail::AppRun run{backend, window, model};
    run.run(std::move(setup));
}

template <typename Model>
void model_app(WindowConfig cfg, Model& model,
               std::function<void(AppContext&)> setup = nullptr) {
    auto backend = Backend::software(RenderConfig{});
    auto& window = backend.create_window(cfg);
    model_app(backend, window, model, std::move(setup));
}

template <typename Model>
void model_app(std::string_view title, Model& model,
               std::function<void(AppContext&)> setup = nullptr) {
    model_app(WindowConfig{.title = title.data()}, model, std::move(setup));
}

} // namespace prism::app
