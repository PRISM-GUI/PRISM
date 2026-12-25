// Python bindings for PRISM, one translation unit split across the headers beside it: each
// header uses what the ones above it define, so the include order matters.
#include "common.hpp"
#include "runtime.hpp"
#include "tree_table.hpp"
#include "bound_handles.hpp"
#include "text_bound.hpp"
#include "terminal_bound.hpp"
#include "fuzzy_bound.hpp"
#include "diagram_bound.hpp"
#include "plot_handles.hpp"
#include "py_view.hpp"
#include "py_model.hpp"
#include "plot_bound.hpp"

#include <prism/app/event_routing.hpp>
#include <prism/app/headless_clipboard.hpp>
#include <prism/backends/system_fonts.hpp>
#include <prism/input/hit_test.hpp>
#include <prism/io/file_watcher.hpp>
#include <prism/text/syntax.hpp>
#include <prism/ui/text_input_hooks.hpp>

#include <optional>
#include <vector>

// prism.watch's handle: the watcher, stopped (and its thread joined) without the GIL, since its
// callbacks take the GIL to run.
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

struct TextKeyBridge {
    explicit TextKeyBridge(nb::callable cb) : cb_(std::move(cb)) {}
    TextKeyBridge(const TextKeyBridge&) = default;
    TextKeyBridge(TextKeyBridge&&) = default;
    TextKeyBridge& operator=(const TextKeyBridge&) = default;
    TextKeyBridge& operator=(TextKeyBridge&&) = default;
    ~TextKeyBridge() { release_py_object_guarded(cb_); }

    bool operator()(const prism::input::KeyPress& kp) const {
        if (!Py_IsInitialized()) return false;
        nb::gil_scoped_acquire acq;
        try {
            return nb::cast<bool>(cb_(std::string(prism::ui::text_key_name(kp))));
        } catch (...) {
            report_python_callback_error();
            return false;
        }
    }

private:
    nb::callable cb_;
};

// on_submit/on_key for the one-line fields: the hook registry takes a plain C++ callback because
// the delegate sees the Field, not the Python handle.
template <typename H>
void bind_text_field_hooks(nb::class_<H>& cls) {
    cls.def("on_submit", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("on_submit(): handle is not bound to a Model");
        auto conn = prism::ui::on_text_submit(h.field, [wc = WeakCallback(cb)](std::string_view text) {
            wc(std::string(text));
        });
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(text) when Enter is pressed in the field; in a text area, Shift+Enter then starts a new "
       "line. Returns a Connection.");
    cls.def("on_key", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("on_key(): handle is not bound to a Model");
        auto conn = prism::ui::on_text_key(h.field, TextKeyBridge{cb});
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(key_name) -> bool for Up, Down, PageUp and PageDown while the field has focus; True "
       "means the field leaves the key alone. Returns a Connection.");
    cls.def("on_caret", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("on_caret(): handle is not bound to a Model");
        auto conn = prism::ui::on_text_caret(h.field, [wc = WeakCallback(cb)](std::string_view text, std::size_t caret) {
            wc(std::string(text), prism::core::utf8::count_upto(text, caret));
        });
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(text, caret) after each edit or caret move of the user's, just before .value takes the "
       "text: the caret as an index in it. Returns a Connection.");
    cls.def("set_text", [](nb::object self, const std::string& text, std::size_t caret) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("set_text(): handle is not bound to a Model");
        prism::ui::place_text_caret(h.field, text, prism::core::utf8::offset(text, caret));
        self.attr("value") = text;
    }, nb::arg("text"), nb::arg("caret"),
       "Sets .value and puts the caret at an index in it; setting .value alone puts it at the end.");
    cls.def("focus", [](nb::object self) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("focus(): handle is not bound to a Model");
        list_op_dispatch(h.owner, [field = h.field, owner = h.owner] { prism::ui::focus_text(field); });
    }, "Puts the keyboard in the field, a one-line field's text selected; when its panel is not "
       "shown yet, as soon as it is. Posted to the logic thread.");
    cls.def("on_paste_image", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("on_paste_image(): handle is not bound to a Model");
        auto conn = prism::ui::on_paste_image(h.field, [wc = WeakCallback(cb)](const prism::input::PasteImage& image) {
            if (!Py_IsInitialized()) return;
            nb::gil_scoped_acquire acq;
            wc(image.mime, nb::bytes(image.data.data(), image.data.size()));
        });
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(mime, data) when a picture is pasted in the field, which only holds text: `data` is the "
       "bytes of an image file, `mime` its kind (\"image/png\"). Returns a Connection.");
}

// What only a right-click menu offers: on_open answers what its items should be just before each
// open.
static void bind_context_menu_extras(nb::class_<BoundContextMenu>& cls) {
    cls.def("on_open", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<BoundContextMenu&>(self);
        if (!h.field) throw nb::value_error("on_open(): handle is not bound to a Model");
        auto* f = h.field;
        auto conn = prism::ui::on_open(*f, [source = WeakValue(cb), f]() -> std::vector<MenuItem> {
            if (!Py_IsInitialized()) return f->get().items;
            nb::gil_scoped_acquire acq;
            try {
                nb::object answer = source();
                if (answer.is_none()) return f->get().items;
                return python_menu_items(answer);
            } catch (...) {
                report_python_callback_error();
                return f->get().items;
            }
        });
        if (h.owner) conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb() -> list | None on the logic thread just before the menu opens; its items replace the "
       "current ones, None keeps them. An error keeps them too. Returns a Connection.");
}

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

