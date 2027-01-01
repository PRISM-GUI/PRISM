// The handles of a Model's fields: text, choices, sliders, dialogs, menus, docks, lists.
#include "bindings.hpp"

#include <prism/ui/text_history.hpp>

#include <nanobind/stl/map.h>

#include <map>

// Whether `callback`, which the handle holds, took the key.
bool took_key(const WeakValue& callback, const prism::input::KeyPress& kp) {
    if (!Py_IsInitialized()) return false;
    nb::gil_scoped_acquire acq;
    try {
        const nb::object said = callback(std::string(prism::ui::text_key_name(kp)));
        return !said.is_none() && nb::cast<bool>(said);
    } catch (...) {
        report_python_callback_error();
        return false;
    }
}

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
        auto conn = prism::ui::on_text_key(h.field, [wc = WeakValue(cb)](const prism::input::KeyPress& kp) { return took_key(wc, kp); });
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(key_name) -> bool for Up, Down, PageUp and PageDown while the field has focus; True "
       "means you took the key, False leaves it to the field. The page keys no longer scroll what the "
       "field is in. Returns a Connection.");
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
    cls.def("simulate_drop", [](nb::object self, std::vector<std::string> paths) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("simulate_drop(): handle is not bound to a Model");
        wait_for_context("simulate_drop");
        post_to_app([field = static_cast<const void*>(h.field), owner = h.owner, paths = std::move(paths)](AppContext&) {
            prism::ui::drop_files_on(field, paths);
        });
    }, nb::arg("paths"),
       "For a test: files dropped on this field's widget in the running app, as a file manager's drop on it is "
       "delivered (on_files_dropped hears it). Posted; nothing when no widget shows the field.");
    cls.def("on_paste_files", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("on_paste_files(): handle is not bound to a Model");
        auto conn = prism::ui::on_paste_files(h.field, [wc = WeakCallback(cb)](const std::vector<std::string>& paths) {
            if (!Py_IsInitialized()) return;
            nb::gil_scoped_acquire acq;
            nb::list given;
            for (const auto& path : paths) given.append(nb::str(path.c_str()));
            wc(given);
        });
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(paths) on the logic thread when Cmd+V or Ctrl+V pastes files copied in a file manager (Finder, "
       "Explorer, a Linux one): their paths, and the field's text is left as it is. Without it the clipboard's "
       "text is pasted, as before (Finder's: the files' names). Not for a password field. Returns a Connection.");
    cls.def("on_files_dropped", [](nb::object self, nb::callable cb) {
        auto& h = nb::cast<H&>(self);
        if (!h.field) throw nb::value_error("on_files_dropped(): handle is not bound to a Model");
        auto conn = prism::ui::on_files_dropped(h.field, [wc = WeakCallback(cb)](const std::vector<std::string>& paths) {
            if (!Py_IsInitialized()) return;
            nb::gil_scoped_acquire acq;
            nb::list given;
            for (const auto& path : paths) given.append(nb::str(path.c_str()));
            wc(given);
        });
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn), cb);
    }, nb::arg("callback"),
       "cb(paths) on the logic thread when files are dropped on the field from outside the app (a file manager): "
       "the field's text is left as it is, the app attaches them, say. Not for a password field. prism.on_file_drop "
       "still hears every drop on the window. Returns a Connection.");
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

