#pragma once
// Per-handle view dispatch: field/shared pointers, enabled_if, tooltips, widget and list dispatch.

#include "common.hpp"

// helper to attach a single dep to a derived slot
template <typename U> struct is_std_shared_ptr : std::false_type {};
template <typename U> struct is_std_shared_ptr<std::shared_ptr<U>> : std::true_type {};

template <typename FH>
auto* field_ptr_of(FH& h) {
    using M = std::decay_t<decltype(h.field)>;
    if constexpr (std::is_pointer_v<M>) return h.field;
    else if constexpr (is_std_shared_ptr<M>::value) return h.field.get();
    else return &h.field;
}

template <typename SH>
auto* shared_ptr_of(SH& h) {
    using M = std::decay_t<decltype(h.shared)>;
    if constexpr (std::is_pointer_v<M>) return h.shared;
    else if constexpr (is_std_shared_ptr<M>::value) return h.shared.get();
    else return &h.shared;
}
template <typename T>
void derived_attach_dep(std::shared_ptr<SlotDerived<T>> slot, nb::object dep) {
    std::weak_ptr<SlotDerived<T>> weak = slot;
    auto connect_field = [&](auto* example) -> bool {
        using FH = std::decay_t<decltype(*example)>;
        if (!nb::isinstance<FH>(dep)) return false;
        auto& h = nb::cast<FH&>(dep);
        auto* ptr = field_ptr_of(h);
        if (!ptr) return true;
        slot->deps_.push_back(ptr->on_change().connect([weak](const auto&){ if (auto s = weak.lock()) s->recompute(); }));
        if constexpr (requires { h.owner; }) { if (h.owner) slot->dep_owners_.push_back(h.owner); }
        slot->dep_keepalive_.push_back(dep);
        return true;
    };
    auto connect_shared = [&](auto* example) -> bool {
        using SH = std::decay_t<decltype(*example)>;
        if (!nb::isinstance<SH>(dep)) return false;
        auto& h = nb::cast<SH&>(dep);
        auto* ptr = shared_ptr_of(h);
        if (!ptr) return true;
        slot->deps_.push_back(ptr->on_change().connect([weak](const auto&){ if (auto s = weak.lock()) s->recompute(); }));
        if constexpr (requires { h.owner; }) { if (h.owner) slot->dep_owners_.push_back(h.owner); }
        slot->dep_keepalive_.push_back(dep);
        return true;
    };
    auto connect_derived = [&](auto* example) -> bool {
        using DH = std::decay_t<decltype(*example)>;
        if (!nb::isinstance<DH>(dep)) return false;
        auto& h = nb::cast<DH&>(dep);
        auto* ptr = h.derived;
        if (!ptr) return true;
        slot->deps_.push_back(ptr->on_change().connect([weak](const auto&){ if (auto s = weak.lock()) s->recompute(); }));
        if (h.owner) slot->dep_owners_.push_back(h.owner);
        slot->dep_keepalive_.push_back(dep);
        return true;
    };
    // BoundSliderValue holds field_h XOR field_v (see its own comment) instead
    // of one `h.field` member field_ptr_of() can read generically, so it gets
    // its own connect — otherwise identical to connect_field: only h.owner and
    // whichever field's on_change() are needed to trigger recompute() on
    // change, never the field's value type (the derived compute fn reads the
    // dep's actual value itself, e.g. self.v.value).
    auto connect_slider = [&]() -> bool {
        if (!nb::isinstance<BoundSliderValue>(dep)) return false;
        auto& h = nb::cast<BoundSliderValue&>(dep);
        auto connect_one = [&](auto* ptr) {
            if (!ptr) return;
            slot->deps_.push_back(ptr->on_change().connect([weak](const auto&){ if (auto s = weak.lock()) s->recompute(); }));
        };
        connect_one(h.field_h);
        connect_one(h.field_v);
        if (h.owner) slot->dep_owners_.push_back(h.owner);
        slot->dep_keepalive_.push_back(dep);
        return true;
    };
    // Bound handles
    if (connect_field((BoundField<int>*)nullptr)) return;
    if (connect_field((BoundField<double>*)nullptr)) return;
    if (connect_field((BoundField<std::string>*)nullptr)) return;
    if (connect_field((BoundField<bool>*)nullptr)) return;
    if (connect_slider()) return;
    if (connect_field((BoundCheckboxValue*)nullptr)) return;
    if (connect_field((BoundRadio*)nullptr)) return;
    if (connect_field((BoundChoice*)nullptr)) return;
    if (connect_field((BoundPicture*)nullptr)) return;
    if (connect_field((BoundLink*)nullptr)) return;
    if (connect_field((BoundCommandLink*)nullptr)) return;
    if (connect_field((BoundChip*)nullptr)) return;
    if (connect_field((BoundColor*)nullptr)) return;
    if (connect_field((BoundDate*)nullptr)) return;
    if (connect_field((BoundTime*)nullptr)) return;
    if (connect_field((BoundExpander*)nullptr)) return;
    if (connect_field((BoundFloatingBar*)nullptr)) return;
    if (connect_field((BoundSpinBoxInt*)nullptr)) return;
    if (connect_field((BoundSpinBoxFloat*)nullptr)) return;
    if (connect_field((BoundProgress*)nullptr)) return;
    if (connect_field((BoundButton*)nullptr)) return;
    if (connect_field((BoundComboBox*)nullptr)) return;
    if (connect_field((BoundPopup*)nullptr)) return;
    if (connect_field((BoundLabel*)nullptr)) return;
    if (connect_field((BoundTextArea*)nullptr)) return;
    if (connect_field((BoundTextField*)nullptr)) return;
    if (connect_field((BoundPassword*)nullptr)) return;
    if (connect_shared((BoundShared<int>*)nullptr)) return;
    if (connect_shared((BoundShared<double>*)nullptr)) return;
    if (connect_shared((BoundShared<std::string>*)nullptr)) return;
    if (connect_shared((BoundShared<bool>*)nullptr)) return;
    if (connect_derived((BoundDerived<int>*)nullptr)) return;
    if (connect_derived((BoundDerived<double>*)nullptr)) return;
    if (connect_derived((BoundDerived<std::string>*)nullptr)) return;
    if (connect_derived((BoundDerived<bool>*)nullptr)) return;
    // Standalone handles
    if (connect_field((FieldHandle<int>*)nullptr)) return;
    if (connect_field((FieldHandle<double>*)nullptr)) return;
    if (connect_field((FieldHandle<std::string>*)nullptr)) return;
    if (connect_field((FieldHandle<bool>*)nullptr)) return;
    if (connect_shared((SharedHandle<int>*)nullptr)) return;
    if (connect_shared((SharedHandle<double>*)nullptr)) return;
    if (connect_shared((SharedHandle<std::string>*)nullptr)) return;
    if (connect_shared((SharedHandle<bool>*)nullptr)) return;
    throw nb::type_error("derived: unsupported dependency handle type");
}