static void bind_runtime(nb::module_& m) {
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

static void bind_handles(nb::module_& m) {
    nb::class_<BoundSliderValue>(m, "BoundSlider", nb::dynamic_attr(), nb::is_weak_referenceable(),
                                 "Bound handle for a Model's slider field. .value/.range "
                                 "assignments may be made from any thread (posted to the "
                                 "logic thread); reads dispatch synchronously.")
        .def_prop_rw("value", &BoundSliderValue::get, &validated_set<BoundSliderValue, double>,
                     "Any thread. Current slider value (assigned unclamped — only mouse drags clamp into range).")
        .def_prop_rw("range", &BoundSliderValue::range, &BoundSliderValue::set_range_tuple,
                     "Any thread. The slider's (min, max) bounds as a tuple; assigning a "
                     "(min, max) tuple posts the change to the logic thread, like .value.")
        .def_prop_ro("label", &BoundSliderValue::label, "Caption drawn above the track; empty: none.")
        .def_prop_ro("unit", &BoundSliderValue::unit, "Printed after the value in the caption.")
        .def_prop_ro("step", &BoundSliderValue::step, "Snapping step; 0 = continuous. Sets the caption's decimals.")
        .def("observe", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundSliderValue&>(self).observe(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def("get", &BoundSliderValue::get, "Any thread; dispatched read. Same as .value.")
        .def("set", &validated_set<BoundSliderValue, double>, nb::arg("value"),
             "Any thread; posted to the logic thread. Same as assigning .value.")
        .def("set_range", [](BoundSliderValue& self, double mn, double mx) {
            PyErr_WarnEx(PyExc_DeprecationWarning,
                         "set_range() is deprecated; assign a (min, max) tuple to .range instead", 1);
            self.set_range(mn, mx);
        }, nb::arg("min"), nb::arg("max"),
             "Deprecated alias for assigning a (min, max) tuple to .range.");

    nb::class_<BoundCheckboxValue>(m, "BoundCheckbox", nb::dynamic_attr(), nb::is_weak_referenceable(),
                                   "Bound handle for a Model's checkbox field. Writes may be "
                                   "made from any thread (posted to the logic thread); reads "
                                   "dispatch synchronously.")
        .def_prop_rw("value", &BoundCheckboxValue::get, &validated_set<BoundCheckboxValue, bool>,
                     "Any thread. Current checked state.")
        .def("observe", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundCheckboxValue&>(self).observe(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def("get", &BoundCheckboxValue::get, "Any thread; dispatched read. Same as .value.")
        .def("set", &validated_set<BoundCheckboxValue, bool>, nb::arg("value"),
             "Any thread; posted to the logic thread. Same as assigning .value.");

    bind_widget_value<BoundExpander, bool>(m, "BoundExpander",
        "Bound handle for a Model's section header: .value is True while the section is open.")
        .def_prop_ro("title", [](const BoundExpander& h) { return h.state().title; });
    bind_widget_value<BoundLink, std::int64_t>(m, "BoundLink",
        "Bound handle for a Model's link: .value counts the clicks; observe() fires on each.")
        .def_prop_ro("text", [](const BoundLink& h) { return h.state().text; })
        .def_prop_rw("url", [](const BoundLink& h) { return h.state().url; },
                     [](BoundLink& h, std::string u) { h.modify([u = std::move(u)](Link& l) { l.url = u; }); },
                     "What a click opens. Any thread; posted.");
    bind_widget_value<BoundColor, std::string>(m, "BoundColor",
        "Bound handle for a Model's color picker: .value is \"#RRGGBB\"; setting it takes the same, "
        "with or without '#' (anything else raises ValueError).");
    bind_widget_value<BoundDate, std::string>(m, "BoundDate",
        "Bound handle for a Model's date picker: .value is \"YYYY-MM-DD\"; setting it takes the same "
        "(anything else, or a date that does not exist, raises ValueError).");
    bind_widget_value<BoundTime, std::string>(m, "BoundTime",
        "Bound handle for a Model's time of day: .value is \"HH:MM\"; setting it takes the same "
        "(anything else raises ValueError).");
    bind_widget_value<BoundPicture, std::int64_t>(m, "BoundPicture", "Bound handle for a Model's picture.")
        .def_prop_ro("has_image", [](const BoundPicture& h) { return h.state().image != nullptr; })
        .def_prop_rw("description", [](const BoundPicture& h) { return h.state().description; },
                     [](BoundPicture& h, std::string d) { h.modify([d = std::move(d)](Picture& p) { p.description = d; }); },
                     "What it shows, for assistive tech. Any thread; posted.")
        .def("load", [](BoundPicture& h, std::string path) {
                auto img = picture_image(path, h.state().size);   // read here: a bad file raises now
                h.modify([img](Picture& p) { p.image = img; });
            }, nb::arg("path"), "Shows the image in `path` instead. Any thread; posted.");
    bind_widget_value<BoundChoice, std::optional<std::string>>(m, "BoundChoice",
        "Bound handle for a Model's choice: .value is the chosen option or None; a string that is "
        "not one of the options raises ValueError.")
        .def_prop_rw("options", [](const BoundChoice& h) { return h.state().options; },
                     [](BoundChoice& h, std::vector<std::string> opts) {
                         h.modify([opts = std::move(opts)](Choice& c) { c.set_options(std::move(opts)); });
                     },
                     "The options; the chosen name stays chosen, at its new index, or None once it "
                     "is gone. Any thread; posted.");
    bind_widget_value<BoundRadio, std::string>(m, "BoundRadio",
        "Bound handle for a Model's radio field: .value is the chosen option. Setting a string "
        "that is not one of the options raises ValueError.");
    bind_widget_value<BoundSpinBoxInt, std::int64_t>(m, "BoundSpinBoxInt",
        "Bound handle for a Model's integer spin box. Writes are kept inside [min, max].");
    bind_widget_value<BoundSpinBoxFloat, double>(m, "BoundSpinBoxFloat",
        "Bound handle for a Model's float spin box. Writes are kept inside [min, max].");
    bind_widget_value<BoundProgress, double>(m, "BoundProgress",
        "Bound handle for a Model's progress bar: .value, display only.")
        .def_prop_rw("busy", [](const BoundProgress& h) { return h.state().busy; },
                     [](BoundProgress& h, bool v) { h.modify([v](ProgressBar& p) { p.busy = v; }); },
                     "The work's length is unknown: a segment slides instead of the value.");
    bind_widget_value<BoundButton, std::int64_t>(m, "BoundButton",
        "Bound handle for a Model's button: .value counts the clicks; observe() fires on each.")
        .def_prop_rw("text", [](const BoundButton& h) { return h.state().text; },
                     [](BoundButton& h, std::string v) { h.modify([v = std::move(v)](Button& b) { b.text = std::move(v); }); },
                     "The label. Assignable; any thread, posted.")
        .def_prop_rw("primary", [](const BoundButton& h) { return h.state().primary; },
                     [](BoundButton& h, bool v) { h.modify([v](Button& b) { b.primary = v; }); },
                     "Whether the button stands out as the main action. Any thread; posted.")
        .def_prop_ro("has_icon", [](const BoundButton& h) { return h.state().icon != nullptr; })
        .def_prop_rw("checked", [](const BoundButton& h) { return h.state().checked; },
                     [](BoundButton& h, std::optional<bool> v) { h.modify([v](Button& b) { b.checked = v; }); },
                     "A toggle's state (True or False), or None for a plain button. Any thread; posted.");
    bind_widget_value<BoundComboBox, std::string>(m, "BoundComboBox",
        "Bound handle for a Model's combo box: .value is the text (free text, not only an option).")
        .def_prop_rw("options", [](const BoundComboBox& h) { return h.state().options; },
                     [](BoundComboBox& h, std::vector<std::string> v) {
                         h.modify([v = std::move(v)](ComboBox& c) { c.options = v; });
                     });
    bind_widget_value<BoundPopup, bool>(m, "BoundPopup",
        "Bound handle for a Model's popup (place its widgets with vb.popup(handle, fn)): .value "
        "and .open are whether it is open.")
        .def_prop_rw("open", &BoundPopup::get, &validated_set<BoundPopup, bool>);

    bind_menu<BoundMenu>(m, "BoundMenu",
        "Bound handle for a Model's menu: on_choice(cb) runs cb(label) each time the user picks an "
        "item (click, keys or shortcut); .value counts those choices.");
    auto context_cls = bind_menu<BoundContextMenu>(m, "BoundContextMenu",
        "Bound handle for a Model's right-click menu (place it with vb.context_menu(handle)): as "
        "BoundMenu, and its items can be replaced and answered per open.");
    bind_context_menu_extras(context_cls);

    bind_widget_value<BoundLabel, std::string>(m, "BoundLabel",
        "Bound handle for a Model's label: .value is its text.")
        .def_prop_ro("heading", [](const BoundLabel& h) { return h.state().heading; });
    auto text_area_cls = bind_widget_value<BoundTextArea, std::string>(m, "BoundTextArea",
        "Bound handle for a Model's text area: .value is its text.");
    bind_text_field_hooks(text_area_cls);
    text_area_cls.def_prop_ro("read_only", [](const BoundTextArea& h) { return h.state().read_only; })
        .def_prop_ro("rows", [](const BoundTextArea& h) { return h.state().rows; });
    auto text_field_cls = bind_widget_value<BoundTextField, std::string>(m, "BoundTextField",
        "Bound handle for a Model's one-line text field: .value is its text.");
    text_field_cls.def_prop_ro("placeholder", [](const BoundTextField& h) { return h.state().placeholder; });
    bind_text_field_hooks(text_field_cls);
    auto password_cls = bind_widget_value<BoundPassword, std::string>(m, "BoundPassword",
        "Bound handle for a Model's password field: .value is its text, shown as bullets.");
    password_cls.def_prop_ro("placeholder", [](const BoundPassword& h) { return h.state().placeholder; });
    bind_text_field_hooks(password_cls);
    bind_widget_value<BoundTabs, std::int64_t>(m, "BoundTabs",
        "Bound handle for a Model's tab bar (place it with vb.tabs(handle, pages)): .value is the "
        "selected tab's index.");
    bind_widget_value<BoundDialog, bool>(m, "BoundDialog",
        "Bound handle for a Model's modal dialog (place it with vb.dialog(handle)): .open shows it; "
        "on_choice(cb) runs cb(button) when the user picks a button.")
        .def_prop_rw("open", &BoundDialog::get, &validated_set<BoundDialog, bool>)
        .def_prop_ro("chosen", [](const BoundDialog& h) -> std::optional<std::string> {
            auto d = h.state();
            if (!d.chosen || *d.chosen >= d.buttons.size()) return std::nullopt;
            return d.buttons[*d.chosen];
        }, "The button the user picked last, or None (closed with Escape, or not answered yet).")
        .def("on_choice", [](nb::object self, nb::callable cb) {
            auto& h = nb::cast<BoundDialog&>(self);
            if (!h.field) throw nb::value_error("on_choice(): handle is not bound to a Model");
            auto* f = h.field;
            auto last = std::make_shared<std::uint64_t>(f->get().activations);
            auto conn = f->on_change().connect([wc = WeakCallback(cb), last](const Dialog& d) {
                if (d.activations == *last) return;
                *last = d.activations;
                if (d.chosen && *d.chosen < d.buttons.size()) wc(d.buttons[*d.chosen]);
            });
            if (h.owner) conn.keep_alive(h.owner);
            return keep_connection(self, std::move(conn), cb);
        }, nb::arg("callback"), "Runs callback(button) on the logic thread when the user picks a button.");

    nb::class_<BoundDockLayout>(m, "BoundDockLayout", nb::dynamic_attr(), nb::is_weak_referenceable(),
        "Bound handle for a Model's dock layout (prism.dock_layout): .value is the layout as nested "
        "dicts; the user's moves, split sizes and tab choices show up in it. Place the dock with "
        "vb.dock(handle, panels).")
        .def_prop_rw("value", [](const BoundDockLayout& h) { return dock_to_py(h.get().root); },
                     [](BoundDockLayout& h, nb::handle v) {
                         auto root = dock_from_py(v);
                         h.modify([root = std::move(root)](DockLayout& l) {   // floating stays
                             forget_seen(l);
                             l.root = root;
                         });
                     },
                     "The docked panels' arrangement. Any thread. Writes are posted to the logic thread.")
        .def_prop_rw("floating", [](const BoundDockLayout& h) { return h.get().floating; },
                     [](BoundDockLayout& h, std::vector<std::string> v) {
                         h.modify([v = std::move(v)](DockLayout& l) { l.floating = v; });
                     },
                     "The panels in windows of their own (desktop). Any thread; writes are posted.")
        .def_prop_rw("closed", [](const BoundDockLayout& h) { return h.get().closed; },
                     [](BoundDockLayout& h, std::vector<std::string> v) {
                         h.modify([v = std::move(v)](DockLayout& l) { l.closed = v; });
                     },
                     "The panels kept out of the dock: closed by the user, or hidden by the app "
                     "(taken out of .value and listed here). Any thread; writes are posted.")
        .def_prop_rw("auto_hidden", [](const BoundDockLayout& h) {
                         nb::list out;
                         for (auto& a : h.get().auto_hidden) out.append(auto_hidden_to_py(a));
                         return out;
                     },
                     [](BoundDockLayout& h, nb::handle v) {
                         std::vector<AutoHidden> list;
                         for (auto a : nb::cast<nb::list>(v)) list.push_back(auto_hidden_from_py(a));
                         h.modify([list = std::move(list)](DockLayout& l) { l.auto_hidden = list; });
                     },
                     "The panels on the dock's side bars, as dicts: name, side (left, right, top or "
                     "bottom), size (0: the default) and mates (the panels it docks back beside). "
                     "Any thread; writes are posted.")
        .def_prop_rw("places", [](const BoundDockLayout& h) {
                         nb::list out;
                         for (auto& p : h.get().places) out.append(panel_place_to_py(p));
                         return out;
                     },
                     [](BoundDockLayout& h, nb::handle v) {
                         std::vector<PanelPlace> list;
                         for (auto p : nb::cast<nb::list>(v)) list.push_back(panel_place_from_py(p));
                         h.modify([list = std::move(list)](DockLayout& l) { l.places = list; });
                     },
                     "Where the floating panels' cards sit once moved, as dicts: name, x, y, width, "
                     "height (all but the name optional). Only floating panels' places are kept when a "
                     "saved layout is reconciled. Any thread; writes are posted.")
        .def_prop_rw("auto_open", [](const BoundDockLayout& h) { return h.get().auto_open; },
                     [](BoundDockLayout& h, std::string v) {
                         h.modify([v = std::move(v)](DockLayout& l) {
                             forget_seen(l);   // the one shown until now
                             l.auto_open = v;
                         });
                     },
                     "The auto-hidden panel shown over the dock, or \"\". Any thread; writes are posted.")
        .def_prop_rw("news", [](const BoundDockLayout& h) {
                         auto l = h.get();
                         forget_seen(l);
                         return l.news;
                     },
                     [](BoundDockLayout& h, std::vector<std::string> v) {
                         h.modify([v = std::move(v)](DockLayout& l) {
                             l.news = v;
                             forget_seen(l);
                         });
                     },
                     "The panels with something the user has not seen: a dot on their tab, until it is "
                     "shown. One shown now takes none. Any thread; writes are posted.")
        .def_prop_ro("news_says", [](const BoundDockLayout& h) {
                         auto l = h.get();
                         forget_seen(l);
                         return l.news_says;
                     }, "By panel, what add_news() was told to say of it.")
        .def_prop_ro("tooltips", [](const BoundDockLayout& h) { return h.get().tooltips; },
                     "By panel, the text set_tooltip() gave.")
        .def("set_tooltip", [](BoundDockLayout& h, std::string name, std::string text) {
                 h.modify([name = std::move(name), text = std::move(text)](DockLayout& l) {
                     if (text.empty()) l.tooltips.erase(name);
                     else l.tooltips[name] = text;
                 });
             }, nb::arg("name"), nb::arg("text"),
             "What the pointer resting on a panel's tab, or on its icon on a side bar, reads, instead of the "
             "tooltip the dock was built with; \"\" gives that one back. Any thread; posted.")
        .def("add_news", [](BoundDockLayout& h, std::string name, std::string says) {
                 h.modify([name = std::move(name), says = std::move(says)](DockLayout& l) {
                     if (!std::ranges::contains(l.news, name)) l.news.push_back(name);
                     if (!says.empty()) l.news_says[name] = says;
                     forget_seen(l);
                 });
             }, nb::arg("name"), nb::arg("says") = "",
             "Marks a panel in .news, unless it is shown now. says: what the pointer resting on its tab reads "
             "until then, instead of the panel's tooltip. Any thread; posted.");

    bind_list<int>(m, "Int");
    bind_list<double>(m, "Float");
    bind_list<std::string>(m, "Str");
    bind_list<prism::ui::TonedText>(m, "Toned");
    // List<bool>/BoundList<bool> disabled — vector<bool> proxy incompatible with const T& Signal; use int list for bool data
}

static void bind_plot(nb::module_& m) {
    nb::class_<prism::text::AnsiDecoder>(m, "AnsiDecoder",
                                         "Terminal output as text and spans: SGR colours and looks, OSC 8 links; "
                                         "everything else is dropped. One per stream: a colour carries from line to line.")
        .def(nb::init<>())
        .def("line", [](prism::text::AnsiDecoder& d, const std::string& raw) { return ansi_line_to_python(d.line(raw)); },
             nb::arg("raw"),
             "One line of output as (text, spans); spans are (start, end, style) with byte offsets, "
             "or (start, end, \"link\", target). Feed it to document.append().");
    nb::class_<BoundDocument>(m, "BoundDocument", nb::dynamic_attr(), nb::is_weak_referenceable(),
                              "Bound handle for a Model's document field (prism.document()). Any "
                              "thread: reads block until the logic thread answers, edits are posted.")
        .def_prop_ro("text", &BoundDocument::text, "The whole text, lines joined by newlines.")
        .def("set_text", &BoundDocument::set_text, nb::arg("text"), nb::arg("markdown") = false,
             "Replace the text, as a file opened: no undo back to what was there. markdown=True "
             "reads it as Markdown (headings, lists, emphasis...).")
        .def("to_markdown", &BoundDocument::to_markdown, "The document written as Markdown.")
        .def("images", &BoundDocument::images,
             "The addresses of a Markdown document's images, each once, as written in it. Nothing is "
             "loaded for you: read those you trust and give them to set_image().")
        .def("set_image", &BoundDocument::set_image, nb::arg("address"), nb::arg("data") = nb::none(), nb::arg("scale") = 1.f,
             "Show this image file (its bytes) wherever the document has that address, also after a "
             "later set_text(); None shows its words again. scale=2 for one made twice as large, sharp "
             "on a dense screen. ValueError for a file that cannot be read. Any thread.")
        .def_prop_ro("language", &BoundDocument::language,
                     "The document's syntax highlighting language (\"py\", \"cpp\"...), or \"\".")
        .def("set_language", &BoundDocument::set_language, nb::arg("name"),
             "Set the syntax highlighting language; every code editor showing this document "
             "recolors. Any thread: posted to the logic thread.")
        .def("set_indent", &BoundDocument::set_indent, nb::arg("width"), nb::arg("tabs") = false,
             "How this document is indented: what Tab types in a code editor (spaces up to the next "
             "multiple of *width*, or a tab), and how far apart its tab stops are. 4 spaces at first. "
             "Any thread: posted.")
        .def_prop_ro("wrap", &BoundDocument::wrap, "What set_wrap() was given; None before.")
        .def("set_wrap", &BoundDocument::set_wrap, nb::arg("on"),
             "Whether long lines go on in the next row, in every view of this document. Until then a code "
             "editor and a log do not, a text view and a text editor do. Any thread: posted.")
        .def("set_close_pairs", &BoundDocument::set_close_pairs, nb::arg("on"),
             "Whether a code editor closes the brackets and quotes typed in this document (on at first). "
             "Any thread: posted.")
        .def("edit_lines", &BoundDocument::edit_lines, nb::arg("what"),
             "Edit the lines selected (or the caret's) in the editor showing this document that was "
             "last used, as one undo step: \"indent\", \"unindent\", \"comment\" (on or off, as the "
             "document's language writes them), \"move_up\", \"move_down\", \"duplicate\" or \"remove\". "
             "Nothing happens without an editor, or in a read-only one. Any thread: posted.")
        .def("add_carets", &BoundDocument::add_carets, nb::arg("where"),
             "Another caret in the editor last used, so that typing goes to each: \"above\" or \"below\" those "
             "there are, on the \"next_match\" of the selected text (first the word at the caret is selected) or on "
             "\"all_matches\". Escape leaves one caret. Any thread: posted.")
        .def("highlighted", &BoundDocument::highlighted, nb::arg("block"),
             "One block's spans as (start, end, style), byte offsets in the block's text; style "
             "is the highlighter's name (\"keyword\", \"comment\"...). Empty without a language.")
        .def("find_all", &BoundDocument::find_all, nb::arg("needle"), nb::arg("case_sensitive") = true,
             nb::arg("whole_word") = false, nb::arg("fuzzy") = false,
             "Byte offsets (start, end) of every match, in order. fuzzy: typo-tolerant "
             "(Bitap, up to 2 errors for 8 letters or more: \"funcion\" finds function); the other two flags are ignored.")
        .def("open_find", &BoundDocument::open_find, nb::arg("query") = nb::none(), nb::arg("replace") = false,
             "Open the find bar of the editor showing this document that was last used (else the "
             "first), searching for *query* (default: the selection, else the last query). "
             "replace: with the replace row (not in a read-only editor). Any thread: posted.")
        .def("find_step", &BoundDocument::find_step, nb::arg("direction"),
             "Go to the next (1) or previous (-1) match of the bar of the editor showing this "
             "document that was last used. A closed bar opens first, on the selection when it is within one "
             "line, else the last query. Nothing happens when no editor shows the document. Any thread: posted.")
        .def("close_find", &BoundDocument::close_find,
             "Close the find bars of every editor showing this document, and make a view shown later "
             "start without one (the query and toggles are remembered): for an app that closes the file. "
             "A view rebuilt while the document stays shown keeps its bar. Any thread: posted.")
        .def("replace_all", &BoundDocument::replace_all, nb::arg("needle"), nb::arg("with_"),
             nb::arg("case_sensitive") = true, nb::arg("whole_word") = false,
             "Replace every match, as one undo step. Returns how many.")
        .def("set_line_changes", &BoundDocument::set_line_changes, nb::arg("changes"), nb::arg("tint") = false,
             "Lines changed since a reference (a version control's last commit), drawn as bars in a "
             "code editor's gutter: (first_block, count, \"added\" | \"modified\" | \"deleted\"); a deletion "
             "has count 0 and marks the place before first_block. tint=True shades the changed lines "
             "across the text as well. Any thread: posted.")
        .def("set_line_coverage", &BoundDocument::set_line_coverage, nb::arg("covered"), nb::arg("missed"),
             "Lines (from 0) a test ran and lines none did: their numbers are coloured in a code editor's "
             "gutter, and a missed line has a stripe. Edits move them; an edited line loses its own. "
             "Any thread: posted.")
        .def_prop_ro("line_coverage", &BoundDocument::line_coverage,
                     "[(line, covered)] as set_line_coverage gave and edits left them. Read as caret is.")
        .def_prop_ro("line_changes", &BoundDocument::line_changes, "The changed lines set_line_changes gave.")
        .def_prop_ro("line_changes_tinted", &BoundDocument::line_changes_tinted,
                     "Whether set_line_changes was given tint=True. Read as caret is.")
        .def("set_phantom_lines", &BoundDocument::set_phantom_lines, nb::arg("lines"),
             nb::arg("words") = std::map<std::int64_t, std::vector<PyWord>>{},
             "Read-only rows shown above a block, outside the text (not selected or copied): "
             "[(block, kind, rows, tag)], block == the line count for after the last line, kind "
             "\"removed\" (one row per string: lines gone from the text) or \"header\" (the words of a "
             "heading row), tag an int of your choosing given back by set_phantom_click(). Edits move "
             "them like gutter marks. words, by tag: [(row, begin, end)], the bytes that changed in a "
             "removed row, shown stronger. Each call replaces all of them; an unknown kind raises "
             "ValueError. Any thread: posted.")
        .def("set_folds", &BoundDocument::set_folds, nb::arg("folds"),
             "Lines not shown: [(first, count, label)], one row with the label standing for each (empty: "
             "how many lines). A press on it opens it, as does a caret, a jump or an edit that goes "
             "in; the arrow keys go over. Ranges that meet become one. Edits move them. Each call "
             "replaces all of them. Any thread: posted.")
        .def_prop_ro("folds", &BoundDocument::folds, "The folds now: without those opened since. A read.")
        .def("set_sections", &BoundDocument::set_sections, nb::arg("sections"),
             "Lines the user can close: [(head, count, closed)], a line that stays and how many under it "
             "hide. A triangle beside the line opens and closes it. One closed before stays closed; "
             "edits move them. Each call replaces all of them. Any thread: posted.")
        .def("set_sections_by_indent", &BoundDocument::set_sections_by_indent, nb::arg("on") = true,
             "Code folding: a section under each line whose next one is further in, kept so as the "
             "text changes. Any thread: posted.")
        .def_prop_ro("sections", &BoundDocument::sections, "The sections now: [(head, count, closed)]. A read.")
        .def("close_section", &BoundDocument::close_section, nb::arg("block"),
             "Closes the innermost open section that line `block` begins or is in. Any thread: posted.")
        .def("open_section", &BoundDocument::open_section, nb::arg("block"),
             "Opens the closed section that line `block` begins, or that hides it. Any thread: posted.")
        .def("observe_sections", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_sections(cb), cb);
        }, nb::arg("callback"),
             "Call callback(sections) when sections are opened or closed, by the user or the app, with .sections as it "
             "is then: to keep which are closed.")
        .def("close_sections", &BoundDocument::close_sections, "Closes every section. Any thread: posted.")
        .def("open_sections", &BoundDocument::open_sections, "Opens every section. Any thread: posted.")
        .def("set_changed_words", &BoundDocument::set_changed_words, nb::arg("words"),
             "What changed within lines: [(block, begin, end)] in bytes, shown stronger than the tint of "
             "set_line_changes. An edited line loses its own. Each call replaces all of them. Any "
             "thread: posted.")
        .def("set_lit_lines", &BoundDocument::set_lit_lines, nb::arg("blocks"),
             "Lines the app points at (those an assembly line comes from), by their numbers from 0: shaded across in a "
             "colour of their own, moved by edits. Replaces those set before; [] for none. Any thread: posted.")
        .def_prop_ro("lit_lines", &BoundDocument::lit_lines, "The lines lit now, in order; they follow edits. A read.")
        .def("set_uses", &BoundDocument::set_uses, nb::arg("uses"),
             "The other uses of the name under the caret: [(block, begin, end)] in bytes, a wash behind them "
             "until the next edit. Each call replaces all of them. Any thread: posted.")
        .def_prop_ro("uses", &BoundDocument::uses, "The uses lit now, as set_uses gave them. A read.")
        .def("set_call_hint", &BoundDocument::set_call_hint, nb::arg("at"), nb::arg("text"),
             nb::arg("lit") = BlockByte{0, 0}, nb::arg("note") = "",
             "What a call takes, on a card above *at*, the (block, byte) of its opening bracket, in the editor that "
             "has the keyboard. *lit*: the bytes (begin, end) of *text* that are the argument typed now, drawn bold; "
             "*note* goes under it. Shown until end_call_hint() or Escape. Any thread: posted.")
        .def("end_call_hint", &BoundDocument::end_call_hint, "Takes the call hint away. Any thread: posted.")
        .def_prop_ro("call_hint", &BoundDocument::call_hint, "The text of the call hint shown, None without one.")
        .def_prop_ro("phantom_lines", &BoundDocument::phantom_lines,
                     "The phantom lines now, as set_phantom_lines gave them, after edits moved them. A read.")
        .def("set_phantom_click", &BoundDocument::set_phantom_click, nb::arg("fn"),
             "Call fn(tag, word) when a word of a header phantom line is pressed, word the clicked "
             "string. The press moves no caret and selects nothing. Logic thread, like set_gutter_click().")
        .def("undo", &BoundDocument::undo,
             "Any thread. Takes back the last edit, as Ctrl+Z in the editor; False when there is none.")
        .def("redo", &BoundDocument::redo,
             "Any thread. Makes the last undone edit again, as Ctrl+Shift+Z; False when there is none.")
        .def("break_undo_group", &BoundDocument::break_undo_group,
             "What was edited until now and what is edited next are undone apart. Without it an edit on the lines the "
             "last one changed joins its undo step, so Ctrl+Z also takes back what was typed before it. Any thread: posted.")
        .def("replace", &BoundDocument::replace, nb::arg("start"), nb::arg("end"), nb::arg("with_"),
             "Replace the range (block, byte) to (block, byte) by with_, which may hold newlines, as one "
             "undo step: a formatter's edits, or any edit list, made into one change.")
        .def("replace_each", &BoundDocument::replace_each, nb::arg("ranges"), nb::arg("with_"),
             "Replace each range ((block, byte), (block, byte)) by with_, as one undo step: a rename. "
             "Any order; each within one line, none overlapping, else ValueError and nothing changes. "
             "Returns how many.")
        .def("observe", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def_prop_ro("caret", &BoundDocument::caret,
                     "The caret of the editor showing this document, as (block, byte); with no "
                     "editor, the one the next editor opens at. Any thread: waits for the logic "
                     "thread's answer.")
        .def_prop_ro("selection", &BoundDocument::selection,
                     "The selected text's ((block, byte), (block, byte)), in document order; both "
                     "ends equal when nothing is selected. Read as caret is.")
        .def_prop_ro("selections", &BoundDocument::selections,
                     "Every selection of the editor last used, as ((block, byte), (block, byte)): where it "
                     "started, then its caret; the main one last. More than one with several carets. Read as caret is.")
        .def("set_selections", &BoundDocument::set_selections, nb::arg("ranges"),
             "Select in the editor last used, [((block, byte), (block, byte)), ...] as `selections` gives them: where "
             "each starts, then its caret; the main one last. Any thread: posted.")
        .def("set_key_handler", &BoundDocument::set_key_handler, nb::arg("handler").none(),
             "For modal editing: handler(kind, value) gets what is pressed, typed or pasted in an editor of this document "
             "before the menus, Tab and the editor: (\"key\", \"Ctrl+D\"), (\"text\", \"a\"), (\"paste\", \"...\"). True: taken, "
             "nobody else sees it. A press that types comes only as its text. The keys that move in an open completion "
             "list stay its own, and those of the find bar. None: no handler. Called on the logic thread; it must not block.")
        .def("set_caret_shape", &BoundDocument::set_caret_shape, nb::arg("shape"),
             "\"bar\" (the usual one), \"block\" or \"underline\", as wide as the character under it. Any thread: posted.")
        .def_prop_ro("visible_lines", &BoundDocument::visible_lines,
                     "The lines wholly in sight in the editor last used: (the first, how many). Read as caret is.")
        .def("scroll_to_line", &BoundDocument::scroll_to_line, nb::arg("block"), nb::arg("place") = "middle",
             "Bring a line to the \"top\", \"middle\" or \"bottom\" of the editor last used; its caret stays. Any thread: posted.")
        .def("complete", &BoundDocument::complete, nb::arg("asked") = false,
             "Open the completions at the caret, as a letter typed does; asked=True: as Ctrl+Space, even with no word there. "
             "Any thread: posted.")
        .def("set_caret", &BoundDocument::set_caret, nb::arg("block"), nb::arg("byte"),
             nb::arg("extend") = false,
             "Move the caret of every editor showing this document and scroll it into view "
             "(go-to-definition). extend=True keeps the anchor where the caret was: a selection. "
             "Any thread: posted to the logic thread.")
        .def("jump_to", &BoundDocument::jump_to, nb::arg("block"), nb::arg("byte"), nb::arg("end") = nb::none(),
             "Go to a place the user asked for (a definition, a search hit, an error): every editor "
             "showing this document brings its line to the middle, unless it is near it already, and "
             "lights it for a moment. `end`, a (block, byte): the text up to there is selected. "
             "Any thread: posted to the logic thread.")
        .def("focus", &BoundDocument::focus,
             "Give the keyboard to the editor showing this document that was last used, so that typing "
             "goes to the text: for a file just opened. Before an editor shows it, the first one takes it. "
             "Any thread: posted to the logic thread.")
        .def("observe_caret", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_caret(cb), cb);
        }, nb::arg("callback"),
             "Call callback((block, byte)) whenever this document's caret moves.")
        .def("observe_focus", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_focus(cb), cb);
        }, nb::arg("callback"),
             "Call callback() whenever the keyboard comes to an editor or a page showing this document: by a "
             "click, by Tab or by focus().")
        .def("set_marks", &BoundDocument::set_marks, nb::arg("marks"),
             "Replace the document's marks, as [(block, begin_byte, end_byte, kind, message)] "
             "with kind \"error\", \"warning\" or \"info\". Every view of the document draws "
             "them as an underline in the kind's colour plus a dot in the gutter. Any thread: "
             "posted to the logic thread.")
        .def("set_completer", &BoundDocument::set_completer, nb::arg("source"),
             "Call source(block, byte) when completion opens, returning [(label, insert, "
             "detail)]. Called on the logic thread; it must not block — call "
             "refresh_completion() when a later answer arrives.")
        .def("refresh_completion", &BoundDocument::refresh_completion,
             "Re-ask the completer for an open completion list. Any thread: posted.")
        .def("set_hover", &BoundDocument::set_hover, nb::arg("source"), nb::arg("markdown") = false,
             "Call source(block, byte) after the pointer rests on text, returning a string to "
             "show in a tooltip or None. markdown=True: the string is Markdown (a language "
             "server's docs), drawn with its headings, code and emphasis. Called on the logic "
             "thread; it must not block — call refresh_hover() when the answer arrives.")
        .def("set_gutter_hover", &BoundDocument::set_gutter_hover, nb::arg("source"),
             nb::arg("markdown") = false,
             "Call source(block) after the pointer rests on a line's number gutter (code_editor "
             "with line numbers), returning a string to show in a tooltip or None: the line's "
             "diagnostics. markdown=True: the string is Markdown. Same threading as set_hover(); "
             "refresh_hover() asks it again.")
        .def("set_gutter_click", &BoundDocument::set_gutter_click, nb::arg("fn"),
             "Call fn(block) when a line's number gutter is pressed (code_editor with line numbers): "
             "toggle a breakpoint. The press moves no caret and selects nothing. Logic thread, like "
             "set_hover().")
        .def("set_link_click", &BoundDocument::set_link_click, nb::arg("fn"),
             "Call fn(target) when a link in the text is clicked (a log_view's links, or any "
             "document with link spans): a press and release without moving. The click moves no "
             "caret. Logic thread, like set_gutter_click().")
        .def("append", &BoundDocument::append, nb::arg("lines"), nb::arg("max_lines") = 0,
             "Add lines at the end, no undo step. Each line is a str or (text, spans), a span "
             "(start, end, style) with byte offsets, or (start, end, \"link\", target); style is a "
             "name such as \"ansi_red\" (see AnsiDecoder.line). max_lines > 0 drops the oldest lines "
             "to stay within it. ValueError for an unknown style or offsets outside the text. Any "
             "thread: posted.")
        .def("spans", &BoundDocument::spans, nb::arg("block"),
             "The spans stored on one block, as (start, end, style) or (start, end, \"link\", target) "
             "with byte offsets: what append(), Markdown or rich editing put there. IndexError for a "
             "block past the end.")
        .def("clear", &BoundDocument::clear, "Empty the document, no undo step. Any thread: posted.")
        .def("set_gutter_marks", &BoundDocument::set_gutter_marks, nb::arg("marks"),
             "Replace the marks beside the line numbers, as [(block, kind)] or [(block, kind, tag)], tag an int of the app's choosing, with kind \"breakpoint\" (a filled "
             "dot), \"breakpoint-disabled\" (hollow), \"breakpoint-conditional\" (a dot with a mark "
             "inside), \"logpoint\" (a diamond) or \"bookmark\" (a ribbon left of the number, beside any other mark); another "
             "kind raises ValueError. A breakpoint hides a diagnostic's dot on its line; an edit above moves the dot with its line, and its tag with it (the tag is gone "
             "only with the dot). Any thread: posted.")
        .def("gutter_marks", &BoundDocument::gutter_marks,
             "The marks beside the line numbers now, as [(block, kind, tag)] (tag None when the app gave none): after "
             "edits moved them, not just what set_gutter_marks gave. Waits for the logic thread's answer.")
        .def("paused_line", &BoundDocument::paused_line, "The paused line, or None; follows edits.")
        .def("observe_gutter_marks", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_gutter_marks(cb), cb);
        }, nb::arg("callback"),
             "Call callback([(block, kind, tag)]) on the logic thread after an edit moved or dropped a "
             "breakpoint; not for the app's own set_gutter_marks.")
        .def("set_line_notes", &BoundDocument::set_line_notes, nb::arg("notes"),
             "Replace the notes drawn after the end of lines, as [(block, text)] or [(block, text, tone)] "
             "with tone one of normal, muted (the default), error, warning, info; an unknown tone raises "
             "ValueError: a debugger's inline values (\"x = 42\"). After the line's last row, clipped at the view's right edge; "
             "not part of the text, not selected or copied; several on one line are joined with two spaces, in the most severe of their tones. They do NOT follow edits: set them again, "
             "or [] to clear them (on every resume). Any thread: posted.")
        .def("set_paused_line", &BoundDocument::set_paused_line, nb::arg("block").none(),
             "Shade the whole line `block` and put an arrow in its gutter (the line a debugger is "
             "stopped on); every view scrolls it into view. None clears it. Any thread: posted.")
        .def("observe_follow", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundDocument&>(self).observe_follow(cb), cb);
        }, nb::arg("callback"),
             "Call callback((block, byte)) on a Ctrl+click (Cmd+click) in an editor of this "
             "document: follow the symbol there (go to its definition). The caret is already there.")
        .def("refresh_hover", &BoundDocument::refresh_hover,
             "Re-ask the hover source at the pointer. Any thread: posted.");
