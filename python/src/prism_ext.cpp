// The module: running an app, its windows, syntax files, terminals; the other parts are in bind_*.cpp.
#include "bindings.hpp"
#include <prism/app/run.hpp>
#include <prism/app/window_geometry.hpp>
#include <prism/ui/icons.hpp>
#include <nanobind/stl/tuple.h>

// A path as Python names it, as os.fsdecode would: any file name, even one that is not valid
// UTF-8 (its bytes come back through os.fsencode).
static nb::object py_path(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto& wide = path.native();
    return nb::steal(PyUnicode_FromWideChar(wide.c_str(), static_cast<Py_ssize_t>(wide.size())));
#else
    const auto& bytes = path.native();
    return nb::steal(PyUnicode_DecodeFSDefaultAndSize(bytes.c_str(), static_cast<Py_ssize_t>(bytes.size())));
#endif
}

// prism.watch's handle: the watcher, stopped (and its thread joined) without the GIL, since its
// callbacks take the GIL to run.
struct PyWatcher {
    std::optional<prism::io::FileWatcher> watcher;
    std::shared_ptr<PyHolder> on_change, skip;   // what the watcher calls, for the cyclic collector to see
    PyWatcher(prism::io::FileWatcher w, std::shared_ptr<PyHolder> change, std::shared_ptr<PyHolder> skipped)
        : watcher(std::move(w)), on_change(std::move(change)), skip(std::move(skipped)) {}
    PyWatcher(PyWatcher&&) = default;
    PyWatcher& operator=(PyWatcher&&) = default;
    ~PyWatcher() { stop(); }
    void stop() {
        if (!watcher) return;
        auto stopping = std::move(watcher);
        watcher.reset();
        if (holds_gil()) {
            nb::gil_scoped_release rel;
            stopping.reset();
        } else {
            stopping.reset();
        }
    }
    std::size_t watched_folders() const { return watcher ? watcher->watched_folders() : 0; }

    static int traverse(PyObject* self, visitproc visit, void* arg) {
        Py_VISIT(Py_TYPE(self));
        if (!nb::inst_ready(self)) return 0;
        const auto& w = *nb::inst_ptr<PyWatcher>(self);
        if (w.on_change) Py_VISIT(w.on_change->obj.ptr());
        if (w.skip) Py_VISIT(w.skip->obj.ptr());
        return 0;
    }
    static int clear(PyObject* self) {
        if (!nb::inst_ready(self)) return 0;
        auto& w = *nb::inst_ptr<PyWatcher>(self);
        w.stop();
        if (w.on_change) w.on_change->obj.reset();
        if (w.skip) w.skip->obj.reset();
        return 0;
    }
};

static PyType_Slot py_watcher_type_slots[] = {
    {Py_tp_traverse, (void*)PyWatcher::traverse},
    {Py_tp_clear, (void*)PyWatcher::clear},
    {0, nullptr},
};

// Width, height, x, y, whether x and y are known, maximized: a window as prism.run() keeps it in a file.
using WindowKept = std::tuple<int, int, int, int, bool, bool>;

static WindowGeometry geometry_of(const WindowKept& kept) {
    WindowGeometry g;
    std::tie(g.width.value, g.height.value, g.x.value, g.y.value, g.positioned.value, g.maximized.value) = kept;
    return g;
}

static WindowKept kept_of(const WindowGeometry& g) {
    return {g.width.get(), g.height.get(), g.x.get(), g.y.get(), g.positioned.get(), g.maximized.get()};
}

struct DelayHeadlessBackend final : BackendBase {
    HeadlessWindow window_{0, {}};
    std::deque<HeadlessWindow> more_;   // prism.open_window's (a deque: they never move)
    WindowId next_id_ = 2;
    int delay_ms_ = 100;
    HeadlessClipboard clipboard_;       // the tests read and fill it (_clipboard_text)
    explicit DelayHeadlessBackend(int d) : delay_ms_(d) {}
    Window& create_window(WindowConfig cfg) override { window_ = HeadlessWindow{1, cfg}; return window_; }
    Window* request_window(WindowConfig cfg) override { return &more_.emplace_back(next_id_++, cfg); }
    void run(std::function<void(const WindowEvent&)> cb) override {
        clipboard_.attach(cb);
        {
            std::unique_lock<std::mutex> lk(g_headless_cv_mutex);
            g_headless_cv.wait_for(lk, std::chrono::milliseconds(delay_ms_),
                                    [] { return g_headless_quit_requested.load(std::memory_order_acquire); });
        }
        final_drain_before_close();   // returning ends the app, without asking on_close_request
        clipboard_.attach({});
    }
    void submit(WindowId, std::shared_ptr<const SceneSnapshot>) override {}
    void wake() override {}
    void quit() override {
        {
            std::lock_guard<std::mutex> lk(g_headless_cv_mutex);
            g_headless_quit_requested.store(true, std::memory_order_release);
        }
        g_headless_cv.notify_all();
    }
    const prism::ui::Clipboard* clipboard() const override { return &clipboard_; }
};

// Test-only: runs `fn` on the headless clipboard of the running app, under the handle lock so the
// app cannot end meanwhile. Throws when no app runs or it does not use the headless backend.
template <typename Fn>
auto with_headless_clipboard(Fn&& fn) {
    if (!wait_for_app()) throw std::runtime_error("no app is running");
    std::lock_guard<std::mutex> lk(g_handle_mutex);
    if (!g_ctx) throw std::runtime_error("no app is running");
    auto* cb = dynamic_cast<const HeadlessClipboard*>(g_ctx->backend().clipboard());
    if (!cb) throw std::runtime_error("the running app does not use the headless backend");
    return fn(*cb);
}

