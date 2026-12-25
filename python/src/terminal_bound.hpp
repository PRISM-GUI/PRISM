#pragma once
// prism.terminal(): a term::Terminal as a model field. Its functions run on the logic thread, as a
// document's do; feed() is for any thread.
#ifdef PRISM_PYTHON_TERMINAL

#include "common.hpp"
#include "runtime.hpp"
#include "bound_handles.hpp"

#include <prism/core/enum_names.hpp>
#include <prism/terminal/terminal.hpp>

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

// The Python functions a terminal calls, one per event.
enum class TerminalEvent : std::size_t { input, resize, exit, title, status, bell, copy, risky_paste, link, count };

struct SlotTerminal : SlotBase {
    prism::term::Terminal term;
    std::array<nb::object, static_cast<std::size_t>(TerminalEvent::count)> called;
    std::array<prism::core::Connection, 2> watched;

    explicit SlotTerminal(prism::term::TerminalOptions options) : term{std::move(options)} {
        term.on_exit([this](int code) { call(TerminalEvent::exit, code); });
        term.on_bell([this] { call(TerminalEvent::bell); });
        term.on_copy([this](const std::string& text) { call(TerminalEvent::copy, text); });
        term.on_link([this](const std::string& link) { return call(TerminalEvent::link, link); });
        watched[0] = term.title.on_change().connect([this](const std::string& title) { call(TerminalEvent::title, title); });
        watched[1] = term.status.on_change().connect([this](const prism::term::ProgramStatus& s) {
            call(TerminalEvent::status, std::string{prism::core::enum_label<prism::term::ProgramStatus::State>(prism::core::enum_index(s.state))},
                 s.title, s.message);
        });
    }
    ~SlotTerminal() override {
        {
            std::optional<nb::gil_scoped_release> released;   // its threads may be on their way to the logic thread
            if (holds_gil()) released.emplace();
            term.stop();
        }
        for (auto& fn : called) release_py_object_guarded(fn);
    }

    // Whether the function answered something true.
    template <typename... Args>
    bool call(TerminalEvent event, Args&&... args) {
        if (!Py_IsInitialized()) return false;
        nb::gil_scoped_acquire gil;
        const nb::object fn = called[static_cast<std::size_t>(event)];
        if (!fn.is_valid() || fn.is_none()) return false;
        try {
            return PyObject_IsTrue(nb::object(fn(std::forward<Args>(args)...)).ptr()) == 1;
        } catch (...) {
            report_python_callback_error();
            return false;
        }
    }
    void build(ViewBuilder& vb) override { vb.block(term); }
    void traverse(visitproc visit, void* arg) override {
        for (auto& fn : called)
            if (PyObject* o = fn.ptr()) visit(o, arg);
    }
    void clear() override {
        for (auto& fn : called) fn.reset();
    }
};

[[noreturn]] inline void raise_os_error(std::error_code why, const std::string& name) {
#ifdef _WIN32
    if (why.category() == std::system_category()) {   // one of Windows' own numbers
        PyErr_SetExcFromWindowsErrWithFilename(PyExc_OSError, why.value(), name.c_str());
        throw nb::python_error();
    }
#endif
    const auto known = why.default_error_condition();   // given, not left in errno: a debug build on Windows has its own
    PyErr_SetObject(PyExc_OSError, nb::make_tuple(known.value(), known.message(), name).ptr());
    throw nb::python_error();
}

struct BoundTerminal {
    std::shared_ptr<SlotTerminal> owner;

    [[nodiscard]] prism::term::Terminal& term() const { return owner->term; }

