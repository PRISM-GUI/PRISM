#pragma once
// Logic-thread posting, transaction buffering, field dispatch, and the Slot/PyHolder plumbing.

#include "common.hpp"

// Defined near NB_MODULE below, alongside the rest of the prism.on_error() error hub —
// forward-declared here since every Python callback wrapper in this file uses it.
inline void report_python_callback_error();

// Python-facing spelling of a scalar field type, for TypeError messages (validator
// rejects, derived recompute cast failures).
template <typename T>
inline const char* py_type_name() {
    if constexpr (std::is_same_v<T, int>) return "int";
    else if constexpr (std::is_same_v<T, double>) return "float";
    else if constexpr (std::is_same_v<T, std::string>) return "str";
    else if constexpr (std::is_same_v<T, bool>) return "bool";
    else return "value";
}

// Global PostHandle for off-thread posting (set during prism.run, cleared after).
// Holds weak_ptrs to the mutation queue so post after model_app returns is not UAF.
inline std::mutex g_handle_mutex;
inline std::optional<AppContext::PostHandle> g_post_handle;
// The running app's context, for its platform services (file dialogs, message boxes); set by
// run()/_run_headless()'s setup, cleared with g_post_handle. Guarded by g_handle_mutex.
inline AppContext* g_ctx = nullptr;
// What other threads changed during a start-up, however long it is: it belongs to the logic thread
// already, so a direct write would race with it. In order, for handle_is_ready(). Guarded by g_handle_mutex.
inline std::vector<std::function<void()>> g_startup_posts;
inline std::atomic<bool> g_has_handle{false};
inline std::atomic<bool> g_run_guard{false};
inline std::atomic<bool> g_app_closed{false};
// simplify: g_app_closed is global, not per-generation. After run we clear it
// immediately so next test's pre-run dispatch is NoApp (direct) not Closed.
// This drops the post-close guarantee for late posts from the *old* Model
// after the next run starts — acceptable: production runs once, pytest
// reuses the same process sequentially. Proper per-generation tracking
// would keep Closed for old-gen handles until next gen installs.

// Test-only: makes the next run()/_run_headless() call throw immediately after
// acquiring g_run_guard, before touching the backend/model_app — a stand-in for
// model_app() itself throwing (no real path exists to trigger that from Python;
// every callback model_app calls synchronously is already exception-guarded).
// Exercises RunGuardReset below: a second run() after the forced failure must work.
inline std::atomic<bool> g_fail_next_run{false};

// prism.on_file_drop's callback, called on the logic thread for every drop; may be set before a
// run or during it.
inline std::mutex g_file_drop_mutex;
inline std::shared_ptr<struct PyHolder> g_file_drop;
// Models shown by prism.open_window, kept alive while their windows may exist (until the run ends).
inline std::mutex g_window_models_mutex;
inline std::vector<std::shared_ptr<struct PyHolder>> g_window_models;
inline void call_file_drop(const prism::input::FileDrop& drop);
inline std::mutex g_close_request_mutex;
inline std::shared_ptr<struct PyHolder> g_close_request;
inline bool python_may_close();
inline std::mutex g_theme_change_mutex;
inline std::shared_ptr<struct PyHolder> g_theme_change;

// run()/_run_headless() must reset g_run_guard/g_has_handle/g_post_handle/g_app_closed
// on every exit path, including model_app() throwing — otherwise a failed run leaves
// g_run_guard stuck true and every subsequent run()/_run_headless() call raises
// "prism.run already running" forever. Constructed right after the CAS that claims
// g_run_guard, so its destructor always runs exactly once per successful claim,
// success or exception.
struct RunGuardReset {
    // Runs as run()/_run_headless() return, with the GIL held again: the windows are gone, so
    // the models prism.open_window kept for them can go too.
    ~RunGuardReset() {
        {
            std::lock_guard<std::mutex> lk(g_window_models_mutex);
            g_window_models.clear();
        }
        std::vector<std::function<void()>> never_run;   // of a run that ended as it started
        {
            std::lock_guard<std::mutex> lk(g_handle_mutex);
            never_run.swap(g_startup_posts);
            g_post_handle.reset();
            g_ctx = nullptr;
            g_app_closed.store(true, std::memory_order_release);
        }
        g_has_handle.store(false, std::memory_order_release);
        g_run_guard.store(false, std::memory_order_release);
        g_app_closed.store(false, std::memory_order_release);
    }
};

enum class PostResult { Posted, NoApp, Closed };

// What a turn of the posts' queue needs, kept alive until it ran.
struct PostQueue {
    std::shared_ptr<mpsc_queue<std::function<void()>>> queue;
    std::shared_ptr<std::function<void()>> publish;   // may be null
    AppContext::scheduler_type sched;
};

inline void run_reported(const std::function<void()>& fn) {
    try {
        fn();
    } catch (...) {
        prism::core::report_unhandled_error(std::current_exception());
    }
}