void bind_runtime(nb::module_& m) {
    prism::core::set_unhandled_error_handler(python_error_hub);
    m.def("_set_error_handler", [](nb::object handler) {
        PyObject* new_raw = nullptr;
        if (!handler.is_none()) {
            handler.inc_ref();
            new_raw = handler.ptr();
        }
        PyObject* old_raw;
        {
            std::lock_guard<std::mutex> lk(g_error_handler_mutex);
            old_raw = g_error_handler;
            g_error_handler = new_raw;
        }
        if (old_raw) nb::handle(old_raw).dec_ref();
    }, nb::arg("handler").none());
    m.def("is_logic_thread", [](){ return detail_is_logic_thread(); });
    m.attr("_observed_handles") = observed_handles();
    m.def("_standalone_state_alive_count", [](){ return g_standalone_state_alive.load(std::memory_order_relaxed); });
    m.def("_standalone_shared_use_count", &standalone_state_use_count, nb::arg("handle"));

    nb::class_<Connection>(m, "Connection", nb::dynamic_attr(), nb::is_weak_referenceable())
        .def("disconnect", &Connection::disconnect)
        .def("__enter__", [](Connection& self){ return &self; })
        .def("__exit__", [](Connection& self, nb::object, nb::object, nb::object){ self.disconnect(); return false; });

    bind_scalar<int>(m, "Int");
    bind_scalar<double>(m, "Float");
    bind_scalar<std::string>(m, "Str");
    bind_scalar<bool>(m, "Bool");
}