// Calls `fn` with the flag `flag` stands for: a bool field, a derived bool, or a checkbox; `what`
// names the argument in the error for anything else.
template <typename Fn>
void with_py_flag(std::string_view what, nb::object flag, Fn&& fn) {
    if (nb::isinstance<BoundField<bool>>(flag)) fn(*nb::cast<BoundField<bool>&>(flag).field);
    else if (nb::isinstance<FieldHandle<bool>>(flag)) fn(*nb::cast<FieldHandle<bool>&>(flag).field);
    else if (nb::isinstance<BoundDerived<bool>>(flag)) fn(*nb::cast<BoundDerived<bool>&>(flag).derived);
    else if (nb::isinstance<BoundCheckboxValue>(flag)) fn(*nb::cast<BoundCheckboxValue&>(flag).field);
    else throw nb::type_error((std::string(what) + ": the flag must be a bool field, a derived bool or a checkbox").c_str());
}

// Places what `place` adds, enabled while `flag` holds (ViewBuilder::enabled_if).
template <typename Place>
void py_enabled_if(ViewBuilder& vb, nb::object flag, Place&& place) {
    with_py_flag("enabled", flag, [&](auto& f) { vb.enabled_if(f, place); });
}

// Places what `place` adds, shown while `flag` holds (ViewBuilder::visible_if).
template <typename Place>
void py_visible_if(ViewBuilder& vb, nb::object flag, Place&& place) {
    with_py_flag("visible", flag, [&](auto& f) { vb.visible_if(f, place); });
}