#ifdef PRISM_PYTHON_MARKDOWN
    m.attr("has_markdown") = true;
#else
    m.attr("has_markdown") = false;
#endif

    prism_py::bind_plot_hits(m);
    auto bound_plot = nb::class_<BoundPlot>(m, "BoundPlot", nb::dynamic_attr(), nb::is_weak_referenceable(),
                          "Bound handle for a Model's plot field. All mutation methods may "
                          "be called from any thread — each is one posted operation on the "
                          "logic thread (replace_series and the set_...() are a single post, so "
                          "concurrent calls never leave the plot mid-update); series_count/series_len "
                          "are dispatched reads that block until the logic thread answers.");
    prism_py::bind_plot_methods(bound_plot);
    auto plot_handle = nb::class_<PlotHandle>(m, "PlotHandle", nb::dynamic_attr(), nb::is_weak_referenceable(),
                           "Standalone plot (owns its state) — for quick tests and non-model "
                           "usage. Same methods and thread rules as BoundPlot.");
    plot_handle.def(nb::init<>());
    prism_py::bind_plot_methods(plot_handle);
}

static void bind_tree_table(nb::module_& m) {
    g_tree_row_type = new nb::object(
        nb::module_::import_("collections").attr("namedtuple")(
            "TreeRow",
            nb::make_tuple("label", "depth", "has_children", "expanded", "selected", "checked", "note")));
    // namedtuple() infers __module__ from the calling frame — meaningless from
    // C++; point it at the public package instead.
    nb::setattr(*g_tree_row_type, "__module__", nb::str("prism"));
    m.attr("TreeRow") = *g_tree_row_type;

    nb::class_<BoundTable>(m, "BoundTable", nb::dynamic_attr(), nb::is_weak_referenceable(),
                           "Bound handle for a Model's table over a Python object "
                           "(prism.table_field): place it with vb.table(handle).")
        .def("refresh", &BoundTable::refresh,
             "The source changed: the table reads it again. Any thread; posted to the logic thread.")
        .def_prop_rw("columns", &BoundTable::get_columns, &BoundTable::set_columns,
                     "The columns shown, by source index, left to right ([]: all). Dragging a "
                     "header rewrites it; setting it hides or reorders columns. Any thread.")
        .def_prop_rw("filter", &BoundTable::get_filter, &BoundTable::set_filter,
                     "The filter box's text (vb.table(..., filter=True)): the rows shown hold every "
                     "word of it, in some shown column, ignoring case. Setting it filters. Any thread.")
        .def_prop_rw("filter_fuzzy", &BoundTable::get_filter_fuzzy, &BoundTable::set_filter_fuzzy,
                     "Whether the filter matches letters in order (\"gw\": get_widget) instead of "
                     "substrings: the Fuzzy button's state. Any thread.")
        .def_prop_rw("sort", &BoundTable::get_sort, &BoundTable::set_sort, nb::arg("sort").none(),
                     "What the rows are sorted by: (column, descending), or None for the source's "
                     "order. A click on a header changes it; setting it sorts. Any thread.")
        .def_prop_rw("selection", &BoundTable::get_selection, &BoundTable::set_selection,
                     "The selected rows, by their row in the source, ascending. Setting it selects rows. Any thread.")
        .def("reveal", &BoundTable::reveal, nb::arg("row"),
             "Selects a row alone, by its place in the source, and scrolls to it, clearing the filter when it hides "
             "the row; past the end, does nothing. A table not shown yet does it when it is. Any thread: posted.")
        .def("observe_selection", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTable&>(self).observe_selection(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def("observe_activate", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTable&>(self).observe_activate(cb), cb);
        }, nb::arg("callback"),
           "cb(row) when a row is opened, with its row in the source: double-clicked (a cell that "
           "can be edited is edited instead), or Enter on the current row. Subscribe before the app "
           "runs. The subscription lives as long as this handle (or its Model) does.");

    nb::class_<BoundTree>(m, "BoundTree", nb::dynamic_attr(), nb::is_weak_referenceable(),
                          "Bound handle for a Model's tree field. refresh() may be called "
                          "from any thread (posted to the logic thread); rows() is a "
                          "dispatched read that blocks until the logic thread answers.")
        .def("refresh", &BoundTree::refresh,
             "Any thread; posted to the logic thread. Re-pulls rows from the tree source.")
        .def_prop_rw("filter", &BoundTree::get_filter, &BoundTree::set_filter,
                     "The filter box's text (vb.tree(..., filter=True)): the rows shown are the nodes "
                     "whose label holds every word of it, ignoring case, and the nodes holding them. "
                     "Setting it filters. Any thread.")
        .def_prop_rw("filter_fuzzy", &BoundTree::get_filter_fuzzy, &BoundTree::set_filter_fuzzy,
                     "Whether the filter matches letters in order (\"mcpp\": main.cpp) instead of "
                     "substrings: the Fuzzy button's state. Any thread.")
        .def_prop_rw("selected", &BoundTree::get_selected, &BoundTree::set_selected,
                     "The current node's id (None: none). Setting it selects that node alone. Any thread.")
        .def_prop_ro("selection", &BoundTree::selection,
                     "Every selected node's id, in the order the rows show (Ctrl/Shift-click, Shift+arrows).")
        .def("observe_selection", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTree&>(self).observe_selection(cb), cb);
        }, nb::arg("callback"), kObserveDoc)
        .def("observe_activate", [](nb::object self, nb::callable cb) {
            return keep_connection(self, nb::cast<BoundTree&>(self).observe_activate(cb), cb);
        }, nb::arg("callback"),
           "cb(node_id) when a row is opened: double-clicked, or Enter on the current row. Any "
           "thread. The subscription lives as long as this handle (or its Model) does.")
        .def("expand", &BoundTree::expand, nb::arg("node_id"),
             "Any thread; posted to the logic thread. Opens the node and the nodes above it so its "
             "children show, pulled from the source as a click pulls them. A leaf only has its "
             "ancestors opened; an unknown id does nothing (no exception). It does not scroll.")
        .def("expand_all", &BoundTree::expand_all, nb::arg("node_ids"),
             "Any thread; posted to the logic thread. expand() for many nodes at once: the rows are read "
             "again one time, not once a node. A large tree's source should have parent(nid).")
        .def("reveal", &BoundTree::reveal, nb::arg("node_id"),
             "Any thread; posted to the logic thread. Shows the node: opens the nodes above it (not the "
             "node itself), clears the filter when it hides the node, selects it alone and scrolls "
             "its row into view. An unknown id does nothing.")
        .def("collapse", &BoundTree::collapse, nb::arg("node_id"),
             "Any thread; posted to the logic thread. Closes the node; an unknown id does nothing.")
        .def("is_expanded", &BoundTree::is_expanded, nb::arg("node_id"),
             "Any thread; dispatched read. Whether the node is open (False for a node never opened).")
        .def("rows", &BoundTree::rows,
             "Any thread; dispatched read. Returns the visible rows as a list of TreeRow "
             "namedtuples (label, depth, has_children, expanded, selected).");
    nb::class_<TreeHandle>(m, "TreeHandle", nb::dynamic_attr(), nb::is_weak_referenceable(),
                           "Standalone tree controller (owns its source) — for quick tests "
                           "and non-model usage. Same thread rules as BoundTree.")
        .def(nb::init<nb::object>(), nb::arg("source"))
        .def("refresh", [](TreeHandle& h){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p](){ p->refresh(); }); },
             "Any thread; posted to the logic thread. Re-pulls rows from the tree source.")
        .def("expand", [](TreeHandle& h, prism::ui::TreeNodeId id){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p, id](){ p->expand(id); }); },
             nb::arg("node_id"),
             "Any thread; posted to the logic thread. Opens the node and the nodes above it so its "
             "children show, pulled from the source as a click pulls them. A leaf only has its "
             "ancestors opened; an unknown id does nothing (no exception). It does not scroll.")
        .def("expand_all", [](TreeHandle& h, std::vector<prism::ui::TreeNodeId> ids){
            auto* p = h.ctrl.get();
            list_op_dispatch(h.ctrl, [p, ids = std::move(ids)](){ p->expand_all(ids); });
         }, nb::arg("node_ids"),
             "Any thread; posted to the logic thread. expand() for many nodes at once: the rows are read "
             "again one time, not once a node. A large tree's source should have parent(nid).")
        .def("reveal", [](TreeHandle& h, prism::ui::TreeNodeId id){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p, id](){ p->reveal(id); }); },
             nb::arg("node_id"),
             "Any thread; posted to the logic thread. Shows the node: opens the nodes above it (not the "
             "node itself), clears the filter when it hides the node, selects it alone and scrolls "
             "its row into view. An unknown id does nothing.")
        .def("collapse", [](TreeHandle& h, prism::ui::TreeNodeId id){ auto* p=h.ctrl.get(); list_op_dispatch(h.ctrl, [p, id](){ p->collapse(id); }); },
             nb::arg("node_id"),
             "Any thread; posted to the logic thread. Closes the node; an unknown id does nothing.")
        .def("is_expanded", [](TreeHandle& h, prism::ui::TreeNodeId id){
            auto* p = h.ctrl.get();
            return dispatch_sync_read<bool>([p, id](){ return p->is_expanded(id); });
         }, nb::arg("node_id"),
             "Any thread; dispatched read. Whether the node is open (False for a node never opened).")
        .def("rows", [](TreeHandle& h){
            auto* p = h.ctrl.get();
            auto snapshot = dispatch_sync_read<std::vector<prism::ui::TreeRow>>([p](){ return snapshot_tree_rows(p); });
            return tree_rows_to_pylist(snapshot);
         },
         "Any thread; dispatched read. Returns the visible rows as a list of TreeRow "
         "namedtuples (label, depth, has_children, expanded, selected).");
}