    void feed(nb::bytes data) const {
        const std::string_view bytes{data.c_str(), data.size()};   // `data` is held by the caller
        nb::gil_scoped_release released;
        term().feed(bytes);
        if (!g_has_handle.load(std::memory_order_acquire)) term().read();   // no app to read it later
    }
    // The function for an event: the slot calls whatever stands there then.
    void listen(TerminalEvent event, nb::object fn) const {
        owner->called[static_cast<std::size_t>(event)] = fn;
        const bool wanted = !fn.is_none();
        auto slot = owner;
        // These three change what the terminal does when somebody listens.
        if (event == TerminalEvent::input)
            post([slot, wanted] {
                slot->term.on_input(!wanted ? std::function<void(std::string_view)>{} : [s = slot.get()](std::string_view b) {
                    if (!Py_IsInitialized()) return;
                    nb::gil_scoped_acquire gil;
                    s->call(TerminalEvent::input, nb::bytes(b.data(), b.size()));
                });
            });
        if (event == TerminalEvent::resize)
            post([slot, wanted] {
                slot->term.on_resize(!wanted ? std::function<void(prism::term::GridSize)>{}
                                             : [s = slot.get()](prism::term::GridSize g) { s->call(TerminalEvent::resize, g.columns, g.rows); });
            });
        if (event == TerminalEvent::risky_paste)
            post([slot, wanted] {
                slot->term.on_risky_paste(!wanted ? std::function<void(const std::string&)>{}
                                                  : [s = slot.get()](const std::string& t) { s->call(TerminalEvent::risky_paste, t); });
            });
    }
    void run(std::vector<std::string> command, std::string folder, std::map<std::string, std::string> environment) const {
        auto slot = owner;
        const std::string name = command.empty() ? "" : command.front();
        const prism::term::Program program{std::move(command), std::filesystem::path{std::u8string{folder.begin(), folder.end()}}, std::move(environment)};
        const auto failed = dispatch_sync_read<std::error_code>([slot, program] {
            const auto ran = slot->term.run(program);
            return ran ? std::error_code{} : ran.error();
        });
        if (failed) raise_os_error(failed, name);
    }
    void post(std::function<void()> fn) const { list_op_dispatch(owner, std::move(fn)); }
    template <typename T, typename F>
    [[nodiscard]] T read(F f) const {
        return dispatch_sync_read<T>([slot = owner, f] { return static_cast<T>(f(slot->term)); });
    }
};

inline BoundTerminal& as_terminal(nb::object h, const char* what) {
    if (!nb::isinstance<BoundTerminal>(h))
        throw nb::type_error((std::string(what) + ": expected a terminal field (prism.terminal())").c_str());
    return nb::cast<BoundTerminal&>(h);
}

inline std::vector<prism::input::KeyPress> app_keys_of(const std::vector<std::string>& names) {
    std::vector<prism::input::KeyPress> keys;
    for (const auto& name : names) {
        const auto parsed = prism::ui::parse_shortcut(name);
        if (!parsed) throw nb::value_error(("app_keys: not a shortcut: \"" + name + "\"").c_str());
        keys.push_back({parsed->key, parsed->mods});
    }
    return keys;
}