void bind_handles(nb::module_& m) {
    bind_image_view(m);
    bind_page_view(m);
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
    bind_widget_value<BoundFloatingBar, bool>(m, "BoundFloatingBar",
        "Bound handle for a Model's floating bar (vb.with_bar): .value is True while it shows.")
        .def_prop_rw("place", [](const BoundFloatingBar& h) { auto b = h.state(); return std::pair{b.across, b.down}; },
                     [](BoundFloatingBar& h, std::pair<float, float> at) {
                         h.modify([at](prism::ui::FloatingBar& b) {
                             b.across = std::clamp(at.first, 0.f, 1.f);
                             b.down = std::clamp(at.second, 0.f, 1.f);
                         });
                     },
                     "Where the user left it, (across, down): 0 against the left or the top, 1 against the right or the bottom. "
                     "To keep for the next run. Any thread; posted.");
    bind_widget_value<BoundLink, std::int64_t>(m, "BoundLink",
        "Bound handle for a Model's link: .value counts the clicks; observe() fires on each.")
        .def_prop_ro("text", [](const BoundLink& h) { return h.state().text; })
        .def_prop_rw("url", [](const BoundLink& h) { return h.state().url; },
                     [](BoundLink& h, std::string u) { h.modify([u = std::move(u)](Link& l) { l.url = u; }); },
                     "What a click opens. Any thread; posted.");
    bind_widget_value<BoundChip, std::int64_t>(m, "BoundChip",
        "Bound handle for a Model's chip(): .value counts the clicks; on_close(cb) hears its x. Any thread; posted.")
        .def_prop_rw("text", [](const BoundChip& h) { return h.state().text; },
                     [](BoundChip& h, std::string v) { h.modify([v = std::move(v)](prism::ui::Chip& c) { c.text = v; }); })
        .def_prop_rw("closable", [](const BoundChip& h) { return h.state().closable; },
                     [](BoundChip& h, bool v) { h.modify([v](prism::ui::Chip& c) { c.closable = v; }); })
        .def_prop_ro("closes", [](const BoundChip& h) { return static_cast<std::int64_t>(h.state().close_count); },
                     "Presses of its x (and Delete or Backspace with the focus) so far.")
        .def_prop_ro("has_thumbnail", [](const BoundChip& h) { return h.state().thumbnail != nullptr; })
        .def("set_thumbnail", [](BoundChip& h, nb::object source) {
                 auto img = thumbnail_of(source);
                 h.modify([img = std::move(img)](prism::ui::Chip& c) { c.thumbnail = img; });
             }, nb::arg("source").none(), "A picture's path, an image file's bytes, or None. Any thread; posted.")
        .def("close", [](BoundChip& h) { h.modify([](prism::ui::Chip& c) { if (c.closable) ++c.close_count; }); },
             "Presses its x, as the user does (a test): on_close hears it. A chip without its x: nothing. Any thread; posted.")
        .def("on_close", [](nb::object self, nb::callable cb) {
                 BoundChip closes = nb::cast<BoundChip&>(self);
                 closes.read = [](const prism::ui::Chip& c) { return static_cast<std::int64_t>(c.close_count); };
                 return keep_connection(self, closes.observe(cb), cb);
             }, nb::arg("cb"),
             "cb(n) each time its x is pressed (or Delete, Backspace with the focus), n the presses so far: the app "
             "takes the chip away. Returns a Connection.");
    bind_widget_value<BoundCommandLink, std::int64_t>(m, "BoundCommandLink",
        "Bound handle for a Model's command_link(): .value counts the clicks; observe() fires on each. Its texts may be "
        "set from any thread (posted).")
        .def_prop_rw("text", [](const BoundCommandLink& h) { return h.state().text; },
                     [](BoundCommandLink& h, std::string v) { h.modify([v = std::move(v)](CommandLink& l) { l.text = v; }); })
        .def_prop_rw("note", [](const BoundCommandLink& h) { return h.state().note; },
                     [](BoundCommandLink& h, std::string v) { h.modify([v = std::move(v)](CommandLink& l) { l.note = v; }); })
        .def_prop_rw("keys", [](const BoundCommandLink& h) { return h.state().keys; },
                     [](BoundCommandLink& h, std::string v) { h.modify([v = std::move(v)](CommandLink& l) { l.keys = v; }); })
        .def("set_icon", [](BoundCommandLink& h, std::optional<std::string> icon) {
                 CommandLink drawn;
                 set_icon(drawn, icon);
                 h.modify([drawn = std::move(drawn)](CommandLink& l) { l.icon = drawn.icon; l.glyph = drawn.glyph; });
             }, nb::arg("icon").none(),
             "An image file, one character of an icon font, or None. Any thread; posted. A file that cannot be read raises ValueError.");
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
    text_field_cls.def("keep_history", [](nb::object self, std::vector<std::string> entries) {
        auto& h = nb::cast<BoundTextField&>(self);
        if (!h.field) throw nb::value_error("keep_history(): handle is not bound to a Model");
        auto history = std::make_shared<prism::ui::TextHistory>();
        for (auto& entry : entries) history->add(std::move(entry));
        auto conn = prism::ui::keep_history(*h.field, std::move(history));
        conn.keep_alive(h.owner);
        return keep_connection(self, std::move(conn));
    }, nb::arg("entries") = std::vector<std::string>{},
       "Up and Down walk the lines entered before, as a shell does, and Enter adds the line; the one "
       "being typed comes back once the newest is passed. entries: lines from before, oldest first. "
       "Returns a Connection, which ends the arrows and Enter alike.");
    bind_text_field_hooks(text_field_cls);
    auto password_cls = bind_widget_value<BoundPassword, std::string>(m, "BoundPassword",
        "Bound handle for a Model's password field: .value is its text, shown as bullets.");
    password_cls.def_prop_ro("placeholder", [](const BoundPassword& h) { return h.state().placeholder; });
    bind_text_field_hooks(password_cls);
    bind_widget_value<BoundTabs, std::int64_t>(m, "BoundTabs",
        "Bound handle for a Model's tab bar (place it with vb.tabs(handle, pages)): .value is the "
        "selected tab's index.")
        .def_prop_rw("marks", [](const BoundTabs& h) {
                         std::map<std::string, std::string> out;
                         for (const auto& [title, tone] : h.state().marks) out[title] = std::string{prism_py::name_of_tone(tone)};
                         return out;
                     },
                     [](BoundTabs& h, const std::map<std::string, std::string>& marks) {
                         std::vector<std::pair<std::string, prism::ui::Tone>> made;
                         for (const auto& [title, tone] : marks)
                             if (const auto t = prism_py::tone_from_name(tone); t != prism::ui::Tone::normal) made.emplace_back(title, t);
                         h.modify([made = std::move(made)](TabBar<>& bar) { bar.marks = made; });
                     },
                     "By tab title, a dot of that tone before it, apart from the title: \"info\" working, \"warning\" "
                     "waiting for the user, \"added\" done, \"error\", \"muted\" idle (the tones of a tree's "
                     "icons). By title, so a mark stays on its tab in vb.document_tabs as tabs move or close. Any "
                     "thread; writes are posted.")
        .def("mark", [](BoundTabs& h, std::string title, std::optional<std::string> tone) {
                 const auto t = tone ? prism_py::tone_from_name(*tone) : prism::ui::Tone::normal;
                 h.modify([title = std::move(title), t](TabBar<>& bar) {
                     std::erase_if(bar.marks, [&](const auto& mark) { return mark.first == title; });
                     if (t != prism::ui::Tone::normal) bar.marks.emplace_back(title, t);
                 });
             }, nb::arg("title"), nb::arg("tone").none() = nb::none(),
             "Sets the dot before one tab (see .marks); None or \"normal\" takes it off. Any thread; posted.");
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
        .def_prop_ro("shown", [](const BoundDockLayout& h) { return shown_panels(h.get()); },
                     "The panels in sight: the tab shown of each group, those in windows of their own, and .auto_open.")
        .def("observe_shown", [](nb::object self, nb::callable cb) {
            auto& h = nb::cast<BoundDockLayout&>(self);
            if (!h.field) throw nb::value_error("observe_shown(): handle is not bound to a Model");
            auto conn = h.field->on_change().connect(
                [call = WeakCallback(cb), last = shown_panels(h.get())](const DockLayout& l) mutable {
                    auto now = shown_panels(l);
                    if (now == last) return;
                    last = now;
                    call(std::move(now));
                });
            if (h.owner) conn.keep_alive(h.owner);
            return keep_connection(self, std::move(conn), cb);
        }, nb::arg("callback"),
             "Runs callback(names) with .shown on the logic thread when the panels in sight change, by the user or the "
             "app: to fill a panel only once it is looked at. Returns a Connection.")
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
        .def_prop_rw("marked", [](const BoundDockLayout& h) { return h.get().marked; },
                     [](BoundDockLayout& h, std::vector<std::string> v) {
                         h.modify([v = std::move(v)](DockLayout& l) { l.marked = v; });
                     },
                     "The panels with a dot on their tab until the app takes it off, shown or not: files not saved. "
                     "Any thread; writes are posted.")
        .def_prop_rw("busy", [](const BoundDockLayout& h) { return h.get().busy; },
                     [](BoundDockLayout& h, std::vector<std::string> v) {
                         h.modify([v = std::move(v)](DockLayout& l) { l.busy = v; });
                     },
                     "The panels where something is at work, as a build: a ring turns on their tab or side bar icon, shown "
                     "or not, until the app takes it off. Any thread; writes are posted.")
        .def("set_tooltip", [](BoundDockLayout& h, std::string name, std::string text) {
                 h.modify([name = std::move(name), text = std::move(text)](DockLayout& l) {
                     if (text.empty()) l.tooltips.erase(name);
                     else l.tooltips[name] = text;
                 });
             }, nb::arg("name"), nb::arg("text"),
             "What the pointer resting on a panel's tab, or on its icon on a side bar, reads, instead of the "
             "tooltip the dock was built with; \"\" gives that one back. Any thread; posted.")
        .def("set_tab", [](BoundDockLayout& h, std::string name, std::string title, std::string icon, std::string tone) {
                 const auto t = prism_py::tone_from_name(tone);   // ValueError for a name it does not know
                 h.modify([name = std::move(name), title = std::move(title), icon = std::move(icon), t](DockLayout& l) {
                     const auto put = [&](auto& by_panel, auto value, auto none) {
                         if (value == none) by_panel.erase(name);
                         else by_panel[name] = value;
                     };
                     put(l.titles, title, std::string{});
                     put(l.icons, icon, std::string{});
                     put(l.tones, t, prism::ui::Tone::normal);
                 });
             }, nb::arg("name"), nb::arg("title") = "", nb::arg("icon") = "", nb::arg("tone") = "normal",
             "A panel's tab as the app changes it often (an agent working, waiting, done): `title` instead of the "
             "panel's (\"\": the panel's), `icon` a glyph before it (prism.icons, as a tree row's), `tone` the icon's "
             "colour, or the title's without one (\"info\", \"warning\", \"added\", \"error\", \"muted\"...; "
             "\"normal\": the usual). Only the tab is drawn again: the panel keeps its widgets and is not built "
             "again. Each call sets all three. Any thread; posted.")
        .def_prop_ro("tabs", [](const BoundDockLayout& h) {
                         const auto l = h.get();
                         std::map<std::string, std::tuple<std::string, std::string, std::string>> out;
                         const auto at = [&](const auto& by_panel, const std::string& name, auto none) {
                             const auto it = by_panel.find(name);
                             return it == by_panel.end() ? none : it->second;
                         };
                         for (const auto* by_panel : {&l.titles, &l.icons})
                             for (const auto& [name, unused] : *by_panel) out[name] = {};
                         for (const auto& [name, unused] : l.tones) out[name] = {};
                         for (auto& [name, tab] : out)
                             tab = {at(l.titles, name, std::string{}), at(l.icons, name, std::string{}),
                                    std::string{prism_py::name_of_tone(at(l.tones, name, prism::ui::Tone::normal))}};
                         return out;
                     }, "By panel, what set_tab() gave: (title, icon, tone).")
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