static void bind_diagram(nb::module_& m) {
    nb::class_<PyDiagram>(m, "Diagram", nb::is_weak_referenceable(), nb::type_slots(py_diagram_type_slots),
                          "A read-only board of cards and the links between them (a call graph, a class "
                          "diagram), shown with vb.diagram(d). Every method works from any thread: writes are "
                          "posted to the logic thread, reads wait for it. Card ids are ints; an unknown id "
                          "in link() or tidy() is ignored.")
        .def(nb::init<>())
        .def("add", &PyDiagram::add, nb::arg("title") = "", nb::arg("subtitle") = "", nb::arg("family") = "",
             nb::arg("at") = std::pair{0.f, 0.f}, nb::arg("tooltip") = "",
             nb::arg("lines") = std::vector<std::string>{}, nb::arg("group") = 0u, nb::arg("emphasis") = "normal",
             nb::arg("shape") = "card",
             "Adds a card and returns its id. family picks the header colour; at is where it starts "
             "(cards stack at (0, 0) until tidy() when it is not given); lines are labels under the "
             "subtitle; group is an add_group() id (0: none); emphasis is \"normal\", \"flagged\" or "
             "\"muted\"; shape is \"card\", \"decision\" (a question: its sides point outwards), \"store\" (a "
             "cylinder's rim) or \"terminal\" (round ends, where something starts or stops). An unknown "
             "emphasis or shape raises ValueError.")
        .def("connect", &PyDiagram::connect, nb::arg("from_"), nb::arg("to"), nb::arg("label") = "",
             nb::arg("style") = "solid", nb::arg("head") = "arrow", nb::arg("emphasis") = "normal", nb::arg("span") = 1,
             nb::arg("both_ways") = false, nb::arg("from_group") = 0u, nb::arg("to_group") = 0u,
             "A link from_ to to, returning its id (0 for an unknown card). Unlike link(), repeating "
             "a pair makes another link. style: \"solid\", \"dashed\", \"thick\", \"hidden\" (not drawn: only tidy() counts it); head: \"arrow\", "
             "\"triangle\", \"diamond\", \"open_diamond\", \"none\", \"open\" (a message nobody waits for), \"cross\" (one that is "
             "lost); emphasis: \"normal\", \"flagged\", \"muted\"; span: tidy() puts to at least that many ranks after from_; "
             "both_ways: a head at each end; from_group, to_group: the link leaves, or enters, the frame of that add_group(), "
             "which holds the card. An unknown string raises ValueError.")
        .def("links_between", &PyDiagram::links_between, nb::arg("from_"), nb::arg("to"),
             "The ids of the links from_ to to, made by connect() or link(), in the order made.")
        .def("set_card_emphasis", &PyDiagram::set_card_emphasis, nb::arg("card"), nb::arg("emphasis"),
             "\"normal\", \"flagged\" or \"muted\"; an unknown card is ignored.")
        .def("set_link_emphasis", &PyDiagram::set_link_emphasis, nb::arg("link"), nb::arg("emphasis"),
             "\"normal\", \"flagged\" or \"muted\"; an unknown link is ignored.")
        .def("add_group", &PyDiagram::add_group, nb::arg("title"), nb::arg("parent") = 0u, nb::arg("direction") = nb::none(),
             "A titled frame around the cards added with group=its id; parent nests it in another "
             "group (0: top level); direction, as set_direction()'s, is the way tidy() lays out what is "
             "inside (None: as around it). Returns its id.")
        .def("set_dependencies", &PyDiagram::set_dependencies, nb::arg("on"),
             "For a map of what uses what: tidy() cuts circles at their lightest links, so what everything uses goes "
             "last; a link others imply is faint, one that closes a circle is in the error colour.")
        .def("set_legend", &PyDiagram::set_legend, nb::arg("links") = PyDiagram::Texts{}, nb::arg("families") = PyDiagram::Texts{},
             "What the colours mean, in the board's lower left corner and in png() and svg(): links is "
             "[(emphasis, text), ...], families [(family, text), ...]. Only what the diagram shows is listed.")
        .def("set_direction", &PyDiagram::set_direction, nb::arg("direction"),
             "\"left_to_right\" (default) or \"top_to_bottom\": the way tidy() lays the cards out.")
        .def("set_sequence", [](PyDiagram& d, bool on) { d.post([on](prism::nodes::Diagram& g) { g.set_sequence(on); }); },
             nb::arg("on") = true,
             "A sequence diagram: the cards are its heads, in the order added, a lifeline under each; "
             "the links of connect(), a card's to itself too, are its messages, one row each in "
             "that order. note(), open_frame() and section() go between them.")
        .def("note", &PyDiagram::note, nb::arg("text"), nb::arg("from_"), nb::arg("to") = nb::none(), nb::arg("side") = "over",
             "In a sequence diagram, a note over the lifelines from_ to to (None: from_ alone), or at "
             "its \"left\" or \"right\". A line end starts a new line. An unknown side raises ValueError.")
        .def("open_frame", [](PyDiagram& d, std::string title) { d.post([title = std::move(title)](prism::nodes::Diagram& g) { g.open_frame(title); }); },
             nb::arg("title"), "In a sequence diagram, a frame round the steps until close_frame(): a loop, say. It may hold others.")
        .def("section", [](PyDiagram& d, std::string title) { d.post([title = std::move(title)](prism::nodes::Diagram& g) { g.add_section(title); }); },
             nb::arg("title"), "Cuts the innermost open frame in two: an alternative's \"else\".")
        .def("close_frame", [](PyDiagram& d) { d.post([](prism::nodes::Diagram& g) { g.close_frame(); }); }, "Ends the innermost open frame.")
        .def("selected_card", &PyDiagram::selected_card,
             "The id of the card last clicked, None when there is none (a click on the background or "
             "on a link clears it).")
        .def("selected_link", &PyDiagram::selected_link,
             "The id of the link last clicked, None when there is none.")
        .def("link", [](PyDiagram& d, prism::nodes::CardId from, prism::nodes::CardId to, int weight) {
                 d.post([from, to, weight](prism::nodes::Diagram& g) { g.link(from, to, weight); });
             }, nb::arg("from_"), nb::arg("to"), nb::arg("weight") = 1,
             "from_ calls, uses or extends to: a wire from the right of from_ to the left of to, "
             "drawn thicker as weight grows. Repeating a pair sets its weight (one wire, not "
             "two); a weight under 1 is 1. A self-link is kept, not drawn.")
        .def("weight", &PyDiagram::weight, nb::arg("from_"), nb::arg("to"),
             "The weight of the link from_ to to, 0 when there is none (or it runs the other way).")
        .def("clear", [](PyDiagram& d) { d.post([](prism::nodes::Diagram& g) { g.clear(); }); },
             "Removes every card and link.")
        .def("cards", &PyDiagram::cards, "The ids of the cards, in the order they were added.")
        .def("position", &PyDiagram::position, nb::arg("card"),
             "(x, y) of the card now, hand moves and tidy included. IndexError for an unknown id.")
        .def("tidy", [](PyDiagram& d, std::map<prism::nodes::CardId, int> pinned) {
                 d.post([pinned = std::move(pinned)](prism::nodes::Diagram& g) { g.tidy(pinned); });
             }, nb::arg("pinned") = std::map<prism::nodes::CardId, int>{},
             "Glides the cards to a layered drawing. pinned maps a card id to a column: that card "
             "keeps the column relative to the others, so its callers land to its left.")
        .def("fit", [](PyDiagram& d) { d.post([](prism::nodes::Diagram& g) { g.request_fit(); }); },
             "Zooms and pans to show every card, at the next layout.")
        .def("png", &PyDiagram::png, nb::arg("max_side") = 1600,
             "The whole diagram as a PNG file's bytes, drawn without a window: as small as it fits, "
             "each side at most max_side pixels. It uses the diagram's own zoom and pan, so draw one "
             "that no window shows. Latin letters only.")
        .def("svg", &PyDiagram::svg, nb::kw_only(), nb::arg("light") = false,
             "The whole diagram as an SVG file's text, the cards where they are now, in the dark or the "
             "light look. One that a window shows does not move.")
        .def("on_click", &PyDiagram::on_click, nb::arg("callback"),
             "callback(card_id) when a card is clicked. Called on the logic thread with the GIL; an "
             "exception goes to prism.on_error. Replaces the earlier callback; it lives as long as "
             "the board showing the diagram does, even when no Python reference to d is left. It "
             "may rebuild the diagram or set another callback.")
        .def("on_activate", &PyDiagram::on_activate, nb::arg("callback"),
             "callback(card_id) when a card is double-clicked or Enter is pressed on the selected card.")
        .def("on_link_click", &PyDiagram::on_link_click, nb::arg("callback"),
             "callback(link_id) when a link is clicked; it becomes selected_link(). Same threading and "
             "lifetime as on_click.");
}

