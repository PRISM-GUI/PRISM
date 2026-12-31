// Model, its slots and the values that live outside of one.
#include "bindings.hpp"

namespace {
// What the code calls what handle `h` shows ("Lab.rate"), for the list beside a window's picture: not the kinds without a widget.
void py_name_in_code(nb::object h, std::string text) {
    using prism::app::CodeNames;
    auto* const names = prism::app::code_names();
    if (!names) return;
    const void* part = nullptr;
    if (nb::isinstance<BoundPlot>(h)) part = nb::cast<BoundPlot&>(h).plot;
    else if (nb::isinstance<BoundImageView>(h)) part = nb::cast<BoundImageView&>(h).view;
    else if (nb::isinstance<BoundPageView>(h)) part = nb::cast<BoundPageView&>(h).view;
    else if (nb::isinstance<BoundTable>(h)) part = &nb::cast<BoundTable&>(h).slot->data;
    else if (nb::isinstance<BoundTree>(h)) part = nb::cast<BoundTree&>(h).ctrl;
    else if (nb::isinstance<BoundDocument>(h) && nb::cast<BoundDocument&>(h).owner)
        part = &nb::cast<BoundDocument&>(h).owner->doc;
    if (part) return names->name(part, CodeNames::Kind::Part, std::move(text));
    try {
        if (const void* field = py_field_of(h)) names->name(field, CodeNames::Kind::Field, std::move(text));
    } catch (const nb::builtin_exception&) {}   // it has no widget, or several
}
} // namespace

void bind_model(nb::module_& m) {
    nb::class_<PyModel>(m, "Model", nb::type_slots(pymodel_type_slots))
        .def(nb::init<>())
        .def("_set_view_callback", &PyModel::set_view_callback, nb::arg("callback"))
        .def("_set_tooltip_internal", &PyModel::set_tooltip, nb::arg("handle"), nb::arg("text"))
        .def("_set_tooltip_live", &PyModel::set_tooltip_live, nb::arg("handle"), nb::arg("says"))
        .def("_name_in_code", [](PyModel&, nb::object handle, std::string text) { py_name_in_code(std::move(handle), std::move(text)); })
        .def_rw("_class_name", &PyModel::class_name)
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
        .def("_add_floating_bar_internal", [](PyModel& self, bool shown){
                auto [owner, p] = self.add_widget_slot(prism::ui::FloatingBar{.shown = shown});
                return make_bound_floating_bar(std::move(owner), p);
            }, nb::arg("shown"))
        .def("_add_link_internal", [](PyModel& self, std::string text, std::string url){
                auto [owner, p] = self.add_widget_slot(Link{.text = std::move(text), .url = std::move(url)});
                return make_bound_link(std::move(owner), p);
            }, nb::arg("text"), nb::arg("url"))
        .def("_add_command_link_internal", [](PyModel& self, std::string text, std::string note, std::string keys, std::optional<std::string> icon){
                CommandLink link{.text = std::move(text), .note = std::move(note), .keys = std::move(keys)};
                set_icon(link, icon);
                auto [owner, p] = self.add_widget_slot(std::move(link));
                return make_bound_command_link(std::move(owner), p);
            }, nb::arg("text"), nb::arg("note"), nb::arg("keys"), nb::arg("icon") = nb::none())
        .def("_add_chip_internal", [](PyModel& self, std::string text, nb::object thumbnail, bool closable){
                prism::ui::Chip chip{.text = std::move(text), .thumbnail = thumbnail_of(thumbnail), .closable = closable};
                auto [owner, p] = self.add_widget_slot(std::move(chip));
                return make_bound_chip(std::move(owner), p);
            }, nb::arg("text"), nb::arg("thumbnail").none(), nb::arg("closable"))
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
                                        std::optional<bool> checked, bool primary, bool flat){
                auto img = icon_of("button", icon);
                prism::ui::Shortcut shortcut{};
                if (!keys.empty()) {
                    auto s = prism::ui::parse_shortcut(keys);
                    if (!s) throw nb::value_error(("button \"" + text + "\": unknown shortcut \"" + keys + "\"").c_str());
                    shortcut = *s;
                }
                auto [owner, p] = self.add_widget_slot(Button{.text = std::move(text), .click_count = 0, .icon = std::move(img),
                                                              .primary = primary && !flat, .shortcut = shortcut, .checked = checked, .flat = flat});
                return make_bound_button(std::move(owner), p);
            }, nb::arg("text"), nb::arg("icon") = nb::none(), nb::arg("shortcut") = "",
               nb::arg("checked") = nb::none(), nb::arg("primary") = true, nb::arg("flat") = false)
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
        .def("_add_popup_internal", [](PyModel& self, bool modal, float width, float height, bool near_top){
                auto [owner, p] = self.add_widget_slot(Popup{.open = false, .modal = modal, .min_width = Width{width},
                                                              .min_height = Height{height}, .near_top = near_top});
                return make_bound_popup(std::move(owner), p);
            }, nb::arg("modal"), nb::arg("width"), nb::arg("height"), nb::arg("near_top"))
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
                return bound_list<int>(std::move(owner), p);
            }, nb::arg("values") = nb::list())
        .def("_add_list_float_internal", [](PyModel& self, nb::list py){
                std::vector<double> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(nb::cast<double>(h));
                auto [owner, p] = self.add_list_float_slot(std::move(vec));
                return bound_list<double>(std::move(owner), p);
            }, nb::arg("values") = nb::list())
        .def("_add_list_str_internal", [](PyModel& self, nb::list py){
                std::vector<std::string> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(nb::cast<std::string>(h));
                auto [owner, p] = self.add_list_str_slot(std::move(vec));
                return bound_list<std::string>(std::move(owner), p);
            }, nb::arg("values") = nb::list())
        .def("_add_list_toned_internal", [](PyModel& self, nb::list py){
                std::vector<prism::ui::TonedText> vec; vec.reserve(nb::len(py)); for(auto h: py) vec.push_back(prism_py::toned_row(h));
                auto [owner, p] = self.add_list_toned_slot(std::move(vec));
                return bound_list<prism::ui::TonedText>(std::move(owner), p);
            }, nb::arg("values") = nb::list())
        .def("_add_document_internal", [](PyModel& self, std::string text, bool markdown) {
                return BoundDocument{self.add_document_slot(document_from(text, markdown))};
            }, nb::arg("text") = "", nb::arg("markdown") = false)
        // A document opened at run time (a file in an editor): its own undo, shown by whichever
        // page of a document_tabs() strip names it.
        .def("new_document", [](PyModel& self, std::string text, bool markdown) {
                return BoundDocument{self.add_document_slot(document_from(text, markdown))};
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
        .def("_add_image_view_internal", &PyModel::add_view_slot<SlotImageView, BoundImageView>)
        .def("_add_page_view_internal", &PyModel::add_view_slot<SlotPageView, BoundPageView>)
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