// Runs what was queued when it began, then publishes.
inline void run_queued(const PostQueue& p) {
    std::vector<std::function<void()>> batch;
    while (auto f = p.queue->pop()) batch.push_back(std::move(*f));
    prism::app::detail_in_mutation_batch() = true;
    for (const auto& f : batch) run_reported(f);
    prism::app::detail_in_mutation_batch() = false;
    if (p.publish && *p.publish) run_reported(*p.publish);
}

// One turn per post, in the loop's own order: a function runs before the input its thread asked for after it. The
// first turn runs all that waits, and the others find nothing. A loop here instead would never end when threads ask
// faster than it answers, and neither input nor the end would come. Once the interpreter is finalized, nothing
// queued may run: it may hold Python callbacks.
inline void schedule_turn(PostQueue p) {
    auto sched = p.sched;
    exec::start_detached(stdexec::schedule(sched) | stdexec::then([p = std::move(p)] {
        if (p.queue->empty() || !Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        run_queued(p);
    }));
}

// True while another thread's start-up is under way: the run began, its handle is not set yet. Never on
// the threads that do it (one builds the first view, the logic thread publishes it): the handle comes
// after what they do now.
inline bool starts_elsewhere() {
    return g_run_guard.load(std::memory_order_acquire) && !g_has_handle.load(std::memory_order_acquire) &&
           !prism::app::detail_building_first_view() && !prism::app::detail_is_logic_thread();
}

// Lets that start-up finish, so that what this thread does next comes after it: only a thread that holds
// the GIL may keep it from that. No longer than a second: a long start-up does not hold the others.
inline void let_it_start() {
    if (!starts_elsewhere() || !Py_IsInitialized() || !holds_gil()) return;
    nb::gil_scoped_release release;
    for (int i = 0; i < 1000 && !g_has_handle.load(std::memory_order_acquire); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

inline PostResult try_post_via_handle_impl(std::function<void()> fn, bool allow_logic_thread) {
    if (!allow_logic_thread && prism::app::detail_is_logic_thread()) return PostResult::NoApp;
    let_it_start();
    std::optional<AppContext::PostHandle> hopt;
    {
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (starts_elsewhere() && !g_app_closed.load(std::memory_order_acquire)) {
            g_startup_posts.push_back(std::move(fn));
            return PostResult::Posted;
        }
        if (!g_has_handle.load(std::memory_order_acquire) || !g_post_handle) {
            return g_app_closed.load(std::memory_order_acquire) ? PostResult::Closed : PostResult::NoApp;
        }
        hopt = *g_post_handle;
    }
    auto& h = *hopt;
    auto q = h.queue.lock();
    if (!q) return PostResult::Closed;
    auto closed_flag = h.closed.lock();
    if (!closed_flag || closed_flag->load(std::memory_order_acquire)) {
        g_app_closed.store(true, std::memory_order_release);
        return PostResult::Closed;
    }
    // Built, and dropped, outside the gate: what a queue holds when it goes is dropped with it,
    // and a Python object's destructor takes the GIL, which nothing may wait for under the gate.
    PostQueue turn{q, h.drain_publish.lock(), h.sched};
    // The push and its turn are one step with close_waker(): a close in flight
    // waits for them, and a finished one refuses them instead of leaving `fn` on a queue whose
    // loop is gone. Two references only: what the gate is handed stays out of the heap.
    const bool open = h.if_open([&] {
        turn.queue->push(std::move(fn));
        schedule_turn(std::move(turn));
    });
    if (open) return PostResult::Posted;
    g_app_closed.store(true, std::memory_order_release);
    return PostResult::Closed;
}

inline PostResult try_post_any_thread(std::function<void()> fn) {
    return try_post_via_handle_impl(std::move(fn), true);
}

// Runs `fn` with the running app's context, on the logic thread: what a prism function that changes the app
// does. Posting takes g_handle_mutex, so the context is read inside the post.
inline void post_to_app(std::function<void(AppContext&)> fn) {
    (void)try_post_any_thread([fn = std::move(fn)] {
        AppContext* ctx = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_handle_mutex);
            ctx = g_ctx;
        }
        if (ctx) fn(*ctx);
    });
}

// In a run's setup, on the logic thread: other threads may post from here on, after what they gave during the start-up.
inline void handle_is_ready(AppContext& ctx) {
    {
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        g_post_handle = ctx.post_handle();
        g_ctx = &ctx;
        auto queue = g_post_handle->queue.lock();
        for (auto& given : std::exchange(g_startup_posts, {})) queue->push(std::move(given));
        g_has_handle.store(true, std::memory_order_release);
        g_app_closed.store(false, std::memory_order_release);
    }
    (void)try_post_any_thread([] {});   // the queue is drained at the loop's first turn
}

inline void ensure_idle_wake() {
    if (prism::app::detail_in_mutation_batch()) return;
    (void)try_post_any_thread([] {});
}

#include <future>

// Serializes every direct (non-posted) dispatch fallback below. Those paths carry
// a "pre-run single-threaded" assumption that only ever held because the GIL
// serialized callers; on free-threaded builds several threads can run model
// mutations concurrently here (e.g. a worker pool storming plot ops before the
// app starts — the 3.14t segfault in test_worker_pool_plot_example). Recursive:
// a direct mutation can fire on_change into Python code that re-enters another
// direct dispatch on the same thread. Taken through DirectDispatch only.
inline std::recursive_mutex g_direct_dispatch_mutex;

// Waits for its turn without the GIL: the thread that has it may be in Python code it calls (a tree source asked for
// its rows), which needs the GIL to end.
class DirectDispatch {
public:
    DirectDispatch() {
        if (lock_.try_lock()) return;
        std::optional<nb::gil_scoped_release> release;
        if (Py_IsInitialized() && holds_gil()) release.emplace();
        lock_.lock();
    }

private:
    std::unique_lock<std::recursive_mutex> lock_{g_direct_dispatch_mutex, std::defer_lock};
};

// The window closed and its logic thread is at its last turn: lets that end, so that what this thread does with the
// model comes after it. Half a second at most: the logic thread may be waiting for this one (a worker it joins).
inline void let_it_end() {
    if (prism::core::may_change_model()) return;
    std::optional<nb::gil_scoped_release> release;
    if (Py_IsInitialized() && holds_gil()) release.emplace();
    for (int i = 0; i < 500 && !prism::core::may_change_model(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

// With no app to ask, or none any more: on this thread. A reader may work on a copy of its own (a picture of a
// diagram), whose changes are let through.
template <typename T>
T read_here(const std::function<T()>& reader) {
    DirectDispatch alone;
    struct Lent {
        bool before = std::exchange(prism::core::model_lent(), true);
        ~Lent() { prism::core::model_lent() = before; }
    } lent;
    return reader();
}

enum class AppState { None, Open, Closed };

inline AppState app_state() {
    std::lock_guard<std::mutex> lk(g_handle_mutex);
    if (!g_has_handle.load(std::memory_order_acquire) || !g_post_handle) return AppState::None;
    if (g_app_closed.load(std::memory_order_acquire)) return AppState::Closed;
    const auto closed = g_post_handle->closed.lock();
    return closed && !closed->load(std::memory_order_acquire) ? AppState::Open : AppState::Closed;
}

template <typename T>
T dispatch_sync_read(std::function<T()> reader) {
    if (prism::app::detail_is_logic_thread()) return reader();
    let_it_start();
    const AppState state = app_state();   // the reader never runs under g_handle_mutex: it may take it itself, to read g_ctx
    if (state == AppState::Closed) let_it_end();
    if (state != AppState::Open) return read_here(reader);
    auto prom = std::make_shared<std::promise<T>>();
    auto fut = prom->get_future();
    PostResult pr = try_post_via_handle_impl([reader, prom]() mutable {
        try { prom->set_value(reader()); }
        catch (...) { try { prom->set_exception(std::current_exception()); } catch (...) {} }
    }, false);
    if (pr != PostResult::Posted) {   // closed since
        let_it_end();
        return read_here(reader);
    }
    // Block caller (off logic thread) until logic thread runs reader — release GIL while
    // waiting, same guard as the spins above (this thread may not hold the GIL here either).
    {
        std::optional<nb::gil_scoped_release> rel;
        if (Py_IsInitialized() && holds_gil()) rel.emplace();
        fut.wait();
    }
    return fut.get();
}

// What the running app answers on the logic thread, or `when_none` when none runs.
template <typename T>
T read_from_app(std::function<T(AppContext&)> reader, T when_none) {
    return dispatch_sync_read<T>([reader = std::move(reader), when_none = std::move(when_none)]() mutable -> T {
        AppContext* ctx = nullptr;
        {
            std::lock_guard<std::mutex> lk(g_handle_mutex);
            ctx = g_ctx;
        }
        return ctx ? reader(*ctx) : when_none;
    });
}

// Transaction buffering — Python thread-local coalescing into one logic-thread closure.
// Matches doc/design/python-sdk.md §2: `with prism.transaction():` enqueues single closure.
// Uses C++ thread_local(TransactionState) semantics but buffered per-Python-thread pre-dispatch.
inline thread_local int txn_depth = 0;
struct TxnBuffer {
    std::vector<std::function<void()>> queue;
    std::vector<size_t> marks;
};
// Behind a function, not an inline variable: MinGW's GCC defines the initialiser of one in every object file.
inline TxnBuffer& txn_buffer() {
    thread_local TxnBuffer buffer;
    return buffer;
}
inline bool txn_active() { return txn_depth > 0; }

inline void txn_flush_batch() {
    if (txn_buffer().queue.empty()) return;
    auto batch = std::move(txn_buffer().queue);
    txn_buffer().queue.clear();
    txn_buffer().queue.shrink_to_fit();
    txn_buffer().marks.clear();
    if (prism::app::detail_is_logic_thread()) {
        // GIL needed: field->set will emit copying handlers holding Python objects.
        nb::gil_scoped_acquire gil;
        prism::TransactionGuard g;
        for (auto& fn : batch) fn();
        // If inside outer batch drain, defer publish to outer tail; else wake directly via tail if available.
        if (prism::app::detail_in_mutation_batch()) return;
        // Try direct tail if we have handle, else fallback to coalesced wake.
        {
            std::optional<AppContext::PostHandle> hopt;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                if (g_has_handle.load(std::memory_order_acquire) && g_post_handle) hopt = *g_post_handle;
            }
            if (hopt) {
                auto tail = hopt->drain_publish.lock();
                auto closed_flag = hopt->closed.lock();
                if (tail && *tail && closed_flag && !closed_flag->load(std::memory_order_acquire)) {
                    (*tail)();
                    return;
                }
            }
        }
        ensure_idle_wake();
        return;
    }
    // Off-thread: posted to a live app, dropped once it closed, or applied directly with no
    // app -- decided as a single set decides it (try_post_via_handle_impl), which waits out
    // the startup window where the app runs but cannot take posts yet. Deciding here without
    // that wait applied the batch directly while the logic thread was already running.
    auto shared = std::make_shared<std::vector<std::function<void()>>>(std::move(batch));
    auto apply = [shared] {
        prism::TransactionGuard g;
        for (auto& fn : *shared) fn();
    };
    if (try_post_via_handle_impl(apply, false) != PostResult::NoApp) return;
    DirectDispatch alone;
    apply();
}

template <typename T>
inline bool txn_buffer_or_dispatch(std::shared_ptr<void> keep, Field<T>* field, const T& v) {
    if (!txn_active()) return false;
    T copy = v;
    txn_buffer().queue.emplace_back([keep, field, copy = std::move(copy)]() mutable {
        field->set(std::move(copy));
    });
    return true;
}

// Helper to post or direct-set a Field. `keep` is the owning shared_ptr (standalone
// handle state, or a Bound* handle's SlotBase owner) that the posted closure must
// hold so `field` cannot be freed before the logic thread runs it.
template <typename T>
void field_set_dispatch(std::shared_ptr<void> keep, Field<T>* field, T v) {
    if (txn_buffer_or_dispatch(keep, field, v)) return;
    if (!prism::app::detail_is_logic_thread()) {
        T copy = v;
        auto res = try_post_via_handle_impl([keep, field, copy = std::move(copy)]() mutable {
            field->set(std::move(copy));
        }, false);
        if (res == PostResult::Posted) return;
        if (res == PostResult::Closed) return; // post-close: no-op per spec (no direct fallback)
        // NoApp: fall through to direct (pre-run single-threaded)
    }
    if (prism::app::detail_is_logic_thread() && Py_IsInitialized()) {
        nb::gil_scoped_acquire gil;
        field->set(std::move(v));
    } else {
        DirectDispatch alone;
        field->set(std::move(v));
    }
}

// apply_validator is defined near NB_MODULE (needs nb::dict/attr access on `self`);
// forward-declared here so field_add_dispatch below can call it.
template <typename T> T apply_validator(nb::object self, T v);

// Releases one nb::object's Python reference, guarded against the two hazards every
// destructor in this file that can run off a posted/queued closure faces: the
// mutation queue is destroyed by run() with the GIL released (model_app.hpp:190),
// and CPython flips Py_IsInitialized() to false partway through Py_FinalizeEx(),
// well before it finishes clearing module globals and running the final GC passes
// — so ordinary, still-GIL-holding teardown (e.g. a module-level Model dropping to
// a zero refcount at shutdown) can run with Py_IsInitialized() already false.
// Checking GIL-held first (not Py_IsInitialized()) is therefore the right signal:
// decref'ing is safe whenever this thread already holds the GIL, regardless of that
// flag — only fall back to leaking (`.release()`) when there's truly no GIL to
// decref under and no interpreter left to acquire one on. Shared by every site that
// used to duplicate this dance: PyHolder, SlotDerived, SlotTree, WeakCallback.
inline void release_py_object_guarded(nb::object& obj) {
    if (!obj.ptr()) return;
    if (holds_gil()) { obj.reset(); return; }
    if (!Py_IsInitialized()) { obj.release(); return; }
    nb::gil_scoped_acquire g;
    obj.reset();
}

// Owns exactly one nb::object for a closure that may sit in the mutation queue and
// be destroyed with the GIL released (model_app.hpp:190) or after interpreter
// shutdown. Move-only (copied via shared_ptr<PyHolder> where a closure needs to be
// copy-constructible for std::function). The destructor re-acquires the GIL before
// releasing the Python reference if the interpreter is still alive; otherwise it
// leaks the reference (`.release()`, same idiom as g_observed_handles above) rather
// than decref'ing into a torn-down interpreter.
struct PyHolder {
    nb::object obj;
    PyHolder() = default;
    explicit PyHolder(nb::object o) : obj(std::move(o)) {}
    PyHolder(const PyHolder&) = delete;
    PyHolder& operator=(const PyHolder&) = delete;
    PyHolder(PyHolder&&) = default;
    PyHolder& operator=(PyHolder&&) = default;
    ~PyHolder() { release_py_object_guarded(obj); }
};

// A dragged Python object. Held through a shared_ptr so that copies of the drag value (std::any,
// on the logic thread) never touch Python reference counts; the holder releases it GIL-safely.
struct PyDragValue {
    std::shared_ptr<PyHolder> obj;
};

// Waits through a run's startup (it began, but its setup has not stored the context yet), giving
// up the GIL meanwhile since startup may need it to build the view. False outside a run. Call
// without g_handle_mutex; then check g_ctx again under it (the run may end in between).
inline bool wait_for_app() {
    if (prism::app::detail_building_first_view()) return false;   // the handle comes after this build
    for (int i = 0; i < 1000; ++i) {
        {
            std::lock_guard<std::mutex> lk(g_handle_mutex);
            if (g_ctx) return true;
        }
        if (!g_run_guard.load(std::memory_order_acquire)) break;
        if (holds_gil()) {
            nb::gil_scoped_release release;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return false;
}

inline void wait_for_context(const char* who) {
    if (!wait_for_app())
        throw std::runtime_error(std::string(who) + " needs a running app (prism.run or prism.headless)");
}

// Only False keeps the window open: a callback that raises, or forgets to answer, traps nobody.
inline bool python_may_close() {
    std::shared_ptr<PyHolder> fn;
    {
        std::lock_guard<std::mutex> lk(g_close_request_mutex);
        fn = g_close_request;
    }
    if (!fn || !Py_IsInitialized()) return true;
    nb::gil_scoped_acquire gil;
    try { return !fn->obj().is(nb::bool_(false)); }
    catch (...) { report_python_callback_error(); }
    return true;
}

inline const char* theme_kind(const Theme& t) { return t.is_dark() ? "dark" : "light"; }

// The callback of prism.on_theme_change, called when the windows turn light or dark, not for a theme of the same kind.
inline auto python_theme_change() {
    return [dark = Theme{}.is_dark()](const Theme& t) mutable {
        if (std::exchange(dark, t.is_dark()) == t.is_dark() || !Py_IsInitialized()) return;
        std::shared_ptr<PyHolder> fn;
        {
            std::lock_guard<std::mutex> lk(g_theme_change_mutex);
            fn = g_theme_change;
        }
        if (!fn) return;
        nb::gil_scoped_acquire gil;
        try { fn->obj(theme_kind(t)); }
        catch (...) { report_python_callback_error(); }
    };
}

inline void call_file_drop(const prism::input::FileDrop& drop) {
    std::shared_ptr<PyHolder> fn;
    {
        std::lock_guard<std::mutex> lk(g_file_drop_mutex);
        fn = g_file_drop;
    }
    if (!fn || !Py_IsInitialized()) return;
    nb::gil_scoped_acquire gil;
    try { fn->obj(drop.paths, drop.position.x.raw(), drop.position.y.raw()); }
    catch (...) { report_python_callback_error(); }
}

// Atomic `field.add(n)` for int/float fields: get()+set() must both happen on the
// logic thread (the only thread allowed to touch Field<T> directly) so concurrent
// add() calls from many threads never race on a read-modify-write — each becomes
// one closure that runs to completion before the next drains. `self` is the Python
// handle (BoundField<T>/FieldHandle<T>) so the field's validator, if any, can be
// applied to the *summed* value — the caller's thread never sees that value, so
// unlike set()/`.value =` it cannot validate before dispatch; a rejection here is
// reported via prism.on_error() instead of raising back to the calling thread.
// simplify: does not participate in prism.transaction() buffering (unlike
// field_set_dispatch) — add() always dispatches its own closure immediately.
//
// The posted closure must never capture `self`/an nb::object directly (queued
// closures are destroyed by run() with the GIL released — model_app.hpp:190). The
// common case (no validator installed) posts a closure holding only `keep`, the raw
// field pointer, and `n` — no Python objects at all. Only when a validator is
// present does the closure capture one, via a PyHolder behind a shared_ptr (so the
// closure itself stays trivially copyable without touching the GIL).
template <typename T>
void field_add_dispatch(nb::object self, std::shared_ptr<void> keep, Field<T>* field, T n) {
    nb::dict d = self.attr("__dict__");
    bool has_validator = d.contains("_prism_validator");
    std::function<void()> do_add;
    if (has_validator) {
        auto held_self = std::make_shared<PyHolder>(self);
        do_add = [held_self, field, n]() {
            T new_value = field->get() + n;
            try {
                new_value = apply_validator<T>(held_self->obj, new_value);
            } catch (...) {
                report_python_callback_error();
                return;
            }
            field->set(std::move(new_value));
        };
    } else {
        do_add = [field, n]() { field->set(field->get() + n); };
    }
    if (prism::app::detail_is_logic_thread()) {
        // No Py_IsInitialized()/gil_scoped_acquire dance needed here (unlike
        // field_set_dispatch/list_op_dispatch): this function takes `self` as
        // nb::object, so the GIL is already held for the `self.attr(...)`
        // access above — every caller reaches this point via a nanobind-bound
        // method, never from a GIL-released C++-only path.
        do_add();
        return;
    }
    auto res = try_post_via_handle_impl([keep, do_add]() mutable { do_add(); }, false);
    if (res == PostResult::Posted) return;
    if (res == PostResult::Closed) return; // post-close: no-op per spec (no direct fallback)
    {   // NoApp: pre-run, serialized with the other direct fallbacks
        DirectDispatch alone;
        do_add();
    }
}

// Standalone-handle state (Field<T>/List<T> here, Shared<T>/Channel<T> below) is
// heap-allocated and tracked by a live count, exposed to Python as
// _standalone_state_alive_count() — a regression probe for the self-owning-hub leak
// fixed below: state must reach zero once every handle referencing it is gone and
// disconnected, not just have its Python wrapper object collected.
inline std::atomic<int64_t> g_standalone_state_alive{0};

template <typename U, typename... Args>
std::shared_ptr<U> make_tracked_state(Args&&... args) {
    g_standalone_state_alive.fetch_add(1, std::memory_order_relaxed);
    return std::shared_ptr<U>(new U(std::forward<Args>(args)...), [](U* p) {
        delete p;
        g_standalone_state_alive.fetch_sub(1, std::memory_order_relaxed);
    });
}

// Wraps a Python observer callback for storage inside a C++ SenderHub::receivers_ entry
// without giving receivers_ its own strong reference to it. The callback's only strong
// reference is meant to live in the observing handle's __dict__["_prism_callbacks"]
// (appended by keep_connection() below) — a second, independent strong nb::callable copy
// held here would be a reference the cyclic GC can't see (plain C++ storage has no
// tp_traverse), which is exactly what used to pin a self-capturing observer's
// Model -> handle -> callback -> Model cycle forever, uncollectable, even once nothing
// else referenced the Model (Python's GC can only reclaim a cycle if every strong
// reference into it is visible via tp_traverse). A weakref doesn't contribute to the
// callback's refcount, so once the handle (and its callbacks list) becomes unreachable
// and is collected, this weakref starts resolving to None and operator() below silently
// no-ops — same observable behavior as an already-disconnected observer. Falls back to
// holding `cb` directly (old behavior) for the rare callable that can't be
// weak-referenced (some C-implemented callables) — such an observer keeps working, just
// without this fix's GC-visibility for that one case. On CPython 3.15 this fallback is
// never actually exercised: builtins, bound methods and partials are all weak-referenceable
// there, so nb::weakref(cb) always succeeds — the strong_ path exists for whatever
// C-implemented callable a future/other interpreter build declines to weak-reference; this
// is version-dependent, not a guarantee.
class WeakCallback {
public:
    explicit WeakCallback(nb::callable cb) {
        try {
            weak_.emplace(cb);
        } catch (nb::python_error&) {
            strong_ = std::move(cb);
        }
    }

    // Copying (e.g. SenderHub::emit()'s receiver snapshot) plain member-copies
    // weak_/strong_, which increfs the underlying PyObject* via nb::object's copy
    // constructor — always safe here because every copy site runs on the logic
    // thread with the GIL already held (construction from a nanobind-bound method,
    // or emit()'s snapshot inside a receiver callback). Declared explicitly
    // (instead of left implicit) only to avoid -Wdeprecated-copy-dtor now that
    // ~WeakCallback is user-declared; move likewise.
    WeakCallback(const WeakCallback&) = default;
    WeakCallback& operator=(const WeakCallback&) = default;
    WeakCallback(WeakCallback&&) = default;
    WeakCallback& operator=(WeakCallback&&) = default;

    template <typename... Args>
    void operator()(Args&&... args) const {
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire acq;
        nb::object target = strong_ ? nb::object(strong_) : (*weak_)();
        if (!target || target.is_none()) return;
        try { target(std::forward<Args>(args)...); } catch (...) { report_python_callback_error(); }
    }

    // A WeakCallback lives inside a SenderHub receiver entry, and a SenderHub (and
    // therefore this object) can be destroyed when the owning SlotBase's last
    // shared_ptr drops from a queued closure's `keep` — destroyed by run() with the
    // GIL released (model_app.hpp:190), same hazard PyHolder/SlotDerived/SlotTree
    // above guard against. Release weak_/strong_ the same guarded way instead of
    // decref'ing unconditionally.
    ~WeakCallback() {
        if (weak_) release_py_object_guarded(*weak_);
        release_py_object_guarded(strong_);
    }

private:
    std::optional<nb::weakref> weak_;
    nb::callable strong_;
};

// A callback that answers with a Python object (WeakCallback cannot return a value): the weak
// reference keeps a callback the app holds from keeping its owner alive, and the strong_ fallback
// is the same concession WeakCallback makes for a callable that cannot be weak-referenced.
class WeakValue {
public:
    explicit WeakValue(nb::callable cb) {
        try {
            weak_.emplace(cb);
        } catch (nb::python_error&) {
            strong_ = std::move(cb);
        }
    }

    WeakValue(const WeakValue&) = default;
    WeakValue& operator=(const WeakValue&) = default;
    WeakValue(WeakValue&&) = default;
    WeakValue& operator=(WeakValue&&) = default;

    // None when the caller is gone. Runs the callback on the calling thread; the caller holds
    // the GIL (item conversion needs it) and catches its exception.
    template <typename... Args>
    nb::object operator()(Args&&... args) const {
        if (!Py_IsInitialized()) return nb::none();
        nb::gil_scoped_acquire acq;
        nb::object target = strong_ ? nb::object(strong_) : (*weak_)();
        if (!target || target.is_none()) return nb::none();
        return target(std::forward<Args>(args)...);
    }

    ~WeakValue() {
        if (weak_) release_py_object_guarded(*weak_);
        release_py_object_guarded(strong_);
    }

private:
    std::optional<nb::weakref> weak_;
    nb::callable strong_;
};

// Shared one-sentence docstring for every observe*() .def below (see keep_connection()'s
// rationale comment further down for the full ownership story).
inline constexpr const char* kObserveDoc =
    "Any thread. The subscription lives as long as this handle (or its Model) does -- "
    "keep a reference to the handle to keep the observer firing; disconnect() on the "
    "returned Connection ends it early.";

// Standalone field (owns storage) — for quick tests / non-model usage. State lives behind
// a shared_ptr (like SharedHandle/ChannelHandle below) so observe()'s Connection can
// keep_alive(field) instead of relying on nanobind's nb::keep_alive<0,1> on the handle
// itself — see the SharedHandle rationale comment below for why that matters.
template <typename T>
struct FieldHandle {
    std::shared_ptr<Field<T>> field;
    FieldHandle(T init) : field(make_tracked_state<Field<T>>(std::move(init))) {}
    FieldHandle(const FieldHandle&) = delete;
    FieldHandle& operator=(const FieldHandle&) = delete;
    FieldHandle(FieldHandle&&) = delete;
    FieldHandle& operator=(FieldHandle&&) = delete;
    T get() const {
        Field<T>* p = field.get();
        return dispatch_sync_read<T>([p](){ return p->get(); });
    }
    void set(T v) { field_set_dispatch(field, field.get(), std::move(v)); }
    Connection observe(nb::callable cb) {
        auto conn = field->on_change().connect(WeakCallback(cb));
        conn.keep_alive(field);
        return conn;
    }
};

// Standalone Shared<T>/Channel<T> handles (built via nb::init<>, not owned by a PyModel) are not
// in any PyModel::slots vector, so PyModel::drain() never reaches them. Register their drain
// functions here so PyModel::drain() can sweep them too — see drain_standalone() below.
//
// The registry holds weak_ptrs, not raw pointers: a Python observer callback invoked mid-sweep
// (GIL held) can drop the last reference to ANOTHER standalone handle, running its destructor
// and freeing its drain_fn while the snapshot below still references it. lock()ing each weak_ptr
// takes a shared_ptr copy that keeps the function alive for the duration of that one call, even
// if the handle dies inside it; an already-expired entry is simply skipped, never dereferenced.
struct StandaloneDrainers {
    std::mutex m;
    std::vector<std::weak_ptr<std::function<void()>>> fns;
    static StandaloneDrainers& instance() {
        static StandaloneDrainers inst;
        return inst;
    }
};

inline void register_standalone_drainer(std::shared_ptr<std::function<void()>> fn) {
    auto& reg = StandaloneDrainers::instance();
    std::lock_guard<std::mutex> lk(reg.m);
    reg.fns.push_back(std::move(fn));
}

// Called from a handle's destructor after it has reset its own drain_fn shared_ptr (so its
// entry is now expired); sweeps out every expired entry, not just this one, so the registry
// doesn't accumulate dead weak_ptrs across many short-lived standalone handles.
inline void prune_expired_standalone_drainers() {
    auto& reg = StandaloneDrainers::instance();
    std::lock_guard<std::mutex> lk(reg.m);
    reg.fns.erase(std::remove_if(reg.fns.begin(), reg.fns.end(),
                                  [](const auto& w) { return w.expired(); }),
                  reg.fns.end());
}

inline void drain_standalone() {
    std::vector<std::weak_ptr<std::function<void()>>> snapshot;
    {
        auto& reg = StandaloneDrainers::instance();
        std::lock_guard<std::mutex> lk(reg.m);
        snapshot = reg.fns;
    }
    for (auto& weak : snapshot) {
        if (auto fn = weak.lock()) (*fn)();
    }
}

// Type-erased slot for PyModel view — defined before Bound* so they can hold shared_ptr to it.
//
// traverse()/clear() let PyModel's tp_traverse/tp_clear (see NB_MODULE below) participate
// in Python's cyclic GC: a slot that holds an nb::object reaching back into its owning
// Model (SlotDerived's py_fn/dep_keepalive_, SlotTree's py_src_holder) is otherwise a
// GC-invisible edge in the Model -> slots -> callback -> Model cycle. Plain Slot/SlotShared/
// SlotChannel/SlotList/SlotPlot hold no nb::object, so the no-op default is correct for them.
struct SlotBase {
    virtual ~SlotBase() = default;
    virtual void build(ViewBuilder& vb) = 0;
    virtual void drain() {}
    virtual void traverse(visitproc /*visit*/, void* /*arg*/) {}
    virtual void clear() {}
};
template <typename T>
struct Slot : SlotBase {
    Field<T> field;
    explicit Slot(T v) : field(std::move(v)) {}
    void build(ViewBuilder& vb) override { vb.widget(field); }
};
template <typename T>
struct SlotShared : SlotBase {
    Shared<T> shared;
    explicit SlotShared(T v) : shared(std::move(v)) {}
    void build(ViewBuilder& vb) override { vb.widget(shared); }
    void drain() override { shared.drain_notifications(); }
};
template <typename T>
struct SlotChannel : SlotBase {
    Channel<T> channel;
    SlotChannel() = default;
    void build(ViewBuilder& vb) override { (void)vb; /* invisible — drain via PyModel::drain */ }
    void drain() override { channel.drain_notifications(); }
};
template <typename T>
struct SlotList : SlotBase {
    List<T> list;
    Field<std::optional<std::size_t>> selected{std::nullopt};   // vb.list(h, selectable=True)
    SenderHub<const std::size_t&> clicked;
    explicit SlotList(std::vector<T> init = {}) { for (auto v : init) list.push_back(v); }
    void build(ViewBuilder& vb) override { vb.list(list); }
};
// Slider<T,O>/Checkbox (include/prism/ui/delegate.hpp) are plain structs
// (value/min/max/step, checked/label) each held whole inside one Field —
// unlike Slot<T>'s scalar Field<T>, there is no separate Field<double>/
// Field<bool> to point a BoundField at, so these get their own slot types.
//
// Orientation O is Slider<T,O>'s only template parameter and it does not
// affect the struct's data layout (value/min/max/step) at all — it only
// selects which Widget<Slider<T,O>> specialization renders it (delegate.hpp
// already defines that specialization generically over O, so instantiating
// it for Vertical here needs no new widget code). SlotSliderT<O> is
// templated purely so both orientations get their own Field<Slider<double,O>>
// storage; SlotSlider stays the Horizontal alias other code already refers
// to by that name.
template <Orientation O>
struct SlotSliderT : SlotBase {
    Field<Slider<double, O>> field;
    explicit SlotSliderT(Slider<double, O> v) : field(std::move(v)) {}
    void build(ViewBuilder& vb) override { vb.widget(field); }
};
using SlotSlider = SlotSliderT<Orientation::Horizontal>;
using SlotSliderV = SlotSliderT<Orientation::Vertical>;
struct SlotCheckbox : SlotBase {
    Field<Checkbox> field;
    explicit SlotCheckbox(Checkbox v) : field(std::move(v)) {}
    void build(ViewBuilder& vb) override { vb.widget(field); }
};
// Any widget struct held in one Field (radio group, spin box, progress bar).
template <typename S>
struct SlotWidget : SlotBase {
    Field<S> field;
    explicit SlotWidget(S v) : field(std::move(v)) {}
    void build(ViewBuilder& vb) override { vb.widget(field); }
};

// Forward declarations for dispatch helpers used by Plot/Tree handles
inline void list_op_dispatch(std::shared_ptr<void> keep, std::function<void()> fn);
template <typename T> T dispatch_sync_read(std::function<T()> reader);
template <typename T> void field_set_dispatch(std::shared_ptr<void> keep, Field<T>* field, T v);