static void bind_family_color(nb::module_& m) {
    m.def("set_family_color", [](std::string name, const std::string& dark, std::optional<std::string> light) {
              const auto parse = [](const std::string& hex) {
                  const auto c = prism::ui::color_detail::parse_hex(hex);
                  if (!c) throw nb::value_error("set_family_color: expected \"#RRGGBB\"");
                  return *c;
              };
              const auto on_dark = parse(dark);
              prism::ui::set_family_color(std::move(name), on_dark, light ? parse(*light) : on_dark);
          }, nb::arg("name"), nb::arg("dark"), nb::arg("light") = nb::none(),
          "Colours the cards and node headers of a family, by name: dark and light are \"#RRGGBB\" for "
          "the dark and the light look (light defaults to dark). Applies to every board, now and later; "
          "a family never set keeps the default grey. Any thread.");
}

static void bind_view(nb::module_& m) {
    nb::class_<ViewBuilder>(m, "ViewBuilder",
                            "Passed to Model.view(self, vb); each call appends a widget to "
                            "the view being built. All methods run on the logic thread "
                            "during view (re)builds.")
        .def("popup", [](ViewBuilder& vb, nb::object h, nb::callable content){
                if (!nb::isinstance<BoundPopup>(h)) throw nb::type_error("ViewBuilder.popup: needs a prism.popup() handle");
                auto& b = nb::cast<BoundPopup&>(h);
                if (!b.field) throw nb::value_error("ViewBuilder.popup: handle is not bound to a Model");
                // Runs now (to learn the placed fields) and on each opening, on the logic thread:
                // take the GIL; PyHolder releases the callable safely from any thread.
                auto holder = std::make_shared<PyHolder>(content);
                vb.popup(*b.field, [holder](ViewBuilder& inner) {
                    nb::gil_scoped_acquire gil;
                    try { holder->obj(nb::cast(&inner, nb::rv_policy::reference)); }
                    catch (...) { report_python_callback_error(); }
                });
            }, nb::arg("handle"), nb::arg("content"),
             "A popup holding the widgets content(vb) places; built each time it opens.")
        .def("widget", [](ViewBuilder& vb, nb::object h, nb::object enabled, nb::object drag,
                          nb::object drop, nb::object accepts, nb::object visible) {
                auto place = [&] {
                    if (drag.is_none() && drop.is_none()) return py_widget_dispatch(vb, h);
                    vb.with_drag(py_drag_role(drag, drop, accepts), [&] { py_widget_dispatch(vb, h); });
                };
                auto place_enabled = [&] {
                    if (enabled.is_none()) place();
                    else py_enabled_if(vb, enabled, place);
                };
                if (visible.is_none()) place_enabled();
                else py_visible_if(vb, visible, place_enabled);
            }, nb::arg("handle"), nb::arg("enabled") = nb::none(), nb::arg("drag") = nb::none(),
             nb::arg("drop") = nb::none(), nb::arg("accepts") = nb::none(), nb::arg("visible") = nb::none(),
             "Add the widget for a bound scalar/shared/derived/slider/checkbox/list handle. "
             "enabled: a bool field, derived bool or checkbox; while false the widget is greyed out "
             "and takes no input. visible: the same kinds; while false the widget is out of the layout "
             "(no space, no input). drag: a callable giving the Python object a drag from this "
             "widget carries (None: nothing to drag). drop: callable(value, x, y) for objects "
             "dropped here, of type accepts (a type or tuple of types; any object if None).")
        .def("table", [](ViewBuilder& vb, nb::object h, nb::object sort_column, bool descending, bool filter, bool fuzzy,
                        std::optional<std::size_t> stretch) {
                if (!nb::isinstance<BoundTable>(h)) throw nb::type_error("ViewBuilder.table: needs a prism.table_field() handle");
                auto* s = nb::cast<BoundTable&>(h).slot;
                if (!s) throw nb::value_error("ViewBuilder.table: handle is not bound to a Model");
                if (!sort_column.is_none() && !std::exchange(s->sort_seeded, true))
                    s->sort.set(prism::ui::SortSpec{nb::cast<std::size_t>(sort_column), descending});
                auto t = s->place(vb);
                if (stretch) std::move(t).stretch(*stretch);
                if (fuzzy && !std::exchange(s->fuzzy_seeded, true)) s->filter_fuzzy.set(true);
                if (filter) std::move(t).filter(s->filter).fuzzy(s->filter_fuzzy);
            }, nb::arg("handle"), nb::arg("sort_column") = nb::none(), nb::arg("descending") = false,
             nb::arg("filter") = false, nb::arg("fuzzy") = false, nb::arg("stretch") = nb::none(),
             "A table over the handle's Python source; sorted by sort_column if given (the user can "
             "click a header to sort too). filter: a box above the header; the rows shown hold every "
             "word typed there (the handle's filter holds the text). fuzzy: the filter's Fuzzy button "
             "starts on (letters in order instead of substrings; the handle's filter_fuzzy).")
        .def("tabs", [](ViewBuilder& vb, nb::object h, nb::list pages) {
                if (!nb::isinstance<BoundTabs>(h)) throw nb::type_error("ViewBuilder.tabs: needs a prism.tabs() handle");
                std::vector<std::pair<std::string, std::shared_ptr<PyHolder>>> built;
                for (auto item : pages) {
                    auto t = nb::cast<nb::tuple>(item);
                    if (t.size() != 2) throw nb::type_error("ViewBuilder.tabs: each page is (title, fn)");
                    built.push_back({nb::cast<std::string>(t[0]), std::make_shared<PyHolder>(nb::borrow<nb::object>(t[1]))});
                }
                vb.tabs(*nb::cast<BoundTabs&>(h).field, [&] {
                    for (auto& [title, holder] : built)
                        // Built on the logic thread when the page is shown: take the GIL there.
                        vb.tab(title, [holder](ViewBuilder& inner) {
                            nb::gil_scoped_acquire gil;
                            try { holder->obj(nb::cast(&inner, nb::rv_policy::reference)); }
                            catch (...) { report_python_callback_error(); }
                        });
                });
            }, nb::arg("handle"), nb::arg("pages"),
             "Tabs: pages, a list of (title, fn) where fn(vb) places the page's widgets; the handle's "
             ".value is the selected page.")
        .def("dialog", [](ViewBuilder& vb, nb::object h, nb::object content) {
                if (!nb::isinstance<BoundDialog>(h)) throw nb::type_error("ViewBuilder.dialog: needs a prism.dialog() handle");
                auto& d = *nb::cast<BoundDialog&>(h).field;
                if (content.is_none()) return vb.dialog(d);
                auto holder = std::make_shared<PyHolder>(std::move(content));
                vb.dialog(d, [holder](ViewBuilder& inner) {
                    nb::gil_scoped_acquire gil;
                    try { holder->obj(nb::cast(&inner, nb::rv_policy::reference)); }
                    catch (...) { report_python_callback_error(); }
                });
            }, nb::arg("handle"), nb::arg("content") = nb::none(),
             "A modal dialog, shown when the handle's .open is True; content(vb), if given, places a "
             "form between its message and its buttons.")
        .def("section", [](ViewBuilder& vb, nb::object h, nb::object content) {
                if (!nb::isinstance<BoundExpander>(h)) throw nb::type_error("ViewBuilder.section: needs a prism.expander() handle");
                auto holder = std::make_shared<PyHolder>(std::move(content));
                // Built on the logic thread when the section opens: take the GIL there.
                vb.section(*nb::cast<BoundExpander&>(h).field, [holder](ViewBuilder& inner) {
                    nb::gil_scoped_acquire gil;
                    try { holder->obj(nb::cast(&inner, nb::rv_policy::reference)); }
                    catch (...) { report_python_callback_error(); }
                });
            }, nb::arg("handle"), nb::arg("content"),
             "A section the user folds and unfolds: the handle's header, then content(vb), built only "
             "while it is open.")
        .def("dock", [](ViewBuilder& vb, nb::object h, nb::list panels, nb::object documents, nb::object document,
                        nb::object title, nb::object tooltip, nb::object start, nb::object current, nb::object tab_menu,
                        nb::object on_tab_menu) {
                if (!nb::isinstance<BoundDockLayout>(h))
                    throw nb::type_error("ViewBuilder.dock: needs a prism.dock_layout() handle");
                std::vector<ViewBuilder::DockPanel> built;
                for (auto item : panels) built.push_back(py_dock_panel(item));
                auto& layout = *nb::cast<BoundDockLayout&>(h).field;
                auto menu = py_dock_tab_menu(std::move(tab_menu), std::move(on_tab_menu));
                if (documents.is_none()) return vb.dock(layout, std::move(built), ViewBuilder::DockDocuments{}, std::move(menu));
                vb.dock(layout, std::move(built), py_dock_documents(documents, document, title, tooltip, start, current), std::move(menu));
            }, nb::arg("handle"), nb::arg("panels"), nb::kw_only(), nb::arg("documents") = nb::none(),
             nb::arg("document") = nb::none(), nb::arg("title") = nb::none(), nb::arg("tooltip") = nb::none(), nb::arg("start") = nb::none(),
             nb::arg("current") = nb::none(), nb::arg("tab_menu") = nb::none(), nb::arg("on_tab_menu") = nb::none(),
             "A dock: panels, a list of (name, title, fn) where fn(vb) places the panel's widgets "
             "((name, title, fn, icon) puts a glyph before its title on a side bar), arranged as the layout handle says. The user drags tabs to move panels. documents: a "
             "list_field() of names, each a closable panel built by document(vb, name), titled "
             "title(name) (the name if None); closing one removes its name. start: (name, title, fn), "
             "shown in their place while none is open. current: a field(\"\") the dock sets to the "
             "document used last; set it to show one. A new document joins the current one's group. "
             "tab_menu(name) gives the app's items for a tab's right-click menu (strings, \"-\" a "
             "separator), after its Close and Close others; on_tab_menu(name, item) hears the pick.")
        .def("context_menu", [](ViewBuilder& vb, nb::object h) {
                if (!nb::isinstance<BoundContextMenu>(h))
                    throw nb::type_error("ViewBuilder.context_menu: needs a prism.context_menu() handle");
                vb.context_menu(*nb::cast<BoundContextMenu&>(h).field);
            }, nb::arg("handle"),
             "A right click anywhere in the current container opens this menu at the pointer.")
        .def("enabled_if", [](ViewBuilder& vb, nb::object flag, nb::callable fn) {
                py_enabled_if(vb, flag, [&] { fn(); });
            }, nb::arg("flag"), nb::arg("fn"),
             "Everything fn() places is greyed out and takes no input while flag (a bool field, "
             "derived bool or checkbox) is false.")
        .def("shortcuts", [](ViewBuilder& vb, nb::object keys, nb::callable fn) {
                vb.shortcuts(python_key_actions(std::move(keys)), [&] { fn(); });
            }, nb::arg("keys"), nb::arg("fn"),
             "What fn() places has shortcuts of its own: `keys`, a dict of keys (\"Delete\", \"Ctrl+D\", "
             "\"Ctrl+K Ctrl+C\") to functions, run on the logic thread while the focus is in it, before the ones of "
             "a part around it and of the window's menus and buttons. A function returning the dict "
             "instead is asked at each key press, for keys the user can change. A text field keeps the "
             "keys it types and edits with.")
        .def("visible_if", [](ViewBuilder& vb, nb::object flag, nb::callable fn) {
                py_visible_if(vb, flag, [&] { fn(); });
            }, nb::arg("flag"), nb::arg("fn"),
             "Everything fn() places is out of the layout while flag (a bool field, derived bool "
             "or checkbox) is false: no space, no paint, no input, no focus.")
        .def("list", [](ViewBuilder& vb, nb::object h, bool reorderable, bool selectable, bool follow_tail){
                py_list_dispatch(vb, h, reorderable, selectable, follow_tail);
             },
             nb::arg("handle"), nb::arg("reorderable") = false, nb::arg("selectable") = false,
             nb::arg("follow_tail") = false,
             "Add a list widget for a bound list handle (list_field()). reorderable: the user "
             "can drag rows to another place. selectable: a click or the arrow keys select a row, "
             "read and set through handle.selected (None: no row). follow_tail: rows appended while "
             "the last row shows scroll to the new last row, as in a terminal; scrolling up "
             "stops that until the user scrolls back down.")
        .def("document_tabs", [](ViewBuilder& vb, nb::object files, nb::object shown, nb::object build,
                                 bool closable, bool reorderable) {
                py_document_tabs_dispatch(vb, files, shown, build, closable, reorderable);
            }, nb::arg("files"), nb::arg("shown"), nb::arg("build"),
             nb::arg("closable") = true, nb::arg("reorderable") = true,
             "An editor area as a tab strip: one tab per item of `files` (a list_field() of file "
             "names), the shown tab's page placed by build(vb, name). The shown handle's .value is "
             "the shown item. closable: each tab has a close button (and a middle click) that "
             "removes its item from the list; reorderable: a tab dragged along the bar moves its "
             "item there. Items added or removed show or hide a tab; the selection stays on its item.")
        .def("text_editor", [](ViewBuilder& vb, nb::object h, bool rich, bool read_only, int rows, bool fuzzy, bool grows) {
                auto handle = vb.text_editor(as_document(h, "ViewBuilder.text_editor").bound(),
                                             {.read_only = read_only, .rich = rich});
                if (fuzzy) std::move(handle).find(fuzzy_find_options());
                set_height(std::move(handle), rows, grows);
            }, nb::arg("handle"), nb::arg("rich") = false, nb::arg("read_only") = false, nb::arg("rows") = 0,
             nb::arg("fuzzy") = false, nb::arg("grows") = false,
             "Edit a document field (prism.document()): a caret, selection, undo, the mouse. rich: "
             "Ctrl+B/I/E style the selection, \"# \" or \"- \" at a line's start makes a heading or a "
             "list item. rows: so many lines tall (inside a scroll area); 0 fills the space. grows: as tall as "
             "its text, in a scroll area, which follows the caret. Ctrl+F "
             "opens a find bar (Ctrl+H adds the replace row); fuzzy=True starts its fuzzy toggle on.")
        .def("code_editor", [](ViewBuilder& vb, nb::object h, std::string language, int rows, nb::object preview,
                               nb::object preview_shown, bool read_only, bool fuzzy, bool minimap, bool grows) {
                auto& doc = as_document(h, "ViewBuilder.code_editor").bound();
                if (!preview.is_none()) {
                    if (read_only) throw nb::value_error("code_editor(): read_only cannot be combined with preview");
                    if (!minimap) throw nb::value_error("code_editor(): minimap cannot be combined with preview");
                    if (fuzzy) throw nb::value_error("code_editor(): fuzzy cannot be combined with preview");
                    // Run on each build of the preview, on the logic thread; PyHolder releases the
                    // callable safely from any thread.
                    auto holder = std::make_shared<PyHolder>(nb::cast<nb::callable>(preview));
                    auto build = [holder](ViewBuilder& p) {
                        nb::gil_scoped_acquire gil;
                        try { holder->obj(nb::cast(&p, nb::rv_policy::reference)); }
                        catch (...) { report_python_callback_error(); }
                    };
                    if (nb::isinstance<BoundField<bool>>(preview_shown))
                        vb.previewed_editor(doc, language, *nb::cast<BoundField<bool>&>(preview_shown).field, build);
                    else
                        vb.previewed_editor(doc, language, nb::cast<bool>(preview_shown), build);
                    return;
                }
                auto handle = vb.code_editor(doc, language, read_only);
                if (!minimap) std::move(handle).minimap(false);
                if (fuzzy) std::move(handle).find(fuzzy_find_options());
                set_height(std::move(handle), rows, grows);
            }, nb::arg("handle"), nb::arg("language") = "", nb::arg("rows") = 0, nb::arg("preview") = nb::none(),
             nb::arg("preview_shown") = true, nb::arg("read_only") = false, nb::arg("fuzzy") = false,
             nb::arg("minimap") = true, nb::arg("grows") = false,
             "Edit a document field as code: line numbers, the language's colors (\"python\", "
             "\"cpp\", \"sql\", \"json\", \"toml\", \"shell\"), Tab to indent, matching brackets. "
             "preview: preview(vb) builds a preview of the text beside the editor, in a split (a "
             "Markdown rendering, a graph); a Preview button in the editor's corner shows or hides it. "
             "preview_shown: a bool field (prism.field(True)) holding whether it shows, or where it "
             "starts. In the preview, vb.text_view(h, follow_editor=True) scrolls along with the editor. "
             "read_only: nothing edits (typing, paste, cut, delete); the caret, selection, copy, find, "
             "scrolling and gutter clicks work. Not with a preview (ValueError). Ctrl+F opens a find "
             "bar (Ctrl+H adds the replace row; F3, Alt+C case, Alt+W whole word, Alt+Z fuzzy); "
             "fuzzy=True starts its fuzzy toggle on (ValueError with a preview). minimap: the whole text "
             "small on the right (False with a preview: ValueError).")
        .def("scroll", [](ViewBuilder& vb, nb::callable fn) { vb.scroll([&] { fn(); }); }, nb::arg("fn"),
             "What fn() places, as tall as it needs to be, in an area that scrolls: a long form, or a page of "
             "editors with grows=True.")
        .def("each", [](ViewBuilder& vb, nb::object keys, nb::callable build) {
                 if (!nb::isinstance<BoundList<std::string>>(keys))
                     throw nb::type_error("ViewBuilder.each: needs a list_field() handle of names (str)");
                 auto holder = std::make_shared<PyHolder>(std::move(build));
                 vb.each(*nb::cast<BoundList<std::string>&>(keys).list, [holder](ViewBuilder& part, const std::string& key) {
                     nb::gil_scoped_acquire gil;
                     try { holder->obj(nb::cast(&part, nb::rv_policy::reference), nb::cast(key)); }
                     catch (...) { report_python_callback_error(); }
                 });
             }, nb::arg("keys"), nb::arg("build"),
             "A part for each name in keys (a list_field()), one above another in their order: build(vb, name) places "
             "it. As the list changes, a part whose name stays keeps its widgets, their state and the keyboard. No "
             "name twice.")
        .def("text_view", [](ViewBuilder& vb, nb::object h, int rows, bool follow_editor, bool follow_tail, bool grows) {
                auto handle = vb.text_view(as_document(h, "ViewBuilder.text_view").bound(),
                                           {.follow_tail = follow_tail});
                set_height(std::move(handle), rows, grows);
                if (follow_editor) {
                    if (!handle.previewed) throw nb::value_error("text_view(follow_editor=True): only in a code_editor's preview");
                    std::move(handle).follow_editor();
                }
            }, nb::arg("handle"), nb::arg("rows") = 0, nb::arg("follow_editor") = false,
             nb::arg("follow_tail") = false, nb::arg("grows") = false,
             "Show a document field, read-only: only the lines in sight are laid out. follow_editor: "
             "in a code_editor's preview, scroll to the block made from the editor's top line "
             "(by the blocks' source lines, which a Markdown document has). follow_tail: text added "
             "while the bottom shows keeps it in sight, as in a chat; scrolling up stops that until "
             "the user scrolls back down.")
        .def("log_view", [](ViewBuilder& vb, nb::object h, int rows, bool fuzzy, bool grows) {
                auto handle = vb.log_view(as_document(h, "ViewBuilder.log_view").bound());
                if (fuzzy) std::move(handle).find(fuzzy_find_options());
                set_height(std::move(handle), rows, grows);
            }, nb::arg("handle"), nb::arg("rows") = 0, nb::arg("fuzzy") = false, nb::arg("grows") = false,
             "Show a document as a log: read-only, mono, one line per row, no wrapping, following "
             "the end while you look at the end. Ctrl+F opens a find bar (matches, F3, Alt+C case, "
             "Alt+W whole word, Alt+Z fuzzy); fuzzy=True starts its fuzzy toggle on. Feed it with "
             "append(); links call set_link_click().")
        .def("terminal", [](ViewBuilder& vb, nb::object h) {
#ifdef PRISM_PYTHON_TERMINAL
                vb.block(as_terminal(h, "ViewBuilder.terminal").term());
#else
                throw nb::value_error("ViewBuilder.terminal: this build has no prism-terminal");
#endif
            }, nb::arg("handle"),
             "Show a terminal field, filling the space it is given. While it has the focus it gets every key, "
             "Tab, Escape and Ctrl+C included, but Ctrl+Shift+C and Ctrl+Shift+V (copy, paste) and the "
             "terminal's app_keys. Show it in one place at a time: its grid has one size.")
        .def("diagram", [](ViewBuilder& vb, nb::object h, std::optional<float> height) {
                if (!nb::isinstance<PyDiagram>(h)) throw nb::type_error("ViewBuilder.diagram: needs a prism.Diagram");
                auto board = vb.diagram(nb::cast<PyDiagram&>(h).shared_diagram());
                if (height) board.min_size(prism::core::Height{*height});
            }, nb::arg("diagram"), nb::arg("height") = nb::none(),
             "Show a prism.Diagram: cards and links, with pan, zoom and fit. The board keeps the "
             "diagram alive. height: in a scroll area, where there is no space to fill.")
        .def("canvas", [](ViewBuilder& vb, nb::object h){ py_canvas_dispatch(vb, h); }, nb::arg("handle"),
             "Add a canvas widget for a bound plot handle (plot_field()).")
        .def("tree", [](ViewBuilder& vb, nb::object h, bool detail, bool filter, bool fuzzy){ py_tree_dispatch(vb, h, detail, filter, fuzzy); },
             nb::arg("handle"), nb::arg("detail") = true, nb::arg("filter") = false, nb::arg("fuzzy") = false,
             "Add a tree widget for a bound tree handle (tree_field()). ``detail=False`` shows the rows "
             "only, without the panel describing the selected row. ``filter=True``: a box above the "
             "rows; they show the nodes whose label holds every word typed there, and the nodes "
             "holding them (the handle's filter holds the text). ``fuzzy=True``: the Fuzzy button starts on "
             "(letters in order instead of substrings).")
        .def("hstack", [](ViewBuilder& vb, nb::args args){
            // hstack(handle1, handle2, ...) -> Row container with those widgets
            // single callable arg -> container with callable body (for lambda capturing vb)
            if (args.size() == 1 && nb::isinstance<nb::callable>(args[0])) {
                auto fn = nb::cast<nb::callable>(args[0]);
                vb.hstack([&]{ fn(); });
                return;
            }
            vb.hstack([&]{
                for (auto a : args) py_widget_dispatch(vb, nb::cast<nb::object>(a));
            });
        }, "Row container. hstack(h1, h2, ...) places those handles' widgets side by side; "
           "hstack(fn) with a single callable runs fn() inside the row's scope instead — "
           "for a lambda capturing vb that mixes in further vb.* calls.")
        .def("menu_bar", [](ViewBuilder& vb, nb::callable fn) { vb.menu_bar([&] { fn(); }); }, nb::arg("fn"),
             "The window's menus, side by side. On macOS they show in the system's menu bar instead "
             "and take no room in the window; shortcuts and callbacks work the same.")
        .def("toolbar", [](ViewBuilder& vb, nb::callable fn) { vb.toolbar([&] { fn(); }); }, nb::arg("fn"),
             "A row of tools across the window (buttons, toggles), on the window's chrome colour.")
        .def("spacer", [](ViewBuilder& vb) { vb.spacer(); },
             "Elastic space: takes all the room left in the row or column, pushing what comes "
             "after it to the edge (a hstack's right side).")
        .def("status_bar", [](ViewBuilder& vb, nb::callable fn) { vb.status_bar([&] { fn(); }); }, nb::arg("fn"),
             "A row of short status texts, usually last in the window.")
        .def("group", [](ViewBuilder& vb, std::string title, nb::callable fn) { vb.group(std::move(title), [&] { fn(); }); },
             nb::arg("title"), nb::arg("fn"), "Widgets that belong together, outlined, under a title.")
        .def("vstack", [](ViewBuilder& vb, nb::args args){
            if (args.size() == 1 && nb::isinstance<nb::callable>(args[0])) {
                auto fn = nb::cast<nb::callable>(args[0]);
                vb.vstack([&]{ fn(); });
                return;
            }
            vb.vstack([&]{
                for (auto a : args) py_widget_dispatch(vb, nb::cast<nb::object>(a));
            });
        }, "Column container — same dual calling convention as hstack(): vstack(h1, h2, ...) "
           "stacks the handles' widgets vertically, vstack(fn) runs fn() in the column's scope.")
        .def("measured", [](ViewBuilder& vb, nb::callable on_width, nb::callable fn) {
                auto tell = [holder = std::make_shared<PyHolder>(std::move(on_width))](float width) {
                    nb::gil_scoped_acquire gil;
                    try { holder->obj(static_cast<int>(width)); }
                    catch (...) { report_python_callback_error(); }
                };
                vb.measured(std::move(tell), [&] { fn(); });
            }, nb::arg("on_width"), nb::arg("fn"),
             "A column holding what fn places, whose width on_width(points) is told: with the first frame, then when "
             "it has changed, once a frame at most. For a layout that depends on the room there is: set a field there "
             "and place the parts with vb.visible_if(); the next frame shows it.")
        .def("split", [](ViewBuilder& vb, nb::list panes, std::vector<float> sizes, nb::object on_resize, bool vertical) {
                if (!sizes.empty() && (sizes.size() != nb::len(panes) || std::ranges::any_of(sizes, [](float s) { return !(s > 0.f); })))
                    throw nb::value_error("ViewBuilder.split: sizes needs one number above 0 per pane");
                std::function<void(const std::vector<float>&)> changed;
                if (!on_resize.is_none())
                    changed = [holder = std::make_shared<PyHolder>(std::move(on_resize))](const std::vector<float>& now) {
                        nb::gil_scoped_acquire gil;
                        try { holder->obj(now); }
                        catch (...) { report_python_callback_error(); }
                    };
                const auto place = [&] {
                    vb.remember_split(std::move(sizes), std::move(changed));
                    bool first = true;
                    for (auto pane : panes) {
                        if (!std::exchange(first, false)) vb.handle();
                        const bool may_hide = nb::isinstance<nb::tuple>(pane);
                        const auto fn = may_hide ? nb::cast<nb::callable>(pane[1]) : nb::cast<nb::callable>(pane);
                        const auto part = [&] { vb.vstack([&] { fn(); }); };
                        if (may_hide) py_visible_if(vb, pane[0], part);
                        else part();
                    }
                };
                if (vertical) vb.vstack(place);
                else vb.hstack(place);
            }, nb::arg("panes"), nb::arg("sizes") = std::vector<float>{}, nb::arg("on_resize") = nb::none(),
             nb::arg("vertical") = false,
             "Parts side by side (vertical: one above the other) with a bar between them the user drags. "
             "panes: a function per part, placing its widgets, or (flag, function) for a part that is there "
             "while flag is true. sizes: the share of each at first, any "
             "numbers above 0 ([1, 3] or [20, 60]). on_resize(sizes): the user moved a bar; give them "
             "back as sizes to reopen the same.")
         .def("form", [](ViewBuilder& vb, nb::callable fn) { vb.form([&] { fn(); }); }, nb::arg("fn"),
              "A column of form rows (form_row): every label is as wide as the widest one, so the "
              "fields beside them start at the same x; a field taller than its label pushes only "
              "its row down.")
         .def("form_row", [](ViewBuilder& vb, std::string label, nb::object h) {
             vb.form_row(std::move(label), [&] { py_widget_dispatch(vb, h); });
         }, nb::arg("label"), nb::arg("handle"),
              "A form row: the label, then the handle's widget beside it.");
}

