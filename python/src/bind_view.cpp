// ViewBuilder.
#include "bindings.hpp"

void bind_view(nb::module_& m) {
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
                          nb::object drop, nb::object accepts, nb::object visible, bool focus_on_open) {
                auto place_widget = [&] {
                    if (drag.is_none() && drop.is_none()) return (void) py_widget_dispatch(vb, h);
                    vb.with_drag(py_drag_role(drag, drop, accepts), [&] { py_widget_dispatch(vb, h); });
                };
                auto place = [&] {
                    if (focus_on_open) vb.with_focus_on_open(place_widget);
                    else place_widget();
                };
                auto place_enabled = [&] {
                    if (enabled.is_none()) place();
                    else py_enabled_if(vb, enabled, place);
                };
                if (visible.is_none()) place_enabled();
                else py_visible_if(vb, visible, place_enabled);
            }, nb::arg("handle"), nb::arg("enabled") = nb::none(), nb::arg("drag") = nb::none(),
             nb::arg("drop") = nb::none(), nb::arg("accepts") = nb::none(), nb::arg("visible") = nb::none(),
             nb::arg("focus_on_open") = false,
             "Add the widget for a bound scalar/shared/derived/slider/checkbox/list handle. "
             "enabled: a bool field, derived bool or checkbox; while false the widget is greyed out "
             "and takes no input. visible: the same kinds; while false the widget is out of the layout "
             "(no space, no input). drag: a callable giving the Python object a drag from this "
             "widget carries (None: nothing to drag). drop: callable(value, x, y) for objects "
             "dropped here, of type accepts (a type or tuple of types; any object if None). focus_on_open: in a "
             "popup, this widget has the keyboard when it opens, not the first one: a form's main button.")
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
        .def("when_empty", [](ViewBuilder& vb, nb::object words) {
                if (nb::isinstance<nb::str>(words)) vb.when_empty(nb::cast<std::string>(words));
                else if (nb::isinstance<BoundLabel>(words)) vb.when_empty([said = nb::cast<BoundLabel&>(words).field] { return said->get().value; });
                else if (nb::isinstance<BoundField<std::string>>(words)) vb.when_empty([said = nb::cast<BoundField<std::string>&>(words).field] { return said->get(); });
                else throw nb::type_error("ViewBuilder.when_empty: words must be text, or a label or field of text");
             }, nb::arg("words"),
             "What the list, table, tree, text or log placed just before says, muted, while it has nothing in it: "
             "what will be there, and what brings it. A label or a field of text instead: what it says at that time. "
             "One whose filter hides every row says 'Nothing matches' by itself.")
        .def("list", [](ViewBuilder& vb, nb::object h, bool reorderable, bool selectable, bool follow_tail,
                        nb::object rows, std::optional<std::size_t> max_rows){
                py_list_dispatch(vb, h, reorderable, selectable, follow_tail, py_fit_rows(rows, max_rows, "ViewBuilder.list"));
             },
             nb::arg("handle"), nb::arg("reorderable") = false, nb::arg("selectable") = false,
             nb::arg("follow_tail") = false, nb::arg("rows") = nb::none(), nb::arg("max_rows") = nb::none(),
             "Add a list widget for a bound list handle (list_field()). reorderable: the user "
             "can drag rows to another place. selectable: a click or the arrow keys select a row, "
             "read and set through handle.selected (None: no row). follow_tail: rows appended while "
             "the last row shows scroll to the new last row, as in a terminal; scrolling up "
             "stops that until the user scrolls back down. rows=\"fit\": as tall as its rows, up to max_rows of "
             "them, then it scrolls; no room at all without rows (in a column). Without it, the room there is.")
        .def("document_tabs", [](ViewBuilder& vb, nb::object files, nb::object shown, nb::object build,
                                 bool closable, bool reorderable, nb::object title) {
                py_document_tabs_dispatch(vb, files, shown, build, closable, reorderable, std::move(title));
            }, nb::arg("files"), nb::arg("shown"), nb::arg("build"),
             nb::arg("closable") = true, nb::arg("reorderable") = true, nb::arg("title") = nb::none(),
             "An editor area as a tab strip: one tab per item of `files` (a list_field() of file "
             "names), the shown tab's page placed by build(vb, name). The shown handle's .value is "
             "the shown item. closable: each tab has a close button (and a middle click) that "
             "removes its item from the list; reorderable: a tab dragged along the bar moves its "
             "item there. Items added or removed show or hide a tab; the selection stays on its item. The shown page "
             "is kept, its widgets and their state (a transcript's scroll and selection), while the list changes around "
             "its item. title(name) -> str: the tab's text, the name if None; with it the items can be keys that never "
             "change (a session's id) while the title does: after a title changes, files.set(i, files.get(i)) shows it, "
             "and the page stays.")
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
                               nb::object preview_shown, bool read_only, bool fuzzy, bool minimap, bool grows, bool tinted,
                               const std::string& preview_button, bool line_numbers) {
                auto& doc = as_document(h, "ViewBuilder.code_editor").bound();
                if (!preview.is_none()) {
                    if (read_only) throw nb::value_error("code_editor(): read_only cannot be combined with preview");
                    if (!minimap) throw nb::value_error("code_editor(): minimap cannot be combined with preview");
                    if (!line_numbers) throw nb::value_error("code_editor(): line_numbers cannot be combined with preview");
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
                        vb.previewed_editor(doc, language, *nb::cast<BoundField<bool>&>(preview_shown).field, build, preview_button);
                    else
                        vb.previewed_editor(doc, language, nb::cast<bool>(preview_shown), build, preview_button);
                    return;
                }
                auto handle = vb.code_editor(doc, language, read_only);
                if (!minimap) std::move(handle).minimap(false);
                if (tinted) std::move(handle).tinted();
                if (!line_numbers) std::move(handle).line_numbers(false);
                if (fuzzy) std::move(handle).find(fuzzy_find_options());
                set_height(std::move(handle), rows, grows);
            }, nb::arg("handle"), nb::arg("language") = "", nb::arg("rows") = 0, nb::arg("preview") = nb::none(),
             nb::arg("preview_shown") = true, nb::arg("read_only") = false, nb::arg("fuzzy") = false,
             nb::arg("minimap") = true, nb::arg("grows") = false, nb::arg("tinted") = false,
             nb::arg("preview_button") = "Preview", nb::arg("line_numbers") = true,
             "Edit a document field as code: line numbers, the language's colors (\"python\", "
             "\"cpp\", \"sql\", \"json\", \"toml\", \"shell\"), Tab to indent, matching brackets. "
             "preview: preview(vb) builds a preview of the text beside the editor, in a split (a "
             "Markdown rendering, a graph); a Preview button in the editor's corner shows or hides it. "
             "preview_shown: a bool field (prism.field(True)) holding whether it shows, or where it "
             "starts. preview_button: the button's word; \"\" for none, when the program itself opens it. "
             "In the preview, vb.text_view(h, follow_editor=True) scrolls along with the editor. "
             "read_only: nothing edits (typing, paste, cut, delete); the caret, selection, copy, find, "
             "scrolling and gutter clicks work. Not with a preview (ValueError). Ctrl+F opens a find "
             "bar (Ctrl+H adds the replace row; F3, Alt+C case, Alt+W whole word, Alt+Z fuzzy); "
             "fuzzy=True starts its fuzzy toggle on (ValueError with a preview). minimap: the whole text "
             "small on the right (False with a preview: ValueError). tinted: on the theme's background for code, set "
             "apart from a page of texts it is among.")
        .def("scroll", [](ViewBuilder& vb, nb::callable fn, const std::string& scrollbar, std::optional<float> max_height) {
                 using prism::ui::ScrollBarPolicy;
                 const auto policy = scrollbar == "auto" ? ScrollBarPolicy::Auto
                                   : scrollbar == "always" ? ScrollBarPolicy::Always
                                   : scrollbar == "never" ? ScrollBarPolicy::Never
                                   : throw nb::value_error("scroll(): scrollbar is \"auto\", \"always\" or \"never\"");
                 if (max_height) vb.scroll(prism::core::Height{*max_height}, policy, [&] { fn(); });
                 else vb.scroll(policy, [&] { fn(); });
             }, nb::arg("fn"), nb::arg("scrollbar") = "auto", nb::arg("max_height") = nb::none(),
             "What fn() places, as tall as it needs to be, in an area that scrolls: a long form, or a page of "
             "editors with grows=True. scrollbar: \"auto\" over the content when it overflows, \"always\" in a strip "
             "of its own beside it, \"never\" for none. max_height: as tall as what fn() places up to that, "
             "scrolled past it, instead of the room there is.")
        .def("flow", [](ViewBuilder& vb, nb::callable fn, std::optional<float> max_height) {
                 if (max_height) vb.flow(prism::core::Height{*max_height}, [&] { fn(); });
                 else vb.flow([&] { fn(); });
             }, nb::arg("fn"), nb::arg("max_height") = nb::none(),
             "What fn() places side by side, onto a new line when the next one does not fit: a row of chips. "
             "As tall as its lines; with max_height, up to that, and scrolled past it.")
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
        .def("chooser", [](ViewBuilder& vb, nb::object h) {
                if (!nb::isinstance<PyChooser>(h)) throw nb::type_error("ViewBuilder.chooser: needs a prism.Chooser");
                vb.block(nb::cast<PyChooser&>(h).chooser);
            }, nb::arg("chooser"),
             "Show a prism.Chooser: a popup that asks one thing by typing a part of its name, opened "
             "by its open().")
        .def("canvas", [](ViewBuilder& vb, nb::object h){ py_canvas_dispatch(vb, h); }, nb::arg("handle"),
             "Add a canvas widget for a bound plot (plot_field()), image view (image_view()) or page view (page_view()).")
        .def("tree", [](ViewBuilder& vb, nb::object h, bool detail, bool filter, bool fuzzy, nb::object rows,
                        std::optional<std::size_t> max_rows){
                py_tree_dispatch(vb, h, detail, filter, fuzzy, py_fit_rows(rows, max_rows, "ViewBuilder.tree"));
             },
             nb::arg("handle"), nb::arg("detail") = true, nb::arg("filter") = false, nb::arg("fuzzy") = false,
             nb::arg("rows") = nb::none(), nb::arg("max_rows") = nb::none(),
             "Add a tree widget for a bound tree handle (tree_field()). ``detail=False`` shows the rows "
             "only, without the panel describing the selected row. ``filter=True``: a box above the "
             "rows; they show the nodes whose label holds every word typed there, and the nodes "
             "holding them (the handle's filter holds the text). ``fuzzy=True``: the Fuzzy button starts on "
             "(letters in order instead of substrings). rows=\"fit\" (with detail=False): as tall as its rows, "
             "up to max_rows of them, then it scrolls; no room at all without rows.")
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
        .def("gap", [](ViewBuilder& vb, float points) { vb.gap(points); }, nb::arg("points"),
             "A fixed gap along the current row or column.")
        .def("status_bar", [](ViewBuilder& vb, nb::callable fn) { vb.status_bar([&] { fn(); }); }, nb::arg("fn"),
             "A row of short status texts, usually last in the window.")
        .def("group", [](ViewBuilder& vb, std::string title, nb::callable fn) { vb.group(std::move(title), [&] { fn(); }); },
             nb::arg("title"), nb::arg("fn"), "Widgets that belong together, outlined, under a title.")
        .def("card", [](ViewBuilder& vb, nb::callable fn) { vb.card([&] { fn(); }); }, nb::arg("fn"),
             "A raised surface on its own background, outlined: what lies over other widgets.")
        .def("part", [](ViewBuilder& vb, nb::callable fn, nb::object chosen, nb::object note, nb::object on_press, nb::object reveal) {
                auto part = vb.part([&] { fn(); });
                if (!reveal.is_none()) {
                    if (!nb::isinstance<BoundField<int>>(reveal)) throw nb::type_error("ViewBuilder.part: reveal must be a field of an int");
                    std::move(part).reveal(*nb::cast<BoundField<int>&>(reveal).field);
                }
                if (!chosen.is_none()) with_py_flag("ViewBuilder.part: chosen", chosen, [&](auto& f) { std::move(part).chosen(f); });
                if (!note.is_none()) {
                    if (!nb::isinstance<BoundField<std::string>>(note)) throw nb::type_error("ViewBuilder.part: note must be a field of text");
                    std::move(part).note(*nb::cast<BoundField<std::string>&>(note).field);
                }
                if (!on_press.is_none())
                    std::move(part).on_press([holder = std::make_shared<PyHolder>(std::move(on_press))](int clicks) {
                        if (!Py_IsInitialized()) return;
                        nb::gil_scoped_acquire gil;
                        try { holder->obj(clicks); }
                        catch (...) { report_python_callback_error(); }
                    });
            }, nb::arg("fn"), nb::arg("chosen") = nb::none(), nb::arg("note") = nb::none(), nb::arg("on_press") = nb::none(), nb::arg("reveal") = nb::none(),
             "One of the parts of a page among which the user chooses (a notebook's cells): what fn() places, outlined. "
             "chosen: a bool field, a derived bool or a checkbox; a bar shows on its left while it is true. note: a field() "
             "of a few characters, shown in a margin on its left. on_press(clicks): called on the logic thread after each "
             "press in it, whatever it landed on; clicks is 2 for a double click. reveal: a field of an int, a count: each "
             "change of it scrolls the page to this part, to its top when it is taller than the page.")
        .def("with_corner", [](ViewBuilder& vb, nb::callable fn, nb::callable over) { vb.with_corner([&] { fn(); }, [&] { over(); }); },
             nb::arg("fn"), nb::arg("over"),
             "What fn() places and, over its top right corner, what over() places in a row, as big as it asks: the few "
             "tools of a part, shown while it is chosen (visible_if, in over).")
        .def("with_bar", [](ViewBuilder& vb, BoundFloatingBar& bar, nb::callable fn, nb::callable over) {
                vb.with_bar(*bar.field, [&] { fn(); }, [&] { over(); });
            }, nb::arg("bar"), nb::arg("fn"), nb::arg("over"),
             "What fn() places and, over it while bar.value is True, the tools over() places in a row: in the middle at the "
             "top until the user drags them elsewhere by their grip (a double click there brings them back). bar: a "
             "prism.floating_bar().")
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