inline void py_widget_dispatch(ViewBuilder& vb, nb::object h) {
    if (nb::isinstance<BoundField<int>>(h)) vb.widget(*nb::cast<BoundField<int>&>(h).field);
    else if (nb::isinstance<BoundField<double>>(h)) vb.widget(*nb::cast<BoundField<double>&>(h).field);
    else if (nb::isinstance<BoundField<std::string>>(h)) vb.widget(*nb::cast<BoundField<std::string>&>(h).field);
    else if (nb::isinstance<BoundField<bool>>(h)) vb.widget(*nb::cast<BoundField<bool>&>(h).field);
    else if (nb::isinstance<BoundShared<int>>(h)) vb.widget(*nb::cast<BoundShared<int>&>(h).shared);
    else if (nb::isinstance<BoundShared<double>>(h)) vb.widget(*nb::cast<BoundShared<double>&>(h).shared);
    else if (nb::isinstance<BoundShared<std::string>>(h)) vb.widget(*nb::cast<BoundShared<std::string>&>(h).shared);
    else if (nb::isinstance<BoundShared<bool>>(h)) vb.widget(*nb::cast<BoundShared<bool>&>(h).shared);
    else if (nb::isinstance<BoundSliderValue>(h)) {
        auto& b = nb::cast<BoundSliderValue&>(h);
        if (b.field_h) vb.widget(*b.field_h);
        else if (b.field_v) vb.widget(*b.field_v);
    }
    else if (nb::isinstance<BoundCheckboxValue>(h)) vb.widget(*nb::cast<BoundCheckboxValue&>(h).field);
    else if (nb::isinstance<BoundRadio>(h)) vb.widget(*nb::cast<BoundRadio&>(h).field);
    else if (nb::isinstance<BoundChoice>(h)) vb.widget(*nb::cast<BoundChoice&>(h).field);
    else if (nb::isinstance<BoundPicture>(h)) vb.widget(*nb::cast<BoundPicture&>(h).field);
    else if (nb::isinstance<BoundLink>(h)) vb.widget(*nb::cast<BoundLink&>(h).field);
    else if (nb::isinstance<BoundCommandLink>(h)) vb.widget(*nb::cast<BoundCommandLink&>(h).field);
    else if (nb::isinstance<BoundChip>(h)) vb.widget(*nb::cast<BoundChip&>(h).field);
    else if (nb::isinstance<BoundColor>(h)) vb.widget(*nb::cast<BoundColor&>(h).field);
    else if (nb::isinstance<BoundDate>(h)) vb.widget(*nb::cast<BoundDate&>(h).field);
    else if (nb::isinstance<BoundTime>(h)) vb.widget(*nb::cast<BoundTime&>(h).field);
    else if (nb::isinstance<BoundExpander>(h)) vb.widget(*nb::cast<BoundExpander&>(h).field);
    else if (nb::isinstance<BoundSpinBoxInt>(h)) vb.widget(*nb::cast<BoundSpinBoxInt&>(h).field);
    else if (nb::isinstance<BoundSpinBoxFloat>(h)) vb.widget(*nb::cast<BoundSpinBoxFloat&>(h).field);
    else if (nb::isinstance<BoundProgress>(h)) vb.widget(*nb::cast<BoundProgress&>(h).field);
    else if (nb::isinstance<BoundButton>(h)) vb.widget(*nb::cast<BoundButton&>(h).field);
    else if (nb::isinstance<BoundComboBox>(h)) vb.widget(*nb::cast<BoundComboBox&>(h).field);
    else if (nb::isinstance<BoundMenu>(h)) vb.widget(*nb::cast<BoundMenu&>(h).field);
    else if (nb::isinstance<BoundLabel>(h)) vb.widget(*nb::cast<BoundLabel&>(h).field);
    else if (nb::isinstance<BoundTextArea>(h)) vb.widget(*nb::cast<BoundTextArea&>(h).field);
    else if (nb::isinstance<BoundTextField>(h)) vb.widget(*nb::cast<BoundTextField&>(h).field);
    else if (nb::isinstance<BoundPassword>(h)) vb.widget(*nb::cast<BoundPassword&>(h).field);
    else if (nb::isinstance<BoundDerived<int>>(h)) vb.widget_generic<int>(*nb::cast<BoundDerived<int>&>(h).derived);
    else if (nb::isinstance<BoundDerived<double>>(h)) vb.widget_generic<double>(*nb::cast<BoundDerived<double>&>(h).derived);
    else if (nb::isinstance<BoundDerived<std::string>>(h)) vb.widget_generic<std::string>(*nb::cast<BoundDerived<std::string>&>(h).derived);
    else if (nb::isinstance<BoundDerived<bool>>(h)) vb.widget_generic<bool>(*nb::cast<BoundDerived<bool>&>(h).derived);
    else if (nb::isinstance<BoundList<int>>(h)) vb.list(*nb::cast<BoundList<int>&>(h).list);
    else if (nb::isinstance<BoundList<double>>(h)) vb.list(*nb::cast<BoundList<double>&>(h).list);
    else if (nb::isinstance<BoundList<std::string>>(h)) vb.list(*nb::cast<BoundList<std::string>&>(h).list);
    else if (nb::isinstance<BoundList<prism::ui::TonedText>>(h)) vb.list(*nb::cast<BoundList<prism::ui::TonedText>&>(h).list);
     else throw nb::type_error("ViewBuilder.widget: unsupported handle type");
}
// The field whose widget shows handle `h`, by its address: what its tooltip is kept under. Null: none.
// Same handle kinds as py_widget_dispatch, minus lists (no single widget to hover).
inline const void* py_field_of(nb::object h) {
    if (nb::isinstance<BoundField<int>>(h)) return static_cast<const void*>(nb::cast<BoundField<int>&>(h).field);
    if (nb::isinstance<BoundField<double>>(h)) return static_cast<const void*>(nb::cast<BoundField<double>&>(h).field);
    if (nb::isinstance<BoundField<std::string>>(h)) return static_cast<const void*>(nb::cast<BoundField<std::string>&>(h).field);
    if (nb::isinstance<BoundField<bool>>(h)) return static_cast<const void*>(nb::cast<BoundField<bool>&>(h).field);
    if (nb::isinstance<BoundShared<int>>(h)) return static_cast<const void*>(nb::cast<BoundShared<int>&>(h).shared);
    if (nb::isinstance<BoundShared<double>>(h)) return static_cast<const void*>(nb::cast<BoundShared<double>&>(h).shared);
    if (nb::isinstance<BoundShared<std::string>>(h)) return static_cast<const void*>(nb::cast<BoundShared<std::string>&>(h).shared);
    if (nb::isinstance<BoundShared<bool>>(h)) return static_cast<const void*>(nb::cast<BoundShared<bool>&>(h).shared);
    if (nb::isinstance<BoundSliderValue>(h)) {
        auto& b = nb::cast<BoundSliderValue&>(h);
        return b.field_h ? static_cast<const void*>(b.field_h) : static_cast<const void*>(b.field_v);
    }
    if (nb::isinstance<BoundCheckboxValue>(h)) return static_cast<const void*>(nb::cast<BoundCheckboxValue&>(h).field);
    if (nb::isinstance<BoundRadio>(h)) return static_cast<const void*>(nb::cast<BoundRadio&>(h).field);
    if (nb::isinstance<BoundChoice>(h)) return static_cast<const void*>(nb::cast<BoundChoice&>(h).field);
    if (nb::isinstance<BoundPicture>(h)) return static_cast<const void*>(nb::cast<BoundPicture&>(h).field);
    if (nb::isinstance<BoundLink>(h)) return static_cast<const void*>(nb::cast<BoundLink&>(h).field);
    if (nb::isinstance<BoundCommandLink>(h)) return static_cast<const void*>(nb::cast<BoundCommandLink&>(h).field);
    if (nb::isinstance<BoundChip>(h)) return static_cast<const void*>(nb::cast<BoundChip&>(h).field);
    if (nb::isinstance<BoundColor>(h)) return static_cast<const void*>(nb::cast<BoundColor&>(h).field);
    if (nb::isinstance<BoundDate>(h)) return static_cast<const void*>(nb::cast<BoundDate&>(h).field);
    if (nb::isinstance<BoundTime>(h)) return static_cast<const void*>(nb::cast<BoundTime&>(h).field);
    if (nb::isinstance<BoundExpander>(h)) return static_cast<const void*>(nb::cast<BoundExpander&>(h).field);
    if (nb::isinstance<BoundSpinBoxInt>(h)) return static_cast<const void*>(nb::cast<BoundSpinBoxInt&>(h).field);
    if (nb::isinstance<BoundSpinBoxFloat>(h)) return static_cast<const void*>(nb::cast<BoundSpinBoxFloat&>(h).field);
    if (nb::isinstance<BoundProgress>(h)) return static_cast<const void*>(nb::cast<BoundProgress&>(h).field);
    if (nb::isinstance<BoundButton>(h)) return static_cast<const void*>(nb::cast<BoundButton&>(h).field);
    if (nb::isinstance<BoundComboBox>(h)) return static_cast<const void*>(nb::cast<BoundComboBox&>(h).field);
    if (nb::isinstance<BoundMenu>(h)) return static_cast<const void*>(nb::cast<BoundMenu&>(h).field);
    if (nb::isinstance<BoundLabel>(h)) return static_cast<const void*>(nb::cast<BoundLabel&>(h).field);
    if (nb::isinstance<BoundTextArea>(h)) return static_cast<const void*>(nb::cast<BoundTextArea&>(h).field);
    if (nb::isinstance<BoundTextField>(h)) return static_cast<const void*>(nb::cast<BoundTextField&>(h).field);
    if (nb::isinstance<BoundPassword>(h)) return static_cast<const void*>(nb::cast<BoundPassword&>(h).field);
    if (nb::isinstance<BoundDerived<int>>(h)) return static_cast<const void*>(nb::cast<BoundDerived<int>&>(h).derived);
    if (nb::isinstance<BoundDerived<double>>(h)) return static_cast<const void*>(nb::cast<BoundDerived<double>&>(h).derived);
    if (nb::isinstance<BoundDerived<std::string>>(h)) return static_cast<const void*>(nb::cast<BoundDerived<std::string>&>(h).derived);
    if (nb::isinstance<BoundDerived<bool>>(h)) return static_cast<const void*>(nb::cast<BoundDerived<bool>&>(h).derived);
    throw nb::type_error("tooltip: this kind of field has no single widget to hover");
}