static void bind_model(nb::module_& m) {
    nb::class_<PyModel>(m, "Model", nb::type_slots(pymodel_type_slots))
        .def(nb::init<>())
        .def("_set_view_callback", &PyModel::set_view_callback, nb::arg("callback"))
        .def("_set_tooltip_internal", &PyModel::set_tooltip, nb::arg("handle"), nb::arg("text"))
        // Single internal allocator set — deduped (public add_* was duplicate dead code)
        .def("_add_int_internal", [](PyModel& self, int v){
                auto [owner, p] = self.add_int_slot(v);
                BoundField<int> h; h.owner = std::move(owner); h.field = p; return h;
            }, nb::arg("value")=0)
        .def("_add_float_internal", [](PyModel& self, double v){
                auto [owner, p] = self.add_float_slot(v);
                BoundField<double> h; h.owner = std::move(owner); h.field = p; return h;
            }, nb::arg("value")=0.0)
        .def("_add_str_internal", [](PyModel& self, std::string v){
                auto [owner, p] = self.add_str_slot(std::move(v));
                BoundField<std::string> h; h.owner = std::move(owner); h.field = p; return h;
            }, nb::arg("value")="")
        .def("_add_bool_internal", [](PyModel& self, bool v){
                auto [owner, p] = self.add_bool_slot(v);
                BoundField<bool> h; h.owner = std::move(owner); h.field = p; return h;
            }, nb::arg("value")=false)
        .def("_add_slider_internal", [](PyModel& self, double v, double mn, double mx, std::string orientation, double step,
                                         std::string label, std::string unit){
                bool vertical;
                if (orientation == "horizontal") vertical = false;
                else if (orientation == "vertical") vertical = true;
                else throw nb::value_error(("slider(): orientation must be 'horizontal' or 'vertical', got '" + orientation + "'").c_str());
                auto alloc = self.add_slider_slot(v, mn, mx, vertical, step, std::move(label), std::move(unit));
                BoundSliderValue h; h.owner = std::move(alloc.owner); h.field_h = alloc.field_h; h.field_v = alloc.field_v; return h;
            }, nb::arg("value")=0.0, nb::arg("min")=0.0, nb::arg("max")=1.0, nb::arg("orientation")="horizontal",
               nb::arg("step")=0.0, nb::arg("label")="", nb::arg("unit")="")
        .def("_add_checkbox_internal", [](PyModel& self, bool v, std::string label){
                auto [owner, p] = self.add_checkbox_slot(v, label);
                BoundCheckboxValue h; h.owner = std::move(owner); h.field = p; h.label = std::move(label); return h;
            }, nb::arg("value")=false, nb::arg("label")="")
        .def("_add_expander_internal", [](PyModel& self, std::string title, bool open){
                auto [owner, p] = self.add_widget_slot(Expander{.title = std::move(title), .open = open});
                return make_bound_expander(std::move(owner), p);
            }, nb::arg("title"), nb::arg("open"))
        .def("_add_link_internal", [](PyModel& self, std::string text, std::string url){
                auto [owner, p] = self.add_widget_slot(Link{.text = std::move(text), .url = std::move(url)});
                return make_bound_link(std::move(owner), p);
            }, nb::arg("text"), nb::arg("url"))
        .def("_add_color_internal", [](PyModel& self, std::string hex){
                auto c = prism::ui::color_detail::parse_hex(hex);
                if (!c) throw nb::value_error("color: expected \"#RRGGBB\"");
                auto [owner, p] = self.add_widget_slot(*c);
                return make_bound_color(std::move(owner), p);
            }, nb::arg("hex"))
        .def("_add_date_internal", [](PyModel& self, std::string iso){
                auto d = prism::ui::date_detail::parse_iso(iso);
                if (!d) throw nb::value_error("date: expected a real \"YYYY-MM-DD\"");
                auto [owner, p] = self.add_widget_slot(*d);
                return make_bound_date(std::move(owner), p);
            }, nb::arg("iso"))
        .def("_add_time_internal", [](PyModel& self, std::string text){
                auto t = prism::ui::time_detail::parse(text);
                if (!t) throw nb::value_error("time_of_day: expected \"HH:MM\"");
                auto [owner, p] = self.add_widget_slot(*t);
                return make_bound_time(std::move(owner), p);
            }, nb::arg("text"))
        .def("_add_picture_internal", [](PyModel& self, std::optional<std::string> path,
                                         std::optional<std::pair<float, float>> size, std::string description){
                Picture pic{.description = std::move(description)};
                if (size) pic.size = Size{Width{size->first}, Height{size->second}};
                if (path) pic.image = picture_image(*path, pic.size);
                auto [owner, p] = self.add_widget_slot(std::move(pic));
                return make_bound_picture(std::move(owner), p);
            }, nb::arg("path").none(), nb::arg("size").none(), nb::arg("description"))
        .def("_add_choice_internal", [](PyModel& self, std::optional<std::string> v, std::vector<std::string> options,
                                        std::string placeholder){
                Choice c{.options = std::move(options), .placeholder = std::move(placeholder)};
                c.selected = option_index(c.options, v);
                auto [owner, p] = self.add_widget_slot(std::move(c));
                return make_bound_choice(std::move(owner), p);
            }, nb::arg("value").none(), nb::arg("options"), nb::arg("placeholder"))
        .def("_add_radio_internal", [](PyModel& self, std::string v, std::vector<std::string> options){
                auto it = std::ranges::find(options, v);
                if (it == options.end()) throw nb::value_error(("radio(): '" + v + "' is not one of the options").c_str());
                RadioGroup g{.selected = static_cast<std::size_t>(it - options.begin()), .options = std::move(options)};
                auto [owner, p] = self.add_widget_slot(std::move(g));
                return make_bound_radio(std::move(owner), p);
            }, nb::arg("value"), nb::arg("options"))
        .def("_add_spinbox_int_internal", [](PyModel& self, std::int64_t v, std::int64_t mn, std::int64_t mx, std::int64_t step){
                auto [owner, p] = self.add_widget_slot(SpinBox<std::int64_t>{.value = v, .min = mn, .max = mx, .step = step});
                return make_bound_spinbox<std::int64_t>(std::move(owner), p);
            }, nb::arg("value"), nb::arg("min"), nb::arg("max"), nb::arg("step"))
        .def("_add_spinbox_float_internal", [](PyModel& self, double v, double mn, double mx, double step){
                auto [owner, p] = self.add_widget_slot(SpinBox<double>{.value = v, .min = mn, .max = mx, .step = step});
                return make_bound_spinbox<double>(std::move(owner), p);
            }, nb::arg("value"), nb::arg("min"), nb::arg("max"), nb::arg("step"))
        .def("_add_progress_internal", [](PyModel& self, double v, double mn, double mx, std::string label, bool busy){
                auto [owner, p] = self.add_widget_slot(ProgressBar{.value = v, .min = mn, .max = mx, .label = std::move(label), .busy = busy});
                return make_bound_progress(std::move(owner), p);
            }, nb::arg("value"), nb::arg("min"), nb::arg("max"), nb::arg("label"), nb::arg("busy") = false)
        .def("_add_button_internal", [](PyModel& self, std::string text, std::optional<std::string> icon, std::string keys,
                                        std::optional<bool> checked, bool primary){
                std::shared_ptr<const prism::render::Image> img;
                if (icon) {
                    auto loaded = prism::render::load_image(*icon, Size{Width{16}, Height{16}});
                    if (!loaded) throw nb::value_error(("button icon: " + loaded.error()).c_str());
                    img = *loaded;
                }
                prism::ui::Shortcut shortcut{};
                if (!keys.empty()) {
                    auto s = prism::ui::parse_shortcut(keys);
                    if (!s) throw nb::value_error(("button \"" + text + "\": unknown shortcut \"" + keys + "\"").c_str());
                    shortcut = *s;
                }
                auto [owner, p] = self.add_widget_slot(Button{.text = std::move(text), .click_count = 0, .icon = std::move(img),
                                                              .primary = primary, .shortcut = shortcut, .checked = checked});
                return make_bound_button(std::move(owner), p);
            }, nb::arg("text"), nb::arg("icon") = nb::none(), nb::arg("shortcut") = "",
               nb::arg("checked") = nb::none(), nb::arg("primary") = true)
        .def("_add_combobox_internal", [](PyModel& self, std::string v, std::vector<std::string> options, std::string placeholder){
                auto [owner, p] = self.add_widget_slot(ComboBox{.value = std::move(v), .placeholder = std::move(placeholder),
                                                                .max_length = 0, .options = std::move(options)});
                return make_bound_combobox(std::move(owner), p);
            }, nb::arg("value"), nb::arg("options"), nb::arg("placeholder"))
        .def("_add_menu_internal", [](PyModel& self, std::string title, std::vector<nb::dict> items){
                auto [owner, p] = self.add_widget_slot(Menu{.title = std::move(title), .items = py_menu_items(items)});
                return make_bound_menu(std::move(owner), p);
            }, nb::arg("title"), nb::arg("items"))
        .def("_add_context_menu_internal", [](PyModel& self, std::vector<nb::dict> items){
                auto [owner, p] = self.add_widget_slot(ContextMenu{.items = py_menu_items(items)});
                return make_bound_menu(std::move(owner), p);
            }, nb::arg("items"))
        .def("_add_label_internal", [](PyModel& self, std::string text, bool heading, bool wrap){
                auto [owner, p] = self.add_widget_slot(Label<std::string>{.value = std::move(text), .heading = heading,
                                                                          .wrap = wrap});
                return make_bound_text<BoundLabel>(std::move(owner), p);
            }, nb::arg("text"), nb::arg("heading"), nb::arg("wrap") = false)
        .def("_add_text_area_internal", [](PyModel& self, std::string text, std::size_t rows, bool read_only,
                                           std::string placeholder, std::size_t max_rows, bool mono){
                auto [owner, p] = self.add_widget_slot(TextArea<std::string>{
                    .value = std::move(text), .placeholder = std::move(placeholder), .rows = rows,
                    .read_only = read_only, .font = mono ? FontRole::Mono : FontRole::Ui, .max_rows = max_rows});
                return make_bound_text<BoundTextArea>(std::move(owner), p);
            }, nb::arg("text"), nb::arg("rows"), nb::arg("read_only"), nb::arg("placeholder"),
               nb::arg("max_rows"), nb::arg("mono"))
        .def("_add_text_field_internal", [](PyModel& self, std::string text, std::string placeholder,
                                            std::size_t max_length) {
                auto [owner, p] = self.add_widget_slot(TextField<std::string>{
                    .value = std::move(text), .placeholder = std::move(placeholder), .max_length = max_length});
                return make_bound_text<BoundTextField>(std::move(owner), p);
            }, nb::arg("text"), nb::arg("placeholder"), nb::arg("max_length"))
        .def("_add_password_internal", [](PyModel& self, std::string text, std::string placeholder,
                                          std::size_t max_length) {
                auto [owner, p] = self.add_widget_slot(Password<std::string>{
                    .value = std::move(text), .placeholder = std::move(placeholder), .max_length = max_length});
                return make_bound_text<BoundPassword>(std::move(owner), p);
            }, nb::arg("text"), nb::arg("placeholder"), nb::arg("max_length"))
        .def("_add_tabs_internal", [](PyModel& self, std::int64_t selected){
                auto [owner, p] = self.add_widget_slot(TabBar<>{.selected = static_cast<std::size_t>(selected)});
                BoundTabs h;
                h.owner = std::move(owner);
                h.field = p;
                h.read = [](const TabBar<>& t) { return static_cast<std::int64_t>(t.selected); };
                h.write = [](TabBar<>& t, const std::int64_t& v) { t.selected = static_cast<std::size_t>(std::max<std::int64_t>(0, v)); };
                return h;
            }, nb::arg("selected"))
        .def("_add_dialog_internal", [](PyModel& self, std::string title, std::string message, std::vector<std::string> buttons){
                auto [owner, p] = self.add_widget_slot(Dialog{.title = std::move(title), .message = std::move(message),
                                                              .buttons = std::move(buttons)});
                BoundDialog h;
                h.owner = std::move(owner);
                h.field = p;
                h.read = [](const Dialog& d) { return d.open; };
                h.write = [](Dialog& d, const bool& v) {
                    if (v && !d.open) d.chosen.reset();   // a new question: no answer yet
                    d.open = v;
                };
                return h;
            }, nb::arg("title"), nb::arg("message"), nb::arg("buttons"))
        .def("_add_dock_layout_internal", [](PyModel& self, nb::handle value){
                auto [owner, p] = self.add_widget_slot(DockLayout{dock_from_py(value)});
                BoundDockLayout h;
                h.owner = std::move(owner);
                h.field = p;
                h.read = [](const DockLayout& l) { return l; };
                h.write = [](DockLayout& l, const DockLayout& v) { l = v; };
                return h;
            }, nb::arg("value"))
        .def("_add_popup_internal", [](PyModel& self, bool modal, float width){
                auto [owner, p] = self.add_widget_slot(Popup{.open = false, .modal = modal, .min_width = Width{width}});
                return make_bound_popup(std::move(owner), p);
            }, nb::arg("modal"), nb::arg("width"))
        // Shared internal allocators
        .def("_add_shared_int_internal", [](PyModel& self, int v){
                auto [owner, p] = self.add_shared_int_slot(v);
                BoundShared<int> h; h.owner = std::move(owner); h.shared = p; return h;
            }, nb::arg("value")=0)
        .def("_add_shared_float_internal", [](PyModel& self, double v){
                auto [owner, p] = self.add_shared_float_slot(v);
                BoundShared<double> h; h.owner = std::move(owner); h.shared = p; return h;
            }, nb::arg("value")=0.0)
        .def("_add_shared_str_internal", [](PyModel& self, std::string v){
                auto [owner, p] = self.add_shared_str_slot(std::move(v));
                BoundShared<std::string> h; h.owner = std::move(owner); h.shared = p; return h;
            }, nb::arg("value")="")
        .def("_add_shared_bool_internal", [](PyModel& self, bool v){
                auto [owner, p] = self.add_shared_bool_slot(v);
                BoundShared<bool> h; h.owner = std::move(owner); h.shared = p; return h;
            }, nb::arg("value")=false)
        .def("_add_channel_int_internal", [](PyModel& self){
                auto [owner, p] = self.add_channel_int_slot();
                BoundChannel<int> h; h.owner = std::move(owner); h.channel = p; return h;
            })
        .def("_add_channel_float_internal", [](PyModel& self){
                auto [owner, p] = self.add_channel_float_slot();
                BoundChannel<double> h; h.owner = std::move(owner); h.channel = p; return h;
            })
        .def("_add_channel_str_internal", [](PyModel& self){
                auto [owner, p] = self.add_channel_str_slot();
                BoundChannel<std::string> h; h.owner = std::move(owner); h.channel = p; return h;
            })
        .def("_add_channel_bool_internal", [](PyModel& self){
                auto [owner, p] = self.add_channel_bool_slot();
                BoundChannel<bool> h; h.owner = std::move(owner); h.channel = p; return h;
            })
        .def("_add_derived_int_internal", [](PyModel& self, nb::object fn, std::string name, nb::args deps){
                std::vector<nb::object> v; v.reserve(deps.size());
                for (size_t i=0;i<deps.size();++i) v.push_back(nb::cast<nb::object>(deps[i]));
                auto [owner, p] = self.add_derived_slot_vec<int>(fn, v, name);
                BoundDerived<int> h; h.owner = std::move(owner); h.derived = p; return h;
            })
        .def("_add_derived_float_internal", [](PyModel& self, nb::object fn, std::string name, nb::args deps){
                std::vector<nb::object> v; v.reserve(deps.size());
                for (size_t i=0;i<deps.size();++i) v.push_back(nb::cast<nb::object>(deps[i]));
                auto [owner, p] = self.add_derived_slot_vec<double>(fn, v, name);
                BoundDerived<double> h; h.owner = std::move(owner); h.derived = p; return h;
            })
        .def("_add_derived_str_internal", [](PyModel& self, nb::object fn, std::string name, nb::args deps){
                std::vector<nb::object> v; v.reserve(deps.size());
                for (size_t i=0;i<deps.size();++i) v.push_back(nb::cast<nb::object>(deps[i]));
                auto [owner, p] = self.add_derived_slot_vec<std::string>(fn, v, name);
                BoundDerived<std::string> h; h.owner = std::move(owner); h.derived = p; return h;
            })
        .def("_add_derived_bool_internal", [](PyModel& self, nb::object fn, std::string name, nb::args deps){
                std::vector<nb::object> v; v.reserve(deps.size());
                for (size_t i=0;i<deps.size();++i) v.push_back(nb::cast<nb::object>(deps[i]));
                auto [owner, p] = self.add_derived_slot_vec<bool>(fn, v, name);
                BoundDerived<bool> h; h.owner = std::move(owner); h.derived = p; return h;
            })
        .def("_add_list_int_internal", [](PyModel& self, nb::list py){
                std::vector<int> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(nb::cast<int>(h));
                auto [owner, p] = self.add_list_int_slot(std::move(vec));
                BoundList<int> h; h.selected = &static_cast<SlotList<int>&>(*owner).selected; h.owner = std::move(owner); h.list = p; return h;
            }, nb::arg("values") = nb::list())
        .def("_add_list_float_internal", [](PyModel& self, nb::list py){
                std::vector<double> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(nb::cast<double>(h));
                auto [owner, p] = self.add_list_float_slot(std::move(vec));
                BoundList<double> h; h.selected = &static_cast<SlotList<double>&>(*owner).selected; h.owner = std::move(owner); h.list = p; return h;
            }, nb::arg("values") = nb::list())
        .def("_add_list_str_internal", [](PyModel& self, nb::list py){
                std::vector<std::string> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(nb::cast<std::string>(h));
                auto [owner, p] = self.add_list_str_slot(std::move(vec));
                BoundList<std::string> h; h.selected = &static_cast<SlotList<std::string>&>(*owner).selected; h.owner = std::move(owner); h.list = p; return h;
            }, nb::arg("values") = nb::list())
        .def("_add_list_toned_internal", [](PyModel& self, nb::list py){
                std::vector<prism::ui::TonedText> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(prism_py::toned_row(h));
                auto [owner, p] = self.add_list_toned_slot(std::move(vec));
                BoundList<prism::ui::TonedText> h; h.selected = &static_cast<SlotList<prism::ui::TonedText>&>(*owner).selected; h.owner = std::move(owner); h.list = p; return h;
            }, nb::arg("values") = nb::list())
        .def("_add_document_internal", [](PyModel& self, std::string text, bool markdown) {
                auto [owner, p] = self.add_document_slot(document_from(text, markdown));
                BoundDocument h; h.owner = std::move(owner); h.doc = p; return h;
            }, nb::arg("text") = "", nb::arg("markdown") = false)
        // A document opened at run time (a file in an editor): its own undo, shown by whichever
        // page of a document_tabs() strip names it.
        .def("new_document", [](PyModel& self, std::string text, bool markdown) {
                auto [owner, p] = self.add_document_slot(document_from(text, markdown));
                BoundDocument h; h.owner = std::move(owner); h.doc = p; return h;
            }, nb::arg("text") = "", nb::arg("markdown") = false,
             "A new document in this model, with its own undo, for a file opened at run time; show "
             "it with vb.code_editor(...) or as one page of vb.document_tabs(...). Any thread.")
        .def("new_terminal", [](PyModel& self, std::size_t scrollback, float font_size, std::vector<std::string> app_keys) {
#ifdef PRISM_PYTHON_TERMINAL
                prism::term::TerminalOptions options{.scrollback_lines = scrollback, .font_size = font_size, .app_keys = app_keys_of(app_keys)};
                return BoundTerminal{self.add_terminal_slot(std::move(options))};
#else
                throw nb::value_error("terminal: this build has no prism-terminal");
#endif
            }, nb::arg("scrollback") = 10'000, nb::arg("font_size") = 13.f, nb::arg("app_keys") = std::vector<std::string>{"Ctrl+Shift+P", "Ctrl+`"},
             "A new terminal in this model, for one opened at run time; prism.terminal() for its options. Any thread.")
        .def("_add_plot_internal", [](PyModel& self){
                auto [owner, p] = self.add_plot_slot();
                BoundPlot h; h.owner = std::move(owner); h.plot = p; return h;
            })
        .def("_add_table_internal", [](PyModel& self, nb::object py_obj){
                auto [owner, p] = self.add_table_slot(std::move(py_obj));
                BoundTable h; h.owner = std::move(owner); h.slot = p; return h;
            }, nb::arg("source"))
        .def("_add_tree_internal", [](PyModel& self, nb::object py_obj){
                auto [owner, p] = self.add_tree_slot(py_obj);
                BoundTree h; h.owner = std::move(owner); h.ctrl = p; return h;
            }, nb::arg("source"))
        .def("_release_py_refs_internal", [](PyModel& self){ self.release_py_refs(); });
}