inline void bind_terminal(nb::module_& m) {
    using prism::term::Terminal;
    auto c = nb::class_<BoundTerminal>(m, "BoundTerminal", "A terminal: see prism.terminal().");
    c.def("feed", &BoundTerminal::feed, nb::arg("data"),
          "Show what a program printed, as raw bytes; an escape code may be split between calls. Any thread. "
          "When more than a megabyte waits to be read, the caller waits too, a second at most.")
        .def("run", &BoundTerminal::run, nb::arg("command"), nb::arg("cwd") = "", nb::arg("env") = std::map<std::string, std::string>{},
             "Run a program of this computer here, [\"bash\"] say, in place of the one that ran before: it gets "
             "the keys and the size itself. cwd: where it starts, the app's own folder if empty; env: added to "
             "the app's environment. OSError when it cannot start. On Windows it needs Windows 10 1809; a batch "
             "file is run by cmd.exe, its arguments quoted so that they start no other command.")
        .def("stop", [](BoundTerminal& t) { (void)t.read<bool>([](Terminal& term) { term.stop(); return true; }); },
             "Hang up on the program run() started, as closing a terminal's window does. on_exit is not called.")
        .def("send", [](BoundTerminal& t, nb::bytes b) { t.post([s = t.owner, text = std::string(b.c_str(), b.size())] { s->term.send(text); }); },
             nb::arg("data"), "Send bytes to the program, as if typed.")
        .def("paste", [](BoundTerminal& t, std::string text) { t.post([s = t.owner, text] { s->term.paste(text); }); }, nb::arg("text"),
             "Send text to the program as a paste, without asking on_risky_paste.")
        .def("clear", [](BoundTerminal& t) { t.post([s = t.owner] { s->term.clear(); }); }, "Empty the scrollback and the screen.")
        .def("set_app_keys", [](BoundTerminal& t, const std::vector<std::string>& app_keys) {
                 t.post([s = t.owner, keys = app_keys_of(app_keys)] { s->term.set_app_keys(keys); });
             }, nb::arg("app_keys"), "The keys left to the app from now on, in place of those it was made with. Any thread: posted.")
        .def("focus", [](BoundTerminal& t) { t.post([s = t.owner] { s->term.focus(); }); }, "Give it the keyboard.")
        .def("open_find", [](BoundTerminal& t) { t.post([s = t.owner] { s->term.open_find(); }); },
             "Open the find bar, as Ctrl+Shift+F does (Cmd+F on a Mac).")
        .def_prop_ro("text", [](BoundTerminal& t) { return t.read<std::string>([](Terminal& term) { return term.text(); }); },
                     "The scrollback and the screen, as text. Any thread: waits for the logic thread's answer.")
        .def_prop_ro("selected_text", [](BoundTerminal& t) { return t.read<std::string>([](Terminal& term) { return term.selected_text(); }); })
        .def_prop_ro("title", [](BoundTerminal& t) { return t.read<std::string>([](Terminal& term) { return term.title.get(); }); },
                     "The title the program set, or \"\".")
        .def_prop_ro("size", [](BoundTerminal& t) {
                return t.read<std::pair<int, int>>([](Terminal& term) { return std::pair<int, int>{term.size().columns, term.size().rows}; });
            }, "(columns, rows)")
        .def_prop_ro("running", [](BoundTerminal& t) { return t.read<bool>([](Terminal& term) { return term.running(); }); },
                     "Whether the program run() started still runs.")
        .def_prop_ro("busy", [](BoundTerminal& t) { return t.read<bool>([](Terminal& term) { return term.busy(); }); },
                     "Whether the shell run() started is running a command.");
    const auto on = [&](const char* name, TerminalEvent event, const char* doc) {
        c.def(name, [event](BoundTerminal& t, nb::object fn) { t.listen(event, std::move(fn)); }, nb::arg("fn").none(), doc);
    };
    on("on_input", TerminalEvent::input, "Call fn(data) with the bytes to send to the program: keys, pastes, the mouse, and the "
       "terminal's own answers. Not for a program run() started, which gets them itself. Logic thread, as every fn below; None to stop.");
    on("on_resize", TerminalEvent::resize, "Call fn(columns, rows) each time the size changes. Not for a program run() started.");
    on("on_exit", TerminalEvent::exit, "Call fn(code) when the program run() started has ended and all it printed was read; 128 plus "
       "the signal's number if one ended it.");
    on("on_title", TerminalEvent::title, "Call fn(title) when the program sets the title.");
    on("on_status", TerminalEvent::status, "Call fn(state, title, message) when the program says what it is doing (OSC 7501, as "
       "coding agents do): \"idle\", \"working\", \"done\", \"blocked\", \"error\" or \"none\".");
    on("on_bell", TerminalEvent::bell, "Call fn() when the program rings the bell.");
    on("on_copy", TerminalEvent::copy, "Call fn(text) after the program set the clipboard.");
    on("on_risky_paste", TerminalEvent::risky_paste, "Call fn(text) in place of a paste that would run several lines at once: ask, "
       "then paste(text). Without it such a paste goes through.");
    on("on_link", TerminalEvent::link, "Call fn(target) on Ctrl+click (Cmd on a Mac): the link a program put there, else the word up to "
       "a blank (a file name, say). When it answers False, a web address opens in the browser, as without it.");
}

#endif