inline void py_list_dispatch(ViewBuilder& vb, nb::object h, bool reorderable = false, bool selectable = false,
                             bool follow_tail = false, std::optional<std::size_t> fit_rows = std::nullopt) {
    auto place = [&]<typename T>(BoundList<T>& bound) {
        const std::function<void(std::size_t, const T&)> click = [clicked = bound.clicked](std::size_t row, const T&) {
            if (clicked) clicked->emit(row);
        };
        auto handle = vb.list(*bound.list, click);
        if (reorderable) std::move(handle).reorderable();
        if (selectable) std::move(handle).selection(*bound.selected);
        if (follow_tail) std::move(handle).follow_tail();
        if (fit_rows) std::move(handle).fit_rows(*fit_rows);
    };
    if (nb::isinstance<BoundList<int>>(h)) place(nb::cast<BoundList<int>&>(h));
    else if (nb::isinstance<BoundList<double>>(h)) place(nb::cast<BoundList<double>&>(h));
    else if (nb::isinstance<BoundList<std::string>>(h)) place(nb::cast<BoundList<std::string>&>(h));
    else if (nb::isinstance<BoundList<prism::ui::TonedText>>(h)) place(nb::cast<BoundList<prism::ui::TonedText>&>(h));
    else throw nb::type_error("ViewBuilder.list: unsupported handle type");
}

