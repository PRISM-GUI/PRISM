#include <prism/app/model_app.hpp>

// The bodies live here so that every model_app() caller stops compiling the publish pipeline:
// event routing, the error hub and the sender-graph schedule/then instantiations are only
// needed where the logic thread actually runs.
#include <prism/app/code_names.hpp>
#include <prism/app/event_routing.hpp>
#include <prism/core/error_hub.hpp>
#include <prism/core/logic_thread.hpp>
#include <prism/profile/profile.hpp>
#include <prism/ui/context.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <utility>
#include <variant>

namespace prism::app {

void AppContext::choose_files(FileDialog dialog, std::function<void(FileDialogResult)> done) {
    auto on_logic_thread = [gate = wake_gate_, done = std::move(done)](FileDialogResult r) mutable {
        gate->post([done = std::move(done), r = std::move(r)]() mutable { done(std::move(r)); });
    };
    auto* services = backend_->platform_services();
    if (!services) return on_logic_thread({{}, "this backend has no file dialogs"});
    services->show_file_dialog(window_->id(), std::move(dialog), std::move(on_logic_thread));
}

void AppContext::read_clipboard(std::function<void(std::string)> done) const {
    auto on_logic_thread = [gate = wake_gate_, done = std::move(done)](std::string text) {
        gate->post([done, text = std::move(text)]() mutable { done(std::move(text)); });
    };
    if (auto* clipboard = backend_->clipboard()) clipboard->request_text(std::move(on_logic_thread));
    else on_logic_thread({});
}

void AppContext::close_window(WindowId id) {
    if (id == window_->id() || !window_open(id)) return;
    registry_->remove(id);
    backend_->close_window(id);
    requested_.erase(id);   // a widget's window (below): its widget asked for this, no callback
    on_window_closed_.erase(id);
}

void AppContext::close_main_window() {
    if (closed_ && closed_->load(std::memory_order_acquire)) return;   // already closing
    if (main_window_close_) {
        main_window_close_();
        return;
    }
    // A bare AppContext, no app run attached: the same end as a window close, minus the frame
    // a running app still owes.
    if (closed_) closed_->store(true, std::memory_order_release);
    if (clock_) clock_->clear();
    backend_->quit();
}

void AppContext::serve_window_requests(WidgetTree& tree) {
    if (!backend_->opens_windows()) return;   // the browser: no opener, so docks float cards
    tree.set_window_opener(
        [this](WidgetTree::WindowRequest r) { post([this, r = std::move(r)] { open_requested(r); }); },
        [this](WindowId id) { post([this, id] { close_window(id); }); });
}

void AppContext::window_closed(WindowId id) {
    auto it = on_window_closed_.find(id);
    if (it == on_window_closed_.end()) return;
    auto done = std::move(it->second);
    on_window_closed_.erase(it);
    requested_.erase(id);
    if (done) done();
}

void AppContext::set_theme(const Theme& t) {
    follow_system_theme_ = false;
    apply_theme(t);
}

void AppContext::follow_system_theme() {
    follow_system_theme_ = true;
    apply_theme(system_dark_ ? dark_theme() : light_theme());
}

void AppContext::main_window_resized(const WindowResize& r) {
    if (!geometry_ || picture_.size) return;
    geometry_->maximized.set(r.maximized);
    if (r.maximized) return;   // the size to come back to stays
    bool custom = window_->decoration_mode() == DecorationMode::Custom;
    const int h = r.height + (custom ? static_cast<int>(WindowChrome::title_bar_h.raw()) : 0);
    // On the screen, where the window opens again before any zoom is set.
    geometry_->width.set(static_cast<int>(std::lround(static_cast<float>(r.width) * zoom_)));
    geometry_->height.set(static_cast<int>(std::lround(static_cast<float>(h) * zoom_)));
}

void AppContext::main_window_moved(const WindowMove& m) {
    if (!geometry_ || m.maximized) return;
    geometry_->x.set(m.x);
    geometry_->y.set(m.y);
    geometry_->positioned.set(true);
}

void AppContext::system_theme_changed(bool dark) {
    system_dark_ = dark;
    if (follow_system_theme_) apply_theme(dark ? dark_theme() : light_theme());
}

void AppContext::show_message(MessageKind kind, std::string title, std::string text) {
    if (auto* services = backend_->platform_services())
        services->show_message(window_->id(), kind, std::move(title), std::move(text));
}

void AppContext::request_attention() const {
    if (auto* services = backend_->platform_services()) services->request_attention(window_->id());
}

bool AppContext::in_front() const {
    auto* services = backend_->platform_services();
    return !services || services->in_front();
}

void AppContext::set_logic_wrapper(std::function<void(std::function<void()>)> w) {
    if (logic_wrapper_) *logic_wrapper_ = std::move(w);
    else logic_wrapper_ = std::make_shared<std::function<void(std::function<void()>)>>(std::move(w));
}

void AppContext::post(std::function<void()> fn) {
    if (!fn) return;
    if (closed_ && closed_->load(std::memory_order_acquire)) return;
    if (detail_is_logic_thread()) {
        if (detail_in_mutation_batch()) {
            // Re-entrant from within a batch drain — defer publish to the
            // outer batch's tail (publish-after-whole-batch ordering).
            run_wrapped(std::move(fn));
            return;
        }
        run_wrapped([fn = std::move(fn), this]{
            fn();
            if (drain_publish_ && *drain_publish_) (*drain_publish_)();
        });
        return;
    }
    post_deferred(std::move(fn));
}

void AppContext::enqueue(std::function<void()> fn) {
    if (closed_ && closed_->load(std::memory_order_acquire)) return;
    queue_->push(std::move(fn));
    schedule_drain();
}

void AppContext::schedule_drain() {
    if (loop_drains_posts_)   // the runtime's own loop calls drain_posted() each turn
        return;
    if (scheduled_->raise()) {
        exec::start_detached(stdexec::schedule(sched_)
                             | stdexec::then([this] {
                                   PRISM_PROFILE_SCOPE("logic loop"); // one block per loop turn
                                   drain_queue();
                               }));
    }
}

void AppContext::drain_queue() {
    apply_wrapper(logic_wrapper_, [&] {
        {
            PRISM_PROFILE_SCOPE("update hooks");   // the queued work one loop turn runs
            run_mutations(take_queued());
        }
        run_publish_tail();
        scheduled_->lower();
        if (!queue_->empty()) schedule_drain();
    });
}

std::vector<std::function<void()>> AppContext::take_queued() {
    std::vector<std::function<void()>> batch;
    while (auto f = queue_->pop()) batch.push_back(std::move(*f));
    return batch;
}

void AppContext::run_mutations(std::vector<std::function<void()>> batch) {
    detail_in_mutation_batch() = true;
    for (auto& f : batch) {
        try {
            f();
        } catch (...) {
            report_unhandled_error(std::current_exception());
        }
    }
    detail_in_mutation_batch() = false;
}

void AppContext::deliver_pending() {
    run_wrapped([this] { run_publish_tail(); });
}

void AppContext::run_publish_tail() {
    if (!drain_publish_ || !*drain_publish_) return;
    try {
        (*drain_publish_)();
    } catch (...) {
        report_unhandled_error(std::current_exception());
    }
}

void AppContext::open_requested(const WidgetTree::WindowRequest& r) {
    auto model = std::make_unique<RequestedView>(RequestedView{r.build});
    WindowId id = open_window(*model, {.title = r.title.c_str(), .width = 480, .height = 360});
    if (id != 0) {
        if (auto* e = registry_->find(id)) serve_window_requests(*e->tree);
        requested_[id] = std::move(model);
        on_window_closed_[id] = r.on_closed;
    }
    if (r.on_opened) r.on_opened(id);
}

void AppContext::apply_theme(const Theme& t) {
    // An app with colours of its own keeps them in a picture of the kind they are.
    asked_theme_ = picture_.dark && *picture_.dark != t.is_dark() ? (*picture_.dark ? dark_theme() : light_theme()) : t;
    theme_ = compact_ ? compact_spacing(asked_theme_) : asked_theme_;
    registry_->for_each([&](WindowId, WindowRegistry::Entry& e) { e.tree->set_theme(theme_); });
    if (theme_change_) theme_change_(theme_);
}

bool AppContext::look_as_the_picture_asks() {
    if (!picture_.dark || *picture_.dark == theme_.is_dark()) return false;
    apply_theme(Theme{asked_theme_});
    return true;
}

void AppContext::set_compact(bool on) {
    compact_ = on;
    apply_theme(Theme{asked_theme_});
}

void AppContext::set_zoom(float factor) {
    if (!(factor > 0.f)) return;
    zoom_ = std::clamp(factor, min_zoom, max_zoom);
    backend_->set_zoom(zoom_);
}

bool AppContext::set_mono_font(const std::string& path) {
    if (!backend_->set_mono_font(path)) return false;
    registry_->set_text_measurer(backend_->text_measurer());
    return true;
}

namespace app_run_detail {

namespace {
Height title_bar_of(const Window& window) {
    return window.decoration_mode() == DecorationMode::Custom ? WindowChrome::title_bar_h : Height{0.f};
}

// Debug builds: a field set by every build republishes forever; say once which widget shows it.
// More frames than an animation has whose steps are taken in the build, as the glide of a tidied board.
[[maybe_unused]] constexpr std::size_t most_in_a_row = 120;

void warn_if_built_in_a_loop([[maybe_unused]] std::size_t in_a_row, [[maybe_unused]] const std::vector<WidgetId>& changed) {
#ifndef NDEBUG
    static bool warned = false;
    if (in_a_row > most_in_a_row && !changed.empty() && !std::exchange(warned, true))
        std::fprintf(stderr, "prism: widget %llu changes in every frame's build, so every frame asks for another\n",
                     static_cast<unsigned long long>(changed.front()));
#endif
}
} // namespace

void AppRun::run(std::function<void(AppContext&)> setup) {
    logic_thread_ = std::thread([this, setup = std::move(setup)] { logic_main(std::move(setup)); });

    backend_.run([this](const WindowEvent& we) { pump_event(we); });
    // The window is gone, even when the app refused to close.
    exec::start_detached(stdexec::schedule(sched_) | stdexec::then([this, wrapper = logic_wrapper_holder_] {
        AppContext::apply_wrapper(wrapper, [this] { end(); });
    }));

    // Finish only after the pump returned: it keeps dispatching already-queued OS events
    // after quit(), and each one schedules onto this loop (see app.hpp). Close the gate
    // first: after this, no cross-thread post() or wake can reach the finishing run_loop.
    // (Python's PostHandle path does not go through the gate -- see prism_ext.cpp.)
    ctx_holder_->close_waker();   // a deadline firing from here on posts nothing
    loop_.finish();
    logic_thread_.join();
    deadline_timer_.reset();   // after the join: the logic thread arms it until then
}

void AppRun::run_due_wakes() {
    auto now = DeadlineTimer::clock::now();
    registry_.for_each([now](WindowId, WindowRegistry::Entry& e) { e.tree->tick(now); });
    if (tick_scheduled_ && now >= next_tick_) {   // the frame's tick (schedule_tick); the
        tick_scheduled_ = false;                  // drain and publish after this queue the next
        last_tick_ = now;
        anim_clock_.tick(now);
    } else if (tick_scheduled_) {
        deadline_timer_->arm(next_tick_);         // woken early, for a tree's own deadline
    }
    arm_deadlines();
}

#ifdef PRISM_DEBUG_TOOLS_ENABLED
void AppRun::reset_debug_inspector() {
    debug_window_id_.reset();
    debug_controller_.reset();
    post_dispatch_hook_ = nullptr;
    // Closing the inspector (either path) must not leave a stale highlight rect on the
    // main window with no inspector left to explain it.
    if (auto* primary_entry = registry_.find(primary_id_))
        primary_entry->tree->set_debug_highlight(std::nullopt);
}

void AppRun::on_inspector_hotkey(const KeyPress& kp) {
    if (kp.key != keys::i || !(kp.mods & mods::ctrl) || !(kp.mods & mods::shift))
        return;
    if (!debug_window_id_) {
        auto* win = backend_.request_window(WindowConfig{.title = "PRISM Tree Inspector",
                                                          .decoration = DecorationMode::Custom});
        if (!win) return; // request failed — stay dormant, try again on next hotkey press
        auto* primary_entry = registry_.find(primary_id_);
        if (!primary_entry) return;
        debug_window_id_ = registry_.add(*win, debug_model_);
        auto* debug_entry = registry_.find(*debug_window_id_);
        if (!debug_entry) return;
        debug_controller_.emplace(*primary_entry->tree, *debug_entry->tree, debug_model_);
        ctx_holder_->set_post_dispatch_hook([this] {
            if (debug_controller_) debug_controller_->refresh();
        });
    } else {
        registry_.remove(*debug_window_id_);
        backend_.close_window(*debug_window_id_);
        reset_debug_inspector();
    }
}
#endif

// simplify: every publish copies the menus to compare them; have the tree say when one changed if
// a long menu ever shows in a profile (macOS only).
void AppRun::publish_menu_bar(WindowId id, WindowRegistry::Entry& entry) {
    auto* services = backend_.platform_services();
    if (!services || !services->has_menu_bar()) return;
    auto menus = entry.tree->menu_bar();
    if (menus == entry.menu_bar) return;
    entry.menu_bar = menus;
    services->set_menu_bar(id, std::move(menus));
}

void AppRun::publish_entry(WindowId id, WindowRegistry::Entry& entry) {
    if (auto* services = backend_.platform_services()) entry.tree->set_system_menu_bar(services->has_menu_bar());
    entry.tree->set_title_band(entry.window->menu_band());
    {
        PRISM_PROFILE_SCOPE("snapshot");
        entry.current_snap = std::shared_ptr<const SceneSnapshot>(
            entry.tree->build_snapshot(static_cast<float>(entry.width),
                                        static_cast<float>(entry.height),
                                        ++entry.version));
    }
    publish_menu_bar(id, entry);
    if (id == primary_id_) write_asked_widget_list(entry.tree->root(), title_bar_of(*entry.window));
    backend_.submit(id, entry.current_snap);
    backend_.wake();
    // A field set while the frame was built (a board's fit, made in its layout) gets the next
    // frame, asked for at once.
    // simplify: unpaced: a field set in every build would publish as fast as the loop turns
    // (debug builds say which widget). Pace these publishes with the tick if one ever must.
    const auto changed = entry.tree->clear_dirty();
    entry.republished_in_a_row = changed.empty() ? 0 : entry.republished_in_a_row + 1;
    warn_if_built_in_a_loop(entry.republished_in_a_row, changed);
    if (entry.tree->any_dirty()) publish_after_input(std::nullopt);
    if (const auto due = entry.tree->next_wake()) deadline_timer_->arm(*due);   // one set while building
#ifdef PRISM_DEBUG_TOOLS_ENABLED
    if (id == primary_id_ && debug_controller_)
        debug_controller_->update_stats(*entry.current_snap);
#endif
}

void AppRun::publish_dirty() {
    registry_.for_each_dirty([this](WindowId id, WindowRegistry::Entry& entry) {
        publish_entry(id, entry);
    });
}

// One tick per frame: the screen shows no more, and ticking as fast as the loop turns kept a
// core busy for as long as anything animated. A tick due later waits on the deadline timer.
void AppRun::schedule_tick() {
    if (!anim_clock_.active() || tick_scheduled_) return;
    tick_scheduled_ = true;
    next_tick_ = last_tick_ + backend_.frame_interval();
    if (AnimationClock::clock::now() < next_tick_) {
        deadline_timer_->arm(next_tick_);   // run_due_wakes() ticks it
        return;
    }
    exec::start_detached(
        stdexec::schedule(sched_)
        | stdexec::then([this, logic_wrapper_holder = logic_wrapper_holder_] {
            PRISM_PROFILE_SCOPE("logic loop"); // one block per loop turn
            auto do_tick = [this] {
                tick_scheduled_ = false;
                last_tick_ = AnimationClock::clock::now();
                anim_clock_.tick(last_tick_);
                // schedule_tick() inside the shared tail no-ops when the
                // clock went inactive, matching the old guarded reschedule.
                (*mutation_drain_publish_)();
            };
            AppContext::apply_wrapper(logic_wrapper_holder, do_tick);
        })
    );
}

void AppRun::publish_after_input(std::optional<WindowId> resized_window) {
    if (resized_window && !std::ranges::contains(resized_, *resized_window)) resized_.push_back(*resized_window);
    if (std::exchange(publish_queued_, true)) return;
    exec::start_detached(
        stdexec::schedule(sched_)
        | stdexec::then([this, logic_wrapper_holder = logic_wrapper_holder_, closed = mutation_closed_] {
            PRISM_PROFILE_SCOPE("logic loop"); // one block per loop turn
            AppContext::apply_wrapper(logic_wrapper_holder, [this, closed] {
                publish_queued_ = false;
                if (closed->load(std::memory_order_acquire)) return;
                for (auto id : std::exchange(resized_, {}))
                    if (auto* e = registry_.find(id)) publish_entry(id, *e);
                publish_dirty();
            });
        })
    );
}

void AppRun::attach_blocks() {
    registry_.for_each([this](WindowId, WindowRegistry::Entry& entry) {
        entry.tree->attach_blocks(*ctx_holder_);
    });
}

void AppRun::drain_publish() {
    attach_blocks();   // blocks built since the last turn (a window opened, a page shown)
    registry_.for_each([](WindowId, WindowRegistry::Entry& entry) {
        entry.tree->drain_shared();
    });
    publish_dirty();
    schedule_tick();
}

void AppRun::arm_deadlines() {
    registry_.for_each([this](WindowId, WindowRegistry::Entry& e) {
        if (auto due = e.tree->next_wake()) deadline_timer_->arm(*due);
    });
}

void AppRun::logic_main(std::function<void(AppContext&)> setup) {
    prism::profile::name_thread("logic");
    detail_is_logic_thread() = true;
    core::logic_thread.store(std::this_thread::get_id());
    backend_.wait_ready();
    registry_.for_each([this](WindowId id, WindowRegistry::Entry& entry) {
        publish_entry(id, entry);
    });

    auto& ctx = *ctx_holder_;

#ifdef PRISM_DEBUG_TOOLS_ENABLED
    // Live tree inspector, toggled by Ctrl+Shift+I. This installs the sole
    // global-key-handler/post-dispatch-hook slots AppContext exposes — an
    // app's own setup() calling set_global_key_handler/set_post_dispatch_hook
    // below would silently override this wiring. Known limitation, not solved
    // here (see commit message).
    ctx.set_global_key_handler([this](const KeyPress& kp) { on_inspector_hotkey(kp); });
#endif

    attach_blocks();
    if (setup) {
        setup(ctx);
        publish_dirty();   // what setup changed or opened (a theme, a second window)
        schedule_tick();
    }
    if (ctx.look_as_the_picture_asks()) publish_dirty();
    // A Shared or Channel written before its waker was bound, or before setup() let other threads
    // post, woke nobody. Delivered here and not by a queued turn, which a post made meanwhile
    // would join, ahead of the input sent before it.
    ctx.deliver_pending();

    // Each turn the loop runs is one "logic loop" block (marked where the turn is scheduled:
    // the queue drain, input dispatch, the tick, publish-after-input), so a block ends before
    // the loop waits for the next item -- a whole-run block would vanish once the ring wraps.
    loop_.run();
    core::logic_thread.store(std::thread::id{});   // the model is the caller's again
}

void AppRun::pump_event(const WindowEvent& we) {
    const auto& ev = we.event;
    WindowId wid = we.window;
    auto wrapper_for_dispatch = logic_wrapper_holder_;
    exec::start_detached(
        stdexec::schedule(sched_)
        | stdexec::then([this, ev, wid, shown = we.shown, wrapper_for_dispatch] {
            PRISM_PROFILE_SCOPE("logic loop"); // one block per loop turn
            AppContext::apply_wrapper(wrapper_for_dispatch, [this, ev, wid, shown] {
                dispatch(ev, wid, shown);
            });
        })
    );
}

void AppRun::dispatch(const InputEvent& ev, WindowId wid, const std::shared_ptr<const SceneSnapshot>& shown) {
    if (mutation_closed_->load(std::memory_order_acquire)) return;
    if (std::holds_alternative<WindowClose>(ev)) {
        handle_close(wid);
        return;
    }
    if (auto* st = std::get_if<SystemTheme>(&ev)) {   // every window's, not one's
        ctx_holder_->system_theme_changed(st->dark);
        publish_dirty();
        return;
    }

    auto* entry = registry_.find(wid);
    if (!entry) return;

    bool needs_publish = update_window(ev, wid, *entry);
    if (auto* kp = std::get_if<KeyPress>(&ev)) {
        entry = handle_key(*kp, wid);
        if (!entry) return;
    }
    deliver(*entry, ev, wid, shown, needs_publish);
}

void AppRun::end() {
    if (mutation_closed_->load(std::memory_order_acquire)) return;
    if (publish_queued_) publish_dirty();   // the frame input still owes
    anim_clock_.clear();
    mutation_closed_->store(true, std::memory_order_release);
    backend_.quit();
}

void AppRun::handle_close(WindowId wid) {
    if (wid == primary_id_ || wid == 0) {   // 0: the whole app was asked to quit
        if (ctx_holder_->may_close()) end();
        else publish_dirty();   // the question it shows, say
    } else {
        registry_.remove(wid);
        backend_.close_window(wid);
        ctx_holder_->window_closed(wid);   // a widget's window: tell the widget
        publish_dirty();                  // what that changed (a panel docked again)
#ifdef PRISM_DEBUG_TOOLS_ENABLED
        if (debug_window_id_ && wid == *debug_window_id_)
            reset_debug_inspector();
#endif
    }
}

bool AppRun::update_window(const InputEvent& ev, WindowId wid, WindowRegistry::Entry& entry) {
    bool needs_publish = false;
    if (auto* resize = std::get_if<WindowResize>(&ev)) {
        entry.width = resize->width;
        entry.height = resize->height;
        needs_publish = true;
        if (wid == primary_id_) ctx_holder_->main_window_resized(*resize);
    }
    if (auto* move = std::get_if<WindowMove>(&ev); move && wid == primary_id_)
        ctx_holder_->main_window_moved(*move);
    return needs_publish;
}

WindowRegistry::Entry* AppRun::handle_key(const KeyPress& kp, WindowId wid) {
    // Sees every key, shortcuts included (e.g. Ctrl+V, which the focused text widget also
    // gets as a Paste event) -- not a consuming handler.
    if (global_key_handler_) global_key_handler_(kp);
    return registry_.find(wid);
}

void AppRun::deliver(WindowRegistry::Entry& entry, const InputEvent& ev, WindowId wid,
                     const std::shared_ptr<const SceneSnapshot>& shown, bool needs_publish) {
    // Against the frame the user saw, if the backend says which (see WindowEvent).
    const SceneSnapshot* seen = shown ? shown.get() : entry.current_snap.get();
    widget_detail::route_event(*entry.tree, seen, ev);
    if (auto* drop = std::get_if<FileDrop>(&ev); drop && ctx_holder_->file_drop_handler())
        ctx_holder_->file_drop_handler()(*drop);
    if (entry.current_snap)
        entry.window->set_cursor(entry.tree->desired_cursor());

    entry.tree->drain_shared();
    if (post_dispatch_hook_) post_dispatch_hook_();
    publish_after_input(needs_publish ? std::optional{wid} : std::nullopt);
    schedule_tick();
    arm_deadlines();
}

} // namespace app_run_detail

} // namespace prism::app