void bind_app(nb::module_& m) {
    m.def("_icon_for_file", [](const std::string& name) { return std::string{prism::ui::icons::for_file(name)}; }, nb::arg("name"),
          "The icon of a file called name, or a plain page's.");
    m.def("_txn_begin", [](){
        txn_buffer().marks.push_back(txn_buffer().queue.size());
        ++txn_depth;
    });
    m.def("_txn_commit", [](){
        if (txn_depth == 0) return;
        if (--txn_depth == 0) {
            txn_buffer().marks.clear();
            txn_flush_batch();
        } else {
            txn_buffer().marks.pop_back();
        }
    });
    m.def("_txn_abort", [](){
        if (txn_depth == 0) return;
        size_t mark = txn_buffer().marks.empty() ? 0 : txn_buffer().marks.back();
        txn_buffer().queue.resize(mark);
        txn_buffer().marks.pop_back();
        if (--txn_depth == 0) {
            txn_buffer().marks.clear();
            txn_buffer().queue.clear();
            txn_buffer().queue.shrink_to_fit();
        }
    });

    m.def("_is_running", [](){ return g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire); });
    m.def("_request_quit", [](){
        // Must set the flag under the same mutex wait_for() locks — otherwise a
        // notify landing between the waiter's predicate check and its actual
        // wait (inside wait_for's own lock) is a lost wakeup: the flag flip and
        // the notify are invisible to a waiter that hasn't started waiting yet
        // and has no lock held to serialize against.
        {
            std::lock_guard<std::mutex> lk(g_headless_cv_mutex);
            g_headless_quit_requested.store(true, std::memory_order_release);
        }
        g_headless_cv.notify_all();
    });
    m.def("quit", []() {
        {
            std::lock_guard<std::mutex> lk(g_headless_cv_mutex);
            g_headless_quit_requested.store(true, std::memory_order_release);
        }
        g_headless_cv.notify_all();
        (void)try_post_any_thread([] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (ctx) ctx->close_main_window();
        });
    }, "Any thread. Ends the running app, without asking on_close_request: run() returns. "
       "Without a running app, does nothing.");
    m.def("post", [](nb::callable call) {
        auto run = [holder = std::make_shared<PyHolder>(std::move(call))] {
            if (!Py_IsInitialized()) return;
            nb::gil_scoped_acquire gil;
            try { holder->obj(); }
            catch (...) { report_python_callback_error(); }
        };
        if (txn_active()) {   // after what the transaction sets, which waits here for its end
            txn_buffer().queue.emplace_back([run] { (void)try_post_any_thread(run); });
            return true;
        }
        return try_post_any_thread(run) == PostResult::Posted;
    }, nb::arg("call"),
       "Any thread. Runs call() on the logic thread, after the values this thread has set; from the logic "
       "thread, once what runs now is over. False, and nothing runs, when no app does.");
    m.def("shortcut_text", [](const std::string& keys, std::optional<bool> mac) {
        if (keys.empty()) return std::string{};
        const auto s = prism::ui::parse_shortcut(keys);
        if (!s) throw nb::value_error(("shortcut_text: unknown keys '" + keys + "'").c_str());
        return prism::ui::shortcut_text(*s, mac.value_or(prism::ui::mac_keys));
    }, nb::arg("keys"), nb::arg("mac") = nb::none(),
       "Keys as a menu shows them on this system: \"Ctrl+Shift+S\", \"Cmd+Shift+S\" on a Mac. mac: True or False "
       "for one or the other wherever it runs. \"\" stays \"\"; keys PRISM does not know raise ValueError.");
    m.def("raise_window", []() {
        (void)try_post_any_thread([] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (ctx) ctx->raise_main_window();
        });
    }, "Any thread. Brings the running app's main window to the front, un-minimised; some systems "
       "(Wayland) only let it ask for attention. Without a running app, does nothing.");
    // Test helper: the tooltips of the widgets the model's view builds, in layout order.
    m.def("_tooltips", [](PyModel& model) {
        // A second tree over a model an app is driving would race the logic thread.
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_tooltips: not while an app is running");
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(400, 300, 1);
        std::vector<std::string> out;
        for (auto& [id, r] : snap->geometry)
            if (auto t = tree.tooltip_of(id); !t.empty()) out.emplace_back(t);
        for (auto& [id, r] : snap->overlay_geometry)   // an open popup's widgets
            if (auto t = tree.tooltip_of(id); !t.empty()) out.emplace_back(t);
        return out;
    }, nb::arg("model"));
    // Test helper: whether each widget of the model's view is enabled, in layout order.
    m.def("_enabled", [](PyModel& model) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_enabled: not while an app is running");
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(400, 300, 1);
        std::vector<bool> out;
        for (WidgetId id : tree.leaf_ids()) out.push_back(tree.enabled(id));
        return out;
    }, nb::arg("model"));
    // Test helper: whether each widget of the model's view is laid out (not hidden), in order.
    m.def("_laid_out", [](PyModel& model) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_laid_out: not while an app is running");
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(400, 300, 1);
        std::vector<bool> out;
        for (WidgetId id : tree.leaf_ids()) out.push_back(prism::input::find_widget_rect(*snap, id).has_value());
        return out;
    }, nb::arg("model"));
    // Test helper: runs the model's view for a second of fake time, so a tidy glide ends.
    m.def("_settle", [](PyModel& model) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_settle: not while an app is running");
        WidgetTree tree{model};
        auto now = std::chrono::steady_clock::now();
        tree.set_clock([&now] { return now; });
        std::uint64_t version = 1;
        // Only the animations' progress matters here, not the snapshots.
        (void)tree.build_snapshot(800, 600, version);
        for (int ms : {1, 100, 300, 600}) {
            now += std::chrono::milliseconds(ms);
            (void)tree.build_snapshot(800, 600, ++version);
        }
    }, nb::arg("model"));
    // Test helper: every text the model's view draws (after two frames, so built-on-demand parts
    // such as a dock are there).
    m.def("_table_set_cell", [](nb::object src, size_t r, size_t c, std::string text) {
        PyTableData d{std::make_shared<nb::object>(src), {}, {}};
        nb::gil_scoped_release rel;   // as the logic thread calls it
        return d.set_cell(r, c, text);
    });
    // Test helpers: a Python tree source's rename (None: it has none) and a click on a node's box
    // (the node's state afterwards), through the same TreeController the widget uses.
    m.def("_tree_rename", [](nb::object src, int64_t id, std::string text) -> std::optional<bool> {
        auto s = PythonTreeSource::make(std::make_shared<nb::object>(src));
        if (!s.rename) return std::nullopt;
        nb::gil_scoped_release rel;
        return s.rename(static_cast<prism::ui::TreeNodeId>(id), text);
    });
    m.def("_tree_toggle_check", [](nb::object src, int64_t id) -> std::optional<bool> {
        auto s = PythonTreeSource::make(std::make_shared<nb::object>(src));
        nb::gil_scoped_release rel;
        prism::ui::TreeController c{s};
        c.toggle_check(static_cast<prism::ui::TreeNodeId>(id));
        return s.checked ? s.checked(static_cast<prism::ui::TreeNodeId>(id)) : std::nullopt;
    });
    m.def("_table_cell_check", [](nb::object src, size_t r, size_t c) {
        PyTableData d{std::make_shared<nb::object>(src), {}, {}};
        nb::gil_scoped_release rel;
        return prism::ui::wrap_column_storage(d).cell_check(r, c);
    });
    m.def("_table_cell_choices", [](nb::object src, size_t r, size_t c) {
        PyTableData d{std::make_shared<nb::object>(src), {}, {}};
        nb::gil_scoped_release rel;
        return prism::ui::wrap_column_storage(d).cell_choices(r, c);
    });
    m.def("_table_editable", [](nb::object src, size_t c) {
        PyTableData d{std::make_shared<nb::object>(src), {}, {}};
        nb::gil_scoped_release rel;
        return d.editable(c);
    });
    m.def("fuzzy_rank", &fuzzy_rank, nb::arg("candidates"), nb::arg("query"), nb::arg("limit") = nb::none(),
          nb::arg("key") = nb::none(),
          "Candidates whose letters spell *query* in order (ASCII case ignored), best first, as "
          "[(candidate, positions)]; positions are indices into the candidate's text. A letter at "
          "the text's start scores most, then one at a word's start (get_widget, getWidget), then "
          "letters in a run; ties go to the shorter text, then the given order. An empty query "
          "keeps every candidate in order with no positions. key(candidate) gives the text, as "
          "for sorted(); limit keeps the best few. Matching runs without the GIL.");
    m.def("_texts", [](PyModel& model) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_texts: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(600, 400, 1);
        snap = tree.build_snapshot(600, 400, 2);
        std::vector<std::string> out;
        auto collect = [&](const prism::render::DrawList& dl) {
            for (auto& c : dl.commands)
                if (auto* t = std::get_if<prism::render::TextCmd>(&c)) out.push_back(t->text);
        };
        for (auto& dl : snap->draw_lists) collect(*dl);
        collect(snap->overlay);   // popups and dialogs
        return out;
    }, nb::arg("model"));
    // Test helper: the colour each text of the model's view is drawn in, as (r, g, b, a).
    m.def("_text_colors", [](PyModel& model) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_text_colors: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(600, 400, 1);
        snap = tree.build_snapshot(600, 400, 2);
        std::vector<std::pair<std::string, std::tuple<int, int, int, int>>> out;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<prism::render::TextCmd>(&c))
                    out.emplace_back(t->text, std::tuple{int(t->color.r), int(t->color.g), int(t->color.b), int(t->color.a)});
        return out;
    }, nb::arg("model"));
    // Test helper: drags from the widget showing `from` to the one showing `to` (its centre, or
    // its lower half), as a user would.
    m.def("_drag_text", [](PyModel& model, std::string from, std::string to, bool to_lower_half) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_drag_text: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(400, 300, 1);
        auto rect_of = [&](const std::string& text) -> Rect {
            for (std::size_t i = 0; i < snap->draw_lists.size(); ++i)
                for (auto& c : snap->draw_lists[i]->commands)
                    if (auto* t = std::get_if<prism::render::TextCmd>(&c); t && t->text == text) return snap->geometry[i].second;
            throw nb::value_error(("no widget shows " + text).c_str());
        };
        Rect a = rect_of(from), b = rect_of(to);
        Point p{a.origin.x + DX{5}, a.origin.y + DY{a.extent.h.raw() / 2}};
        Point q{b.origin.x + DX{5}, b.origin.y + DY{b.extent.h.raw() * (to_lower_half ? 0.75f : 0.5f)}};
        using prism::app::widget_detail::route_event;
        route_event(tree, snap.get(), MouseButton{p, 1, true});
        route_event(tree, snap.get(), MouseMove{Point{p.x, p.y + DY{6}}});
        route_event(tree, snap.get(), MouseMove{q});
        route_event(tree, snap.get(), MouseButton{q, 1, false});
    }, nb::arg("model"), nb::arg("from_text"), nb::arg("to_text"), nb::arg("to_lower_half") = false);
    // Test helper: presses `keys` ("Ctrl+S", ...) in a tree over the model's view, as a user would.
    m.def("_press_keys", [](PyModel& model, std::vector<std::string> keys) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_press_keys: not while an app is running");
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(400, 300, 1);
        for (auto& k : keys) {
            auto s = prism::ui::parse_shortcut(k);
            if (!s) throw nb::value_error(("unknown key: " + k).c_str());
            for (const auto& press : presses_of(*s)) prism::app::widget_detail::route_event(tree, snap.get(), press);
        }
    }, nb::arg("model"), nb::arg("keys"));
    // Test helper: clicks a widget showing `text` at its text (press then release), as a user
    // would; right=True is a context-menu press, clicks=2 a double click.
    m.def("_click", [](PyModel& model, std::string text, int clicks, bool right) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_click: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(400, 300, 1);
        Point at{};
        bool found = false;
        for (std::size_t i = 0; i < snap->draw_lists.size() && !found; ++i)
            for (auto& c : snap->draw_lists[i]->commands)
                if (auto* t = std::get_if<prism::render::TextCmd>(&c); t && t->text == text) {
                    at = Point{t->origin.x + DX{5}, t->origin.y + DY{4}};
                    found = true;
                    break;
                }
        for (std::size_t i = 0; i < snap->overlay.commands.size() && !found; ++i)   // in an open popup
            if (auto* t = std::get_if<prism::render::TextCmd>(&snap->overlay.commands[i]); t && t->text == text) {
                at = Point{t->origin.x + DX{5}, t->origin.y + DY{4}};
                found = true;
            }
        if (!found) throw nb::value_error(("no widget shows " + text).c_str());
        const auto button = right ? prism::input::buttons::right : prism::input::buttons::left;
        const auto count = static_cast<std::uint8_t>(clicks);
        using prism::app::widget_detail::route_event;
        route_event(tree, snap.get(), MouseButton{at, button, true, 0, count});
        route_event(tree, snap.get(), MouseButton{at, button, false, 0, count});
    }, nb::arg("model"), nb::arg("text"), nb::arg("clicks") = 1, nb::arg("right") = false);
    // Test helper: a click on the middle of the index-th wire the first frame draws.
    m.def("_click_wire", [](PyModel& model, std::size_t index) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_click_wire: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(400, 300, 1);
        std::vector<const prism::render::Polyline*> wires;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* w = std::get_if<prism::render::Polyline>(&c)) wires.push_back(w);
        if (index >= wires.size()) throw nb::index_error("_click_wire: no such wire");
        const auto& pts = wires[index]->points;
        const auto at = pts[pts.size() / 2];
        using prism::app::widget_detail::route_event;
        route_event(tree, snap.get(), MouseButton{at, prism::input::buttons::left, true, 0, 1});
        route_event(tree, snap.get(), MouseButton{at, prism::input::buttons::left, false, 0, 1});
    }, nb::arg("model"), nb::arg("index"));
    // Test helper: a click at (x, y) of the first frame.
    m.def("_click_at", [](PyModel& model, float x, float y) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_click_at: not while an app is running");
        WidgetTree tree{model};
        auto snap = tree.build_snapshot(400, 300, 1);
        const Point at{X{x}, Y{y}};
        using prism::app::widget_detail::route_event;
        route_event(tree, snap.get(), MouseButton{at, prism::input::buttons::left, true, 0, 1});
        route_event(tree, snap.get(), MouseButton{at, prism::input::buttons::left, false, 0, 1});
    }, nb::arg("model"), nb::arg("x"), nb::arg("y"));
    // Test helper: moves the pointer to (x, y), returns every text then drawn, and leaves the window.
    m.def("_hover_at", [](PyModel& model, float x, float y) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_hover_at: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(400, 300, 1);
        using prism::app::widget_detail::route_event;
        route_event(tree, snap.get(), MouseMove{Point{X{x}, Y{y}}});
        snap = tree.build_snapshot(400, 300, 2);
        std::vector<std::string> texts;
        for (auto& dl : snap->draw_lists)
            for (auto& c : dl->commands)
                if (auto* t = std::get_if<prism::render::TextCmd>(&c)) texts.push_back(t->text);
        route_event(tree, snap.get(), prism::input::MouseLeave{});
        return texts;
    }, nb::arg("model"), nb::arg("x"), nb::arg("y"));
    // Test helper: rests the pointer on the widget showing `text` and reports whether the tooltip
    // `tip` is drawn (the hover delay passed and the pointer left the card).
    m.def("_hover_tooltip", [](PyModel& model, std::string text, std::string tip) {
        if (g_has_handle.load(std::memory_order_acquire) || g_run_guard.load(std::memory_order_acquire))
            throw std::runtime_error("_hover_tooltip: not while an app is running");
        WidgetTree tree{model};
        tree.draw_out_of_sight(true);
        auto snap = tree.build_snapshot(400, 300, 1);
        Point at{};
        bool found = false;
        for (std::size_t i = 0; i < snap->draw_lists.size() && !found; ++i)
            for (auto& c : snap->draw_lists[i]->commands)
                if (auto* t = std::get_if<prism::render::TextCmd>(&c); t && t->text == text) {
                    at = Point{t->origin.x + DX{5}, t->origin.y + DY{4}};
                    found = true;
                    break;
                }
        if (!found) throw nb::value_error(("no widget shows " + text).c_str());
        using prism::app::widget_detail::route_event;
        route_event(tree, snap.get(), MouseMove{at});
        if (auto due = tree.tooltip_wake()) tree.tick_tooltip(*due);
        snap = tree.build_snapshot(400, 300, 2);
        for (auto& c : snap->overlay.commands)
            if (auto* t = std::get_if<prism::render::TextCmd>(&c); t && t->text == tip) return true;
        return false;
    }, nb::arg("model"), nb::arg("text"), nb::arg("tip"));
    // Test helper for a RUNNING app: keys and text as the window would deliver them, posted to the
    // logic thread and waited for, so they land in whatever has focus.
    m.def("_inject_input", [](std::vector<std::string> keys, std::string text) {
        dispatch_sync_read<bool>([keys = std::move(keys), text = std::move(text)] {
            // The lock only to read the app: the handlers the keys run may hand work to a
            // thread whose channel send takes this lock (to wake the app) while holding the
            // GIL; held here, that thread and this one waited on each other forever. On the
            // logic thread the app outlives this call (it is cleared after the run returns).
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (!ctx || !ctx->can_inject_input())
                throw std::runtime_error("_inject_input: no app is running");
            for (auto& k : keys) {
                auto s = prism::ui::parse_shortcut(k);
                if (!s) throw std::invalid_argument("_inject_input: unknown key: " + k);
                for (const auto& press : presses_of(*s)) ctx->inject_input(press);
            }
            if (!text.empty()) ctx->inject_input(prism::input::TextInput{text});
            return true;
        });
    }, nb::arg("keys"), nb::arg("text"),
       "While an app runs: delivers these keys (\"Ctrl+S\", \"Tab\", ...) and then the text to the "
       "focused widget, as the window would.");
    m.def("_fail_next_run", [](){ g_fail_next_run.store(true, std::memory_order_release); });

    // --- watching files (doc/design/file-watching.md) ---
    nb::class_<PyWatcher>(m, "Watcher", nb::type_slots(py_watcher_type_slots), "A folder tree being watched (prism.watch).")
        .def("stop", &PyWatcher::stop, "Stops watching: no callback starts after this returns.")
        .def("watched_folders", &PyWatcher::watched_folders,
             "How many folders the system watches: one per folder with inotify (Linux), one otherwise.");
    m.def("watch", [](nb::object root_path, nb::callable on_change, nb::object skip, int depth, double batch,
                      std::optional<double> poll) {
        // str or any os.PathLike (pathlib.Path)
        auto root = nb::cast<std::string>(nb::module_::import_("os").attr("fspath")(root_path));
        prism::io::WatchOptions options;
        options.depth = depth;
        options.batch = std::chrono::milliseconds(static_cast<long>(batch * 1000));
        if (poll) options.poll = std::chrono::milliseconds(static_cast<long>(*poll * 1000));
        std::shared_ptr<PyHolder> skipped;
        if (!skip.is_none()) {
            skipped = std::make_shared<PyHolder>(std::move(skip));
            options.skip = [holder = skipped](const std::filesystem::path& folder) {
                if (!Py_IsInitialized()) return false;
                nb::gil_scoped_acquire gil;
                if (!holder->obj.is_valid()) return false;   // collected while it stopped
                try { return nb::cast<bool>(holder->obj(py_path(folder))); }
                catch (...) { report_python_callback_error(); return false; }
            };
        }
        auto holder = std::make_shared<PyHolder>(std::move(on_change));
        auto deliver = [holder](std::vector<prism::io::FileChange> changes) {
            if (!Py_IsInitialized()) return;
            static constexpr const char* kinds[] = {"created", "modified", "removed", "rescan"};
            nb::gil_scoped_acquire gil;
            if (!holder->obj.is_valid()) return;   // collected while it stopped
            try {
                nb::list batch;
                for (auto& c : changes)
                    batch.append(nb::make_tuple(py_path(c.path), kinds[static_cast<int>(c.kind)]));
                holder->obj(batch);
            } catch (...) { report_python_callback_error(); }
        };
        std::expected<prism::io::FileWatcher, std::error_code> made = [&] {
            nb::gil_scoped_release rel;   // the first walk asks `skip`, which takes the GIL
            return prism::io::FileWatcher::watch(root, std::move(options), std::move(deliver));
        }();
        if (!made) {   // OSError(errno, ...) is the matching subclass: NotADirectoryError, ...
            PyErr_SetObject(PyExc_OSError,
                            nb::make_tuple(made.error().value(), made.error().message(), root).ptr());
            throw nb::python_error();
        }
        return PyWatcher{std::move(*made), std::move(holder), std::move(skipped)};
    }, nb::arg("root"), nb::arg("on_change"), nb::kw_only(), nb::arg("skip") = nb::none(), nb::arg("depth") = -1,
       nb::arg("batch") = 0.05, nb::arg("poll") = nb::none(),
       "Watches the folder tree at root. on_change(changes) runs on the watcher's own thread with a "
       "batch of (path, kind) pairs, kind one of 'created', 'modified', 'removed', 'rescan' (read "
       "that folder again). skip(folder) -> True leaves a folder unwatched; it is asked as folders "
       "are found, and again when an entry appears in one. depth -1: the whole tree, 0: root's "
       "entries only. batch: seconds over which changes are coalesced. poll: seconds between walks "
       "of the tree, instead of the system's own way (used anyway where there is none). Returns a Watcher; it "
       "stops when stopped or collected.");

    // --- platform services: file dialogs, message boxes, drops ---
    m.def("choose_files", [](nb::callable done, std::string kind, std::string title,
                             std::vector<std::pair<std::string, std::string>> filters, std::string start) {
        static const std::map<std::string, FileDialogKind> kinds{
            {"open", FileDialogKind::Open}, {"open_many", FileDialogKind::OpenMany},
            {"save", FileDialogKind::Save}, {"folder", FileDialogKind::Folder}};
        auto k = kinds.find(kind);
        if (k == kinds.end())
            throw nb::value_error("choose_files: kind must be 'open', 'open_many', 'save' or 'folder'");
        FileDialog dialog{.kind = k->second, .title = std::move(title), .filters = {}, .start = std::move(start)};
        for (auto& [name, patterns] : filters) dialog.filters.push_back({name, patterns});
        auto holder = std::make_shared<PyHolder>(std::move(done));
        wait_for_context("prism.choose_files");
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (!g_ctx) throw std::runtime_error("prism.choose_files: the app has ended");
        g_ctx->choose_files(std::move(dialog), [holder](FileDialogResult r) {
            if (!Py_IsInitialized()) return;
            nb::gil_scoped_acquire gil;
            try { holder->obj(r.paths, r.error); }
            catch (...) { report_python_callback_error(); }
        });
    }, nb::arg("on_done"), nb::arg("kind") = "open", nb::arg("title") = "",
       nb::arg("filters") = std::vector<std::pair<std::string, std::string>>{}, nb::arg("start") = "",
       "Any thread, while an app runs. Shows the platform's file dialog and returns at once; "
       "on_done(paths, error) runs on the logic thread: paths empty when cancelled, error set when "
       "the platform has none. kind: 'open', 'open_many', 'save' or 'folder'; filters: "
       "[(name, 'txt;md'), ...].");
    m.def("show_message", [](std::string text, std::string title, std::string kind) {
        static const std::map<std::string, MessageKind> kinds{
            {"info", MessageKind::Info}, {"warning", MessageKind::Warning}, {"error", MessageKind::Error}};
        auto k = kinds.find(kind);
        if (k == kinds.end()) throw nb::value_error("show_message: kind must be 'info', 'warning' or 'error'");
        wait_for_context("prism.show_message");
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (!g_ctx) throw std::runtime_error("prism.show_message: the app has ended");
        g_ctx->show_message(k->second, std::move(title), std::move(text));
    }, nb::arg("text"), nb::arg("title") = "", nb::arg("kind") = "info",
       "Any thread, while an app runs. The platform's message box (ignored where there is none).");
    m.def("request_attention", []() {
        if (!wait_for_app()) return;
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (g_ctx) g_ctx->request_attention();
    }, "Any thread: calls the user to the window while they work in another app: its icon blinks, or "
       "bounces on macOS, until they come. Does nothing when no app runs, or where the system cannot.");
    m.def("in_front", []() {
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        return g_ctx && g_ctx->in_front();
    }, "Any thread: whether one of the running app's windows is the one the user works in.");
    m.def("copy_text", [](std::string text) {
        if (!wait_for_app()) return;
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (g_ctx) g_ctx->copy_text(std::move(text));
    }, nb::arg("text"),
       "Any thread: puts `text` on the clipboard of the running app. Does nothing when no app runs, "
       "or when its backend has no clipboard.");
    m.def("read_clipboard", [](nb::callable on_text) {
        auto holder = std::make_shared<PyHolder>(std::move(on_text));
        if (!wait_for_app()) return;
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (!g_ctx) return;
        g_ctx->read_clipboard([holder](std::string text) {
            if (!Py_IsInitialized()) return;
            nb::gil_scoped_acquire gil;
            try { holder->obj(text); }
            catch (...) { report_python_callback_error(); }
        });
    }, nb::arg("on_text"),
       "Any thread: on_text(text) runs on the logic thread, soon, with the text on the clipboard; '' "
       "when it holds none. Never called when no app runs.");
    m.def("paste", []() {
        if (!wait_for_app()) return;
        std::lock_guard<std::mutex> lk(g_handle_mutex);
        if (g_ctx) g_ctx->request_paste(g_ctx->window().id());
    }, "Any thread: pastes the clipboard into the focused widget of the app's main window, as "
       "Ctrl/Cmd+V does. Does nothing when no app runs.");
    m.def("_clipboard_text", []() {
        return with_headless_clipboard([](const HeadlessClipboard& cb) { return cb.text(); });
    }, "Test-only: the text on the headless clipboard of the running app.");
    m.def("_set_clipboard_text", [](std::string text) {
        with_headless_clipboard([&text](const HeadlessClipboard& cb) { cb.set_text(std::move(text)); });
    }, nb::arg("text"), "Test-only: puts `text` on the headless clipboard of the running app.");
    m.def("_set_clipboard_image", [](std::string mime, nb::bytes data) {
        const auto* bytes = static_cast<const std::uint8_t*>(data.data());
        prism::input::PasteImage image{std::move(mime), {bytes, bytes + data.size()}};
        with_headless_clipboard([&image](const HeadlessClipboard& cb) { cb.set_image(std::move(image)); });
    }, nb::arg("mime"), nb::arg("data"), "Test-only: puts a picture on the headless clipboard of the running app.");
    m.def("set_theme", [](std::string name, std::optional<bool> compact) {
        if (name != "light" && name != "dark" && name != "system" && name != "classic_dark"
            && name != "classic_light")
            throw nb::value_error("set_theme: 'light', 'dark', 'system', 'classic_dark' or 'classic_light'");
        wait_for_context("prism.set_theme");
        // Posted outside g_handle_mutex: posting takes it too.
        try_post_any_thread([name, compact] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (!ctx) return;
            if (compact) ctx->set_compact(*compact);
            if (name == "system") ctx->follow_system_theme();
            else if (name == "classic_dark") ctx->set_theme(classic_dark_theme());
            else if (name == "classic_light") ctx->set_theme(classic_light_theme());
            else ctx->set_theme(name == "light" ? light_theme() : dark_theme());
        });
    }, nb::arg("name"), nb::kw_only(), nb::arg("compact") = nb::none(),
       "Any thread, while an app runs: 'light', 'dark', or 'system' (follow the OS, also when "
       "it changes); 'classic_dark' or 'classic_light' for the look before the modern one. Every "
       "window repaints. compact=True: tighter margins and gaps, for a tool made of panels (None "
       "leaves them as they are).");
    m.def("set_zoom", [](float factor) {
        if (!(factor >= AppContext::min_zoom && factor <= AppContext::max_zoom))
            throw nb::value_error("set_zoom: a factor between 0.5 and 3");
        wait_for_context("prism.set_zoom");
        try_post_any_thread([factor] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (ctx) ctx->set_zoom(factor);
        });
    }, nb::arg("factor"),
       "Any thread, while an app runs: everything in every window that much larger or smaller, 0.5 to "
       "3 (1.25 is 25% larger). The windows keep their size on the screen and lay their content out again.");
    m.def("set_mono_font", [](std::string path) {
        if (!path.empty() && !prism::backends::is_font(path)) throw nb::value_error(("set_mono_font: not a font: " + path).c_str());
        wait_for_context("prism.set_mono_font");
        try_post_any_thread([path = std::move(path)] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (ctx) ctx->set_mono_font(path);
        });
    }, nb::arg("path"),
       "Any thread, while an app runs: the font of the code editors, logs, terminals and mono text areas of every "
       "window, a font file (mono_fonts() lists the installed ones), or \"\" for the one the app started with. What "
       "it lacks comes from that one. ValueError: the file is no font.");
    m.def("mono_fonts", [] {
        std::vector<prism::backends::FontFamily> found;
        {
            nb::gil_scoped_release release;
            found = prism::backends::mono_fonts();
        }
        nb::dict out;
        for (const auto& f : found) out[f.name.c_str()] = py_path(f.path);
        return out;
    }, "The fixed-width font families installed, by name, each with the file of its regular face: what to offer for "
       "set_mono_font(). It opens every font file: call it from a worker thread.");
    m.def("_zoom", []() -> float {
        return dispatch_sync_read<float>([] {
            std::lock_guard<std::mutex> lk(g_handle_mutex);
            return g_ctx ? g_ctx->zoom() : 1.f;
        });
    }, "Test-only: the running app's zoom.");
    m.def("theme", []() -> std::string {
        return dispatch_sync_read<std::string>([] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            return std::string{theme_kind(ctx ? ctx->theme() : Theme{})};
        });
    }, "Any thread: 'light' or 'dark', what the windows really show, whoever chose it: the app, or the OS "
       "while set_theme('system') follows it. 'dark', the look an app starts with, when none runs.");
    m.def("on_theme_change", [](nb::object fn) {
        auto holder = fn.is_none() ? nullptr : std::make_shared<PyHolder>(std::move(fn));
        std::lock_guard<std::mutex> lk(g_theme_change_mutex);
        g_theme_change.swap(holder);
    }, nb::arg("callback").none(),
       "callback(name) runs on the logic thread when the windows turn 'light' or 'dark', by set_theme() or because "
       "the OS changed while it is followed: for pictures and colours the app makes itself. None removes it. Set it "
       "before prism.run or while it runs.");
    m.def("_simulate_system_theme", [](bool dark) {
        wait_for_context("_simulate_system_theme");
        (void)try_post_any_thread([dark] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (ctx) ctx->inject_input(prism::input::SystemTheme{dark});
        });
    }, nb::arg("dark"), "Test-only: the OS turns dark or light.");
    m.def("open_window", [](nb::object model, std::string title, int width, int height) {
        if (!nb::isinstance<PyModel>(model)) throw nb::type_error("open_window: needs a prism.Model");
        wait_for_context("prism.open_window");
        // The model stays alive until the run ends (it is the window's model); posted outside
        // g_handle_mutex: posting takes it too.
        auto holder = std::make_shared<PyHolder>(model);
        {
            std::lock_guard<std::mutex> lk(g_window_models_mutex);
            g_window_models.push_back(holder);
        }
        auto* pm = &nb::cast<PyModel&>(model);
        try_post_any_thread([pm, holder, title = std::move(title), width, height] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (!ctx) return;
            nb::gil_scoped_acquire gil;   // building its view runs the model's view()
            ctx->open_window(*pm, {.title = title.c_str(), .width = width, .height = height});
        });
    }, nb::arg("model"), nb::arg("title") = "PRISM", nb::arg("width") = 480, nb::arg("height") = 360,
       "While an app runs (any thread): shows `model` in a window of its own (desktop). It may read "
       "the main model's fields. Closing it removes it; the app goes on.");
    m.def("_window_count", []() {
        return dispatch_sync_read<int>([] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            int n = 0;
            if (ctx) ctx->registry().for_each([&](WindowId, WindowRegistry::Entry&) { ++n; });
            return n;
        });
    }, "Test-only: how many windows the running app has.");
    m.def("settings_dir", [](std::string org, std::string app) {
        return prism::backends::settings_dir(org, app).string();
    }, nb::arg("org"), nb::arg("app"),
       "The folder where this user's settings for `app` belong (created if needed): "
       "~/.local/share/<org>/<app> on Linux, %APPDATA% on Windows, Application Support on macOS.");
    m.def("on_file_drop", [](nb::object fn) {
        auto holder = fn.is_none() ? nullptr : std::make_shared<PyHolder>(std::move(fn));
        std::lock_guard<std::mutex> lk(g_file_drop_mutex);
        g_file_drop = std::move(holder);
    }, nb::arg("callback").none(),
       "callback(paths, x, y) runs on the logic thread for every file dropped on the window; "
       "None removes it. Set it before prism.run or while it runs.");
    m.def("on_close_request", [](nb::object fn) {
        auto holder = fn.is_none() ? nullptr : std::make_shared<PyHolder>(std::move(fn));
        std::lock_guard<std::mutex> lk(g_close_request_mutex);
        g_close_request.swap(holder);
    }, nb::arg("callback").none(),
       "callback() runs on the logic thread when the user closes the main window or quits the app; "
       "returning False keeps it open: show a question, then call quit(), which asks nobody. "
       "None removes it. Set it before prism.run or while it runs.");
    m.def("_simulate_close_request", []() {
        wait_for_context("_simulate_close_request");
        (void)try_post_any_thread([] {
            AppContext* ctx = nullptr;
            {
                std::lock_guard<std::mutex> lk(g_handle_mutex);
                ctx = g_ctx;
            }
            if (ctx) ctx->inject_input(WindowClose{});
        });
    }, "Test-only: the user closes the main window.");
    m.def("_simulate_file_drop", [](std::vector<std::string> paths, float x, float y) {
        wait_for_context("_simulate_file_drop");
        // Posted outside g_handle_mutex: posting takes it too.
        prism::input::FileDrop drop{Point{X{x}, Y{y}}, std::move(paths)};
        try_post_any_thread([drop] { call_file_drop(drop); });
    }, nb::arg("paths"), nb::arg("x") = 0.f, nb::arg("y") = 0.f, "Test-only: a file drop, as the window would deliver it.");
    m.def("_run_headless", [](PyModel& model, int delay_ms){
        {
            bool expected = false;
            if (!g_run_guard.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
                throw std::runtime_error("prism.run already running");
            g_app_closed.store(false, std::memory_order_release);
            g_headless_quit_requested.store(false, std::memory_order_release);
        }
        RunGuardReset reset_guard;
        if (g_fail_next_run.exchange(false, std::memory_order_acq_rel))
            throw std::runtime_error("_fail_next_run(): forced failure for testing");
        nb::gil_scoped_release release;
        auto backend = Backend{std::make_unique<DelayHeadlessBackend>(delay_ms)};
        auto& window = backend.create_window({});
        auto setup = [](AppContext& ctx){
            // Install GIL wrapper for logic-thread drains (mouse/tick) — SDL-free core hook
            ctx.set_logic_wrapper([](std::function<void()> fn){
                // Once the interpreter is finalized, nothing that might drain Python
                // callbacks (mouse/tick logic-thread work) may run — drop it.
                // Safe: g_post_handle is reset before run()/_run_headless() returns, so no post can reach this drain anyway.
                if (!Py_IsInitialized()) return;
                nb::gil_scoped_acquire g;
                fn();
            });
            ctx.on_file_drop(&call_file_drop);
            ctx.on_close_request(&python_may_close);
            ctx.on_theme_change(python_theme_change());
            handle_is_ready(ctx);
        };
        model_app(backend, window, model, setup);
    }, nb::arg("model"), nb::arg("delay_ms")=100);

    m.def("run", [](PyModel& model, std::string title, std::string ui_font, std::string mono_font, std::string symbols_font,
                     WindowKept kept){
        {
            bool expected = false;
            if (!g_run_guard.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
                throw std::runtime_error("prism.run already running");
            g_app_closed.store(false, std::memory_order_release);
        }
        RunGuardReset reset_guard;
        if (g_fail_next_run.exchange(false, std::memory_order_acq_rel))
            throw std::runtime_error("_fail_next_run(): forced failure for testing");
        // Must be called from main thread on macOS
        nb::gil_scoped_release release;
        RenderConfig render_cfg;
        if (!ui_font.empty()) render_cfg.font_path = ui_font.c_str();
        if (!mono_font.empty()) render_cfg.mono_font_path = mono_font.c_str();
        if (!symbols_font.empty()) render_cfg.symbols_font_path = symbols_font.c_str();
        auto backend = Backend::software(render_cfg);
        WindowConfig cfg;
        cfg.title = title.c_str();
        WindowGeometry geometry = geometry_of(kept);
        auto& window = backend.create_window(geometry.applied_to(cfg));
        auto setup = [&geometry](AppContext& ctx){
            ctx.remember_window_size(geometry);
            ctx.set_logic_wrapper([](std::function<void()> fn){
                // Once the interpreter is finalized, nothing that might drain Python
                // callbacks (mouse/tick logic-thread work) may run — drop it.
                // Safe: g_post_handle is reset before run()/_run_headless() returns, so no post can reach this drain anyway.
                if (!Py_IsInitialized()) return;
                nb::gil_scoped_acquire g;
                fn();
            });
            ctx.on_file_drop(&call_file_drop);
            ctx.on_close_request(&python_may_close);
            ctx.on_theme_change(python_theme_change());
            handle_is_ready(ctx);
            if (const auto after = prism::app::run_detail::quit_after_from_env(std::getenv("PRISM_QUIT_AFTER_MS"))) {
                prism::app::run_detail::schedule_quit(ctx, *after);
            }
        };
        model_app(backend, window, model, setup);
        return kept_of(geometry);
    }, nb::arg("model"), nb::arg("title"), nb::arg("ui_font"), nb::arg("mono_font"), nb::arg("symbols_font"), nb::arg("window"),
       "Private, see prism.run(). `window`: width, height, x, y, whether x and y are known, maximized; gives them as they were left.");
}

// KDE syntax definitions (prism-syntax). Without it these raise, as document(markdown=True)
// does without prism-markdown; has_syntax tells the two apart. The repository belongs to the
// logic thread, so each call runs there through dispatch_sync_read: directly before the app runs,
// posted and waited for while it runs.
static void add_syntax_folder(const std::string& path) {
#ifdef PRISM_PYTHON_SYNTAX
    dispatch_sync_read<bool>([path] {
        prism::text::syntax::repository().add_folder(path);
        return true;
    });
#else
    throw nb::value_error("syntax_folder: this build has no prism-syntax");
#endif
}

static void remove_syntax_folder(const std::string& path) {
#ifdef PRISM_PYTHON_SYNTAX
    dispatch_sync_read<bool>([path] {
        prism::text::syntax::repository().remove_folder(path);
        return true;
    });
#else
    throw nb::value_error("remove_syntax_folder: this build has no prism-syntax");
#endif
}

static std::optional<std::string> syntax_name_for(const std::string& file_name) {
#ifdef PRISM_PYTHON_SYNTAX
    return dispatch_sync_read<std::optional<std::string>>([file_name] {
        return prism::text::syntax::repository().name_for_file(file_name);
    });
#else
    throw nb::value_error("syntax_for: this build has no prism-syntax");
#endif
}

static std::vector<std::string> syntax_definition_names() {
#ifdef PRISM_PYTHON_SYNTAX
    return dispatch_sync_read<std::vector<std::string>>([] {
        return prism::text::syntax::repository().names();
    });
#else
    throw nb::value_error("syntax_names: this build has no prism-syntax");
#endif
}

void bind_terminals(nb::module_& m) {
#ifdef PRISM_PYTHON_TERMINAL
    bind_terminal(m);
    m.attr("has_terminal") = true;
#else
    m.attr("has_terminal") = false;
#endif
}

void bind_syntax(nb::module_& m) {
#ifdef PRISM_PYTHON_SYNTAX
    // At import, before any app runs: the lookup is a plain pointer the logic thread reads.
    prism::text::syntax::install_repository_lookup();
    m.attr("has_syntax") = true;
#else
    m.attr("has_syntax") = false;
#endif
    m.def("syntax_folder", [](nb::object path) {
        add_syntax_folder(nb::cast<std::string>(nb::module_::import_("os").attr("fspath")(path)));
    }, nb::arg("path"),
         "Adds a folder of KDE syntax definitions (*.xml) to the ones code editors highlight with. "
         "Any thread: returns once the folder is loaded.");
    m.def("remove_syntax_folder", [](nb::object path) {
        remove_syntax_folder(nb::cast<std::string>(nb::module_::import_("os").attr("fspath")(path)));
    }, nb::arg("path"),
         "Forgets the definitions of a folder given to syntax_folder() with this path; those of the same name in "
         "other folders are used again. Any thread: returns once it is done.");
    m.def("syntax_for", &syntax_name_for, nb::arg("file_name"),
          "The name of the syntax definition for a file name (\"Python\" for \"a.py\"), or None.");
    m.def("syntax_names", &syntax_definition_names, "The names of the syntax definitions loaded.");
}

NB_MODULE(_prism_ext, m) {
    bind_runtime(m);
    bind_syntax(m);
    bind_terminals(m);
    bind_handles(m);
    bind_plot(m);
    bind_tree_table(m);
    bind_diagram(m);
    bind_chooser(m);
    bind_family_color(m);
    bind_view(m);
    bind_model(m);
    bind_app(m);
}