// A dock panel from a Python (name, title, fn) or (name, title, fn, icon) tuple: fn(vb) places its widgets.
inline ViewBuilder::DockPanel py_dock_panel(nb::handle item) {
    auto t = nb::cast<nb::tuple>(item);
    if (t.size() != 3 && t.size() != 4)
        throw nb::type_error("ViewBuilder.dock: each panel is (name, title, fn) or (name, title, fn, icon)");
    // Built on the logic thread when the dock (re)builds: take the GIL there.
    auto holder = std::make_shared<PyHolder>(nb::borrow<nb::object>(t[2]));
    return {.name = nb::cast<std::string>(t[0]), .title = nb::cast<std::string>(t[1]), .build = [holder](ViewBuilder& inner) {
                nb::gil_scoped_acquire gil;
                try { holder->obj(nb::cast(&inner, nb::rv_policy::reference)); }
                catch (...) { report_python_callback_error(); }
            }, .icon = t.size() == 4 ? nb::cast<std::string>(t[3]) : std::string{}};
}

// vb.dock's documents: a list_field() of names, each built by document(vb, name).
inline ViewBuilder::DockDocuments py_dock_documents(nb::object documents, nb::object document, nb::object title,
                                                    nb::object tooltip, nb::object start, nb::object current) {
    if (!nb::isinstance<BoundList<std::string>>(documents))
        throw nb::type_error("ViewBuilder.dock: documents must be a list_field() of names (str)");
    if (!nb::isinstance<nb::callable>(document))
        throw nb::type_error("ViewBuilder.dock: document must be callable as document(vb, name)");
    if (!current.is_none() && !nb::isinstance<BoundField<std::string>>(current))
        throw nb::type_error("ViewBuilder.dock: current must be a field(\"\") handle");
    ViewBuilder::DockDocuments docs;
    docs.names = nb::cast<BoundList<std::string>&>(documents).list;
    auto build = std::make_shared<PyHolder>(std::move(document));
    docs.build = [build](ViewBuilder& inner, const std::string& name) {
        nb::gil_scoped_acquire gil;
        try { build->obj(nb::cast(&inner, nb::rv_policy::reference), nb::cast(name)); }
        catch (...) { report_python_callback_error(); }
    };
    if (!title.is_none()) {
        auto text = std::make_shared<PyHolder>(std::move(title));
        docs.title = [text](const std::string& name) -> std::string {
            nb::gil_scoped_acquire gil;
            try { return nb::cast<std::string>(text->obj(nb::cast(name))); }
            catch (...) { report_python_callback_error(); }
            return name;
        };
    }
    if (!tooltip.is_none()) {
        auto tip = std::make_shared<PyHolder>(std::move(tooltip));
        docs.tooltip = [tip](const std::string& name) -> std::string {
            nb::gil_scoped_acquire gil;
            try { return nb::cast<std::string>(tip->obj(nb::cast(name))); }
            catch (...) { report_python_callback_error(); }
            return {};
        };
    }
    if (!start.is_none()) docs.start = py_dock_panel(start);
    if (!current.is_none()) docs.current = nb::cast<BoundField<std::string>&>(current).field;
    return docs;
}