static void bind_app(nb::module_& m) {
    m.def("_txn_begin", [](){
        txn_marks.push_back(txn_queue.size());
        ++txn_depth;
    });
    m.def("_txn_commit", [](){
        if (txn_depth == 0) return;
        if (--txn_depth == 0) {
            txn_marks.clear();
            txn_flush_batch();
        } else {
            txn_marks.pop_back();
        }
    });
    m.def("_txn_abort", [](){
        if (txn_depth == 0) return;
        size_t mark = txn_marks.empty() ? 0 : txn_marks.back();
        txn_queue.resize(mark);
        txn_marks.pop_back();
        if (--txn_depth == 0) {
            txn_marks.clear();
            txn_queue.clear();
            txn_queue.shrink_to_fit();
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

    m.def("run", [](PyModel& model, std::string title, std::string ui_font, std::string mono_font, std::string symbols_font){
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
        auto& window = backend.create_window(cfg);
        auto setup = [](AppContext& ctx){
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
    }, nb::arg("model"), nb::arg("title")="PRISM App", nb::arg("ui_font")="", nb::arg("mono_font")="", nb::arg("symbols_font")="");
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

static void bind_terminals(nb::module_& m) {
#ifdef PRISM_PYTHON_TERMINAL
    bind_terminal(m);
    m.attr("has_terminal") = true;
#else
    m.attr("has_terminal") = false;
#endif
}

static void bind_syntax(nb::module_& m) {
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
    bind_family_color(m);
    bind_view(m);
    bind_model(m);
    bind_app(m);
}