// vb.dock's tab_menu and on_tab_menu: items(name) gives the app's items for a tab (strings, "-" a
// separator); picked(name, item) runs when one is chosen.
inline ViewBuilder::DockTabMenu py_dock_tab_menu(nb::object items, nb::object picked) {
    ViewBuilder::DockTabMenu menu;
    if (!items.is_none()) {
        auto fn = std::make_shared<PyHolder>(std::move(items));
        menu.items = [fn](std::string_view name) {
            nb::gil_scoped_acquire gil;
            std::vector<MenuItem> out;
            try {
                for (auto item : fn->obj(nb::cast(std::string(name)))) {
                    auto text = nb::cast<std::string>(item);
                    out.push_back(text == "-" ? MenuItem{.separator = true} : MenuItem{.text = text});
                }
            }
            catch (...) { report_python_callback_error(); }
            return out;
        };
    }
    if (!picked.is_none()) {
        auto fn = std::make_shared<PyHolder>(std::move(picked));
        menu.picked = [fn](std::string_view name, std::string_view item) {
            nb::gil_scoped_acquire gil;
            try { fn->obj(nb::cast(std::string(name)), nb::cast(std::string(item))); }
            catch (...) { report_python_callback_error(); }
        };
    }
    return menu;
}

// An editor area as a strip of tabs, one per item of the list: the item is the tab's key, shown as
// title(item) or as itself; `build(vb, name)` places the shown tab's page.
inline void py_document_tabs_dispatch(ViewBuilder& vb, nb::object files, nb::object shown, nb::object build,
                                      bool closable, bool reorderable, nb::object title = nb::none()) {
    if (!nb::isinstance<BoundList<std::string>>(files))
        throw nb::type_error("ViewBuilder.document_tabs: needs a list_field() handle of file names (str)");
    if (!nb::isinstance<BoundTabs>(shown))
        throw nb::type_error("ViewBuilder.document_tabs: needs a prism.tabs() handle");
    if (!nb::isinstance<nb::callable>(build))
        throw nb::type_error("ViewBuilder.document_tabs: build must be callable as build(vb, name)");
    auto& names = *nb::cast<BoundList<std::string>&>(files).list;
    if (!title.is_none() && !nb::isinstance<nb::callable>(title))
        throw nb::type_error("ViewBuilder.document_tabs: title must be callable as title(name) -> str, or None");
    auto holder = std::make_shared<PyHolder>(std::move(build));
    auto titled = title.is_none() ? nullptr : std::make_shared<PyHolder>(std::move(title));
    auto handle = vb.tabs(*nb::cast<BoundTabs&>(shown).field, names,
                          // Built on the logic thread with the strip: take the GIL there. A failing title is the name.
                          [titled](const std::string& name) -> std::string {
                              if (!titled) return name;
                              nb::gil_scoped_acquire gil;
                              try { return nb::cast<std::string>(titled->obj(nb::cast(name))); }
                              catch (...) { report_python_callback_error(); return name; }
                          },
                          // Built on the logic thread when that tab is shown: take the GIL there.
                          [holder](ViewBuilder& inner, const std::string& name) {
                              nb::gil_scoped_acquire gil;
                              try { holder->obj(nb::cast(&inner, nb::rv_policy::reference), nb::cast(name)); }
                              catch (...) { report_python_callback_error(); }
                          });
    if (closable) std::move(handle).closable();
    if (reorderable) std::move(handle).reorderable();
}

// The keys of vb.shortcuts: {"Ctrl+D": fn}. The caller holds the GIL.
inline std::vector<prism::ui::KeyAction> key_actions_of(const nb::dict& keys) {
    std::vector<prism::ui::KeyAction> out;
    for (auto [name, fn] : keys) {
        const auto text = nb::cast<std::string>(name);
        const auto parsed = prism::ui::parse_shortcut(text);
        if (!parsed) throw nb::value_error(("shortcuts: unknown keys \"" + text + "\"").c_str());
        out.push_back({*parsed, [run = std::make_shared<PyHolder>(nb::borrow<nb::object>(fn))] {
            nb::gil_scoped_acquire gil;
            try { run->obj(); }
            catch (...) { report_python_callback_error(); }
        }});
    }
    return out;
}

// The same from a function giving the dict, called at each key press.
inline std::function<std::vector<prism::ui::KeyAction>()> python_key_actions(nb::object keys) {
    if (nb::isinstance<nb::dict>(keys)) return [fixed = key_actions_of(nb::cast<nb::dict>(keys))] { return fixed; };
    if (!nb::isinstance<nb::callable>(keys)) throw nb::type_error("shortcuts: expected a dict of keys to functions, or a function returning one");
    return [ask = std::make_shared<PyHolder>(std::move(keys))]() -> std::vector<prism::ui::KeyAction> {
        nb::gil_scoped_acquire gil;
        try { return key_actions_of(nb::cast<nb::dict>(ask->obj())); }
        catch (...) { report_python_callback_error(); }
        return {};
    };
}

// What a test asks where it is laid out (prism._rect, app.rect): a field's widget, a list or a tree.
inline const void* py_shown_by(nb::object h) {
    if (nb::isinstance<BoundList<int>>(h)) return nb::cast<BoundList<int>&>(h).list;
    if (nb::isinstance<BoundList<double>>(h)) return nb::cast<BoundList<double>&>(h).list;
    if (nb::isinstance<BoundList<std::string>>(h)) return nb::cast<BoundList<std::string>&>(h).list;
    if (nb::isinstance<BoundList<prism::ui::TonedText>>(h)) return nb::cast<BoundList<prism::ui::TonedText>&>(h).list;
    if (nb::isinstance<BoundTree>(h)) return nb::cast<BoundTree&>(h).ctrl;
    return py_field_of(h);   // a field's widget, or a TypeError
}
