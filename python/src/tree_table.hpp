#pragma once
// Python-backed tree sources and table data: PythonTreeSource, BoundTree/BoundTable, TreeHandle.

#include "common.hpp"
#include "bound_handles.hpp"

#include <charconv>

// Tree support — Python-backed TreeSource
struct PythonTreeSource {
    // Python-side node ids are signed ints (typically hash() values, which can be
    // negative); C++ stores them in the unsigned TreeNodeId. root_at/child_at cast
    // on the way in — cast back on the way out, or a negative hash reaches the
    // source as a huge unsigned int and misses every lookup (labels fall back to
    // std::to_string(id) and the tree renders giant integers).
    static int64_t to_py_id(prism::ui::TreeNodeId id) { return static_cast<int64_t>(id); }
    // The same the other way, for an id a source answers with.
    static prism::ui::TreeNodeId from_py_id(nb::handle id) { return static_cast<prism::ui::TreeNodeId>(nb::cast<int64_t>(id)); }

    // Calls the source's method `name` through `fn`, under the GIL, when it has one and it is not
    // None; an exception is reported and `fn` does not run. False: there was nothing to call. Every
    // callback below goes through it, so a source that raises, or that says "none" with None, costs
    // one node its data rather than the whole refresh.
    template <typename F>
    static bool call_python(const std::shared_ptr<nb::object>& held, const char* name, F&& fn) {
        nb::gil_scoped_acquire g;
        if (!held || !*held) return false;   // released (PySourceSlot's destructor): no source left
        try {
            if (!nb::hasattr(*held, name)) return false;
            nb::object method = held->attr(name);
            if (method.is_none()) return false;
            fn(method);
            return true;
        } catch (...) {
            report_python_callback_error();
            return false;
        }
    }
    // What `name` answers, as R; `fallback` when it has no such method, answers None, or raises.
    template <typename R, typename... Args>
    static R call(const std::shared_ptr<nb::object>& held, const char* name, R fallback, Args&&... args) {
        R out = std::move(fallback);
        call_python(held, name, [&](nb::object& method) { out = nb::cast<R>(method(std::forward<Args>(args)...)); });
        return out;
    }
    // The id `name` answers; none when it has no such method, answers None, or raises.
    template <typename... Args>
    static std::optional<prism::ui::TreeNodeId> call_id(const std::shared_ptr<nb::object>& held, const char* name, Args&&... args) {
        std::optional<prism::ui::TreeNodeId> out;
        call_python(held, name, [&](nb::object& method) {
            nb::object id = method(std::forward<Args>(args)...);
            if (!id.is_none()) out = from_py_id(id);
        });
        return out;
    }
    // The same, for a method that answers nothing.
    template <typename... Args>
    static void invoke(const std::shared_ptr<nb::object>& held, const char* name, Args&&... args) {
        call_python(held, name, [&](nb::object& method) { method(std::forward<Args>(args)...); });
    }
    // Whether the source has this method at all, and it is not None: what a callback is installed for
    // (a row then asks only the ones the source has).
    static bool has(const std::shared_ptr<nb::object>& held, const char* name) {
        nb::gil_scoped_acquire g;
        return held && *held && nb::hasattr(*held, name) && !held->attr(name).is_none();
    }

    // Takes the ONE shared holder for the source object (PySourceSlot::py_src_holder),
    // so resetting *holder to None (SlotTree::clear) also neutralizes these
    // callbacks — they dereference the same shared_ptr on every call.
    static prism::ui::TreeSource make(std::shared_ptr<nb::object> held) {
        prism::ui::TreeSource src;
        src.root_count = [held]() { return call<size_t>(held, "root_count", 0); };
        src.root_at = [held](size_t i) { return call_id(held, "root_at", i).value_or(0); };
        src.child_count = [held](prism::ui::TreeNodeId id) { return call<size_t>(held, "child_count", 0, to_py_id(id)); };
        src.child_at = [held](prism::ui::TreeNodeId id, size_t i) {
            return call_id(held, "child_at", to_py_id(id), i).value_or(0);
        };
        src.label = [held](prism::ui::TreeNodeId id) {
            return call<std::string>(held, "label", std::to_string(id), to_py_id(id));
        };
        src.has_children = [held](prism::ui::TreeNodeId id) { return call<bool>(held, "has_children", false, to_py_id(id)); };
        src.attributes = [held](prism::ui::TreeNodeId id) {
            std::vector<std::pair<std::string, std::string>> out;
            call_python(held, "attributes", [&](nb::object& method) {
                nb::object res = method(to_py_id(id));
                if (res.is_none()) return;
                for (auto kv : nb::cast<nb::dict>(res))
                    out.emplace_back(nb::cast<std::string>(kv.first), nb::cast<std::string>(kv.second));
            });
            return out;
        };
        if (has(held, "note"))
            src.note = [held](prism::ui::TreeNodeId id) {
                return call<std::optional<std::string>>(held, "note", std::nullopt, to_py_id(id)).value_or(std::string{});
            };
        if (has(held, "tone"))
            src.tone = [held](prism::ui::TreeNodeId id) {
                auto name = call<std::optional<std::string>>(held, "tone", std::nullopt, to_py_id(id));
                return name ? prism_py::tone_from_name(*name) : prism::ui::Tone::normal;
            };
        if (has(held, "label_tone"))
            src.label_tone = [held](prism::ui::TreeNodeId id) {
                auto name = call<std::optional<std::string>>(held, "label_tone", std::nullopt, to_py_id(id));
                return name ? prism_py::tone_from_name(*name) : prism::ui::Tone::normal;
            };
        if (has(held, "drag"))
            src.drag = [held](prism::ui::TreeNodeId id) -> std::any {
                std::any out;
                call_python(held, "drag", [&](nb::object& method) {
                    nb::object v = method(to_py_id(id));
                    if (!v.is_none()) out = PyDragValue{std::make_shared<PyHolder>(std::move(v))};
                });
                return out;
            };
        if (has(held, "bold"))
            src.bold = [held](prism::ui::TreeNodeId id) { return call<bool>(held, "bold", false, to_py_id(id)); };
        // optional icon
        src.icon = [held](prism::ui::TreeNodeId id) {
            return call<std::optional<std::string>>(held, "icon", std::nullopt, to_py_id(id));
        };
        add_edits(src, held);
        return src;
    }

    // A source with `checked` (and `set_checked`) gets checkboxes; one with `rename` renames in
    // place, refusing a name when it returns False (None accepts it, as for table cells).
    static void add_edits(prism::ui::TreeSource& src, const std::shared_ptr<nb::object>& held) {
        if (has(held, "checked")) {
            src.checked = [held](prism::ui::TreeNodeId id) {
                return call<std::optional<bool>>(held, "checked", std::nullopt, to_py_id(id));
            };
            src.set_checked = [held](prism::ui::TreeNodeId id, bool on) { invoke(held, "set_checked", to_py_id(id), on); };
        }
        if (has(held, "partly_checked"))
            src.partly_checked = [held](prism::ui::TreeNodeId id) { return call<bool>(held, "partly_checked", false, to_py_id(id)); };
        if (has(held, "parent"))
            src.parent = [held](prism::ui::TreeNodeId id) { return call_id(held, "parent", to_py_id(id)); };
        if (has(held, "rename"))
            src.rename = [held](prism::ui::TreeNodeId id, std::string_view text) {
                bool takes = false;
                call_python(held, "rename", [&](nb::object& method) {
                    nb::object r = method(to_py_id(id), std::string(text));
                    takes = r.is_none() || nb::cast<bool>(r);
                });
                return takes;
            };
        if (has(held, "actions")) {
            src.actions = [held](prism::ui::TreeNodeId id) {
                std::vector<std::string> glyphs;
                call_python(held, "actions", [&](nb::object& method) {
                    nb::object v = method(to_py_id(id));
                    if (v.is_none()) return;
                    for (auto e : nb::cast<nb::list>(v)) glyphs.push_back(nb::cast<std::string>(e));
                });
                return glyphs;
            };
            src.run_action = [held](prism::ui::TreeNodeId id, std::size_t index) {
                invoke(held, "run_action", to_py_id(id), index);
            };
        }
    }
};
// A slot over one Python source object (a tree's, a table's): the ONE holder the callbacks built
// from it capture, so that resetting it to None (clear) also neutralizes them — None is a safe
// no-op source, a null PyObject* is not.
struct PySourceSlot : SlotBase {
    std::shared_ptr<nb::object> py_src_holder;
    explicit PySourceSlot(nb::object py_obj) : py_src_holder(std::make_shared<nb::object>(std::move(py_obj))) {}
    void traverse(visitproc visit, void* arg) override {
        if (py_src_holder) if (PyObject* o = py_src_holder->ptr()) visit(o, arg);
    }
    void clear() override {
        if (py_src_holder) *py_src_holder = nb::none();
    }
    // A `keep` shared_ptr<SlotBase> captured by a posted/queued closure (see
    // list_op_dispatch/field_set_dispatch above) can be the reference that drops this slot to zero —
    // and the mutation queue itself is destroyed with the GIL released (model_app.hpp:190).
    // Releasing py_src_holder's PyObject* must still happen under the GIL when the interpreter is
    // alive; once it's gone, leak instead of decref'ing into a torn-down interpreter — see
    // release_py_object_guarded above. It is released here, ahead of the copies the slots' own
    // members hold, so what those leave behind is an empty object no callback can ask.
    ~PySourceSlot() override {
        if (py_src_holder) release_py_object_guarded(*py_src_holder);
    }
};
struct SlotTree : PySourceSlot {
    prism::ui::TreeController ctrl;
    explicit SlotTree(nb::object py_obj) : PySourceSlot(std::move(py_obj)), ctrl(PythonTreeSource::make(py_src_holder)) {}
    void build(ViewBuilder& vb) override { vb.tree(ctrl); }
};
// A table over a Python object with column_count(), row_count(), cell_text(row, col) and,
// optionally, header(col) (prism.TableSource). Called on the logic thread: each call takes the
// GIL. The ONE holder is shared with SlotTable, so clearing it to None neutralizes the calls.
struct PyTableData {
    std::shared_ptr<nb::object> held;
    mutable std::vector<std::string> headers;   // header() returns a view: kept here
    // cell_image paths, decoded once (cells are drawn on every repaint).
    mutable std::unordered_map<std::string, std::shared_ptr<const prism::render::Image>> images;
    size_t column_count() const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        return nb::hasattr(o, "column_count") ? nb::cast<size_t>(o.attr("column_count")()) : 0;
    }
    size_t row_count() const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        return nb::hasattr(o, "row_count") ? nb::cast<size_t>(o.attr("row_count")()) : 0;
    }
    std::string cell_text(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        return nb::hasattr(o, "cell_text") ? nb::cast<std::string>(nb::str(o.attr("cell_text")(r, c))) : std::string{};
    }
    // The GIL taken and the method looked up once, not once a cell: what makes a filter over many rows quick.
    std::vector<std::string> column_texts(size_t c, size_t first, size_t count) const {
        nb::gil_scoped_acquire g;
        std::vector<std::string> out(count);
        auto o = *held;
        if (!nb::hasattr(o, "cell_text")) return out;
        nb::object cell_text = o.attr("cell_text");
        nb::object column = nb::int_(c);
        for (size_t i = 0; i < count; ++i) out[i] = nb::cast<std::string>(nb::str(cell_text(first + i, column)));
        return out;
    }
    // sorted_rows(col, descending): every row number, in order; None, or no such method, the table sorts by the
    // texts. An exception is reported, and the table sorts.
    std::optional<std::vector<size_t>> sorted_rows(size_t c, bool descending) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "sorted_rows") || o.attr("sorted_rows").is_none()) return std::nullopt;
        try {
            nb::object rows = o.attr("sorted_rows")(c, descending);
            if (rows.is_none()) return std::nullopt;
            std::vector<size_t> out;
            for (auto row : nb::iter(rows)) out.push_back(nb::cast<size_t>(nb::int_(nb::borrow(row))));
            return out;
        } catch (...) {
            report_python_callback_error();
            return std::nullopt;
        }
    }
    std::string_view header(size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (headers.size() <= c) headers.resize(c + 1);
        headers[c] = nb::hasattr(o, "header") ? nb::cast<std::string>(nb::str(o.attr("header")(c))) : std::string{};
        return headers[c];
    }
    // Editable when the object has a set_cell(row, col, text); editable(col), if it has one,
    // narrows that to some columns.
    bool editable(size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "set_cell") || o.attr("set_cell").is_none()) return false;
        return !nb::hasattr(o, "editable") || nb::cast<bool>(o.attr("editable")(c));
    }
    // align_right(col): the column's text ends at its right edge (numbers); no such method, none.
    bool align_right(size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        return nb::hasattr(o, "align_right") && !o.attr("align_right").is_none() && nb::cast<bool>(o.attr("align_right")(c));
    }
    // column_width(col): the column's width in pixels until the user drags its edge; 0 or None, or no
    // such method, the table's choice.
    float column_width(size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "column_width") || o.attr("column_width").is_none()) return 0.f;
        nb::object width = o.attr("column_width")(c);
        return width.is_none() ? 0.f : nb::cast<float>(width);
    }
    // cell_check(row, col): True or False draws a checkbox (a click hands set_cell "true" or
    // "false"); None, or no such method, a plain cell.
    std::optional<bool> cell_check(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "cell_check") || o.attr("cell_check").is_none()) return std::nullopt;
        auto v = o.attr("cell_check")(r, c);
        if (v.is_none()) return std::nullopt;
        return nb::cast<bool>(v);
    }
    // cell_choices(row, col): the values an editable cell takes, shown as a drop-down list; None,
    // or no such method, free text. An exception is reported and leaves the cell free text.
    std::vector<std::string> cell_choices(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "cell_choices") || o.attr("cell_choices").is_none()) return {};
        try {
            auto v = o.attr("cell_choices")(r, c);
            if (v.is_none() || nb::isinstance<nb::str>(v) || nb::isinstance<nb::bytes>(v)) return {};   // a bare str would give its letters
            std::vector<std::string> out;
            for (auto item : nb::iter(v)) out.push_back(nb::cast<std::string>(nb::str(item)));
            return out;
        } catch (...) {
            report_python_callback_error();
            return {};
        }
    }
    // cell_image(row, col): the path of an icon drawn before the text, or None. A file that
    // cannot be read shows no icon.
    std::shared_ptr<const prism::render::Image> cell_image(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "cell_image") || o.attr("cell_image").is_none()) return nullptr;
        auto v = o.attr("cell_image")(r, c);
        if (v.is_none()) return nullptr;
        auto path = nb::cast<std::string>(v);
        if (auto it = images.find(path); it != images.end()) return it->second;
        auto loaded = prism::render::load_image(path, Size{Width{16}, Height{16}});
        return images[path] = loaded ? *loaded : nullptr;
    }
    // cell_fill(row, col): None, or a colour behind the text, "#RRGGBB" or "#RRGGBBAA". An exception is
    // reported and the cell has none.
    std::optional<prism::core::Color> cell_fill(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "cell_fill") || o.attr("cell_fill").is_none()) return std::nullopt;
        try {
            auto v = o.attr("cell_fill")(r, c);
            if (v.is_none()) return std::nullopt;
            return color_with_alpha(nb::cast<std::string>(v));
        } catch (...) {
            report_python_callback_error();
            return std::nullopt;
        }
    }
    static prism::core::Color color_with_alpha(const std::string& s) {
        auto color = prism::ui::color_detail::parse_hex(std::string_view{s}.substr(0, 7));
        if (color && s.size() == 9) {
            const auto [end, err] = std::from_chars(s.data() + 7, s.data() + 9, color->a, 16);
            if (err == std::errc{} && end == s.data() + 9) return *color;
        }
        if (!color || s.size() != 7 || s[0] != '#') throw nb::value_error("cell_fill: expected \"#RRGGBB\" or \"#RRGGBBAA\"");
        return *color;
    }
    // cell_tooltip(row, col): what the pointer resting on the cell says; None or "", its text when it is cut.
    std::string cell_tooltip(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "cell_tooltip") || o.attr("cell_tooltip").is_none()) return {};
        try {
            auto v = o.attr("cell_tooltip")(r, c);
            return v.is_none() ? std::string{} : nb::cast<std::string>(nb::str(v));
        } catch (...) {
            report_python_callback_error();
            return {};
        }
    }
    // An outline: row_depth(row) -> int (0: the top; the deeper rows after a row are its children), row_open(row) ->
    // bool (none: all open) and set_row_open(row, open), which the arrow and Left/Right call. Without row_depth: flat.
    bool folds() const {
        nb::gil_scoped_acquire g;
        return nb::hasattr(*held, "row_depth") && !held->attr("row_depth").is_none();
    }
    int row_depth(size_t r) const {
        nb::gil_scoped_acquire g;
        try {
            return nb::cast<int>(held->attr("row_depth")(r));
        } catch (...) {
            report_python_callback_error();
            return 0;
        }
    }
    bool row_open(size_t r) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "row_open")) return true;
        try {
            return nb::cast<bool>(o.attr("row_open")(r));
        } catch (...) {
            report_python_callback_error();
            return true;
        }
    }
    void set_row_open(size_t r, bool open) {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "set_row_open")) return;
        try {
            o.attr("set_row_open")(r, open);
        } catch (...) {
            report_python_callback_error();
        }
    }
    // cell_graph(row, col): None, or a dict of dot, color, tone, hollow, pulse, lines [(from, to, span, color[, tone])]
    // and labels [(text, color[, tone])]: a tone's name ("error", "info"...) instead of the colour number. An exception
    // is reported and the cell has only its text.
    prism::ui::CellGraph cell_graph(size_t r, size_t c) const {
        nb::gil_scoped_acquire g;
        auto o = *held;
        if (!nb::hasattr(o, "cell_graph") || o.attr("cell_graph").is_none()) return {};
        try {
            auto v = o.attr("cell_graph")(r, c);
            return v.is_none() ? prism::ui::CellGraph{} : graph_from(nb::cast<nb::dict>(v));
        } catch (...) {
            report_python_callback_error();
            return {};
        }
    }
    static std::optional<prism::ui::Tone> tone_in(nb::object name) {
        if (name.is_none()) return std::nullopt;
        return prism_py::tone_from_name(nb::cast<std::string>(name));
    }
    static prism::ui::CellGraph graph_from(const nb::dict& d) {
        using prism::ui::LaneSpan;
        prism::ui::CellGraph out;
        if (d.contains("dot")) out.dot = nb::cast<int>(d["dot"]);
        if (d.contains("color")) out.color = nb::cast<int>(d["color"]);
        if (d.contains("hollow")) out.hollow = nb::cast<bool>(d["hollow"]);
        if (d.contains("pulse")) out.pulse = nb::cast<bool>(d["pulse"]);
        out.tone = tone_in(d.contains("tone") ? nb::object(d["tone"]) : nb::none());
        if (d.contains("lines"))
            for (auto item : nb::iter(d["lines"])) {
                const auto t = nb::cast<nb::tuple>(item);
                if (t.size() != 4 && t.size() != 5) throw nb::value_error("cell_graph: a line is (from, to, span, color[, tone])");
                const auto span = nb::cast<std::string>(t[2]);
                if (span != "through" && span != "above" && span != "below")
                    throw nb::value_error("cell_graph: a line's span is \"through\", \"above\" or \"below\"");
                out.lines.push_back({nb::cast<int>(t[0]), nb::cast<int>(t[1]),
                                     span == "above" ? LaneSpan::above : span == "below" ? LaneSpan::below : LaneSpan::through,
                                     nb::cast<int>(t[3]), tone_in(t.size() == 5 ? nb::object(t[4]) : nb::none())});
            }
        if (d.contains("labels"))
            for (auto item : nb::iter(d["labels"])) {
                const auto t = nb::cast<nb::tuple>(item);
                if (t.size() != 2 && t.size() != 3) throw nb::value_error("cell_graph: a label is (text, color[, tone])");
                out.labels.push_back({nb::cast<std::string>(t[0]), nb::cast<int>(t[1]), tone_in(t.size() == 3 ? nb::object(t[2]) : nb::none())});
            }
        return out;
    }
    // set_cell's answer: False refuses the text (the editor stays open); None or anything else
    // takes it. An exception is reported and refuses it.
    bool set_cell(size_t r, size_t c, std::string_view text) {
        nb::gil_scoped_acquire g;
        try {
            auto res = held->attr("set_cell")(r, c, std::string(text));
            return !(nb::isinstance<nb::bool_>(res) && !nb::cast<bool>(res));
        } catch (...) {
            report_python_callback_error();
            return false;
        }
    }
};

struct SlotTable : PySourceSlot {
    PyTableData data;
    Field<std::int64_t> revision{0};   // refresh() bumps it: the table re-reads the source
    Field<std::vector<std::size_t>> columns{};   // the columns shown, in order; empty: all
    Field<std::string> filter{};   // the filter box's text, when the view shows one
    Field<bool> filter_fuzzy{};    // its Fuzzy button
    bool fuzzy_seeded = false;     // vb.table(fuzzy=True) runs on every view build: seed it once
    Field<std::optional<prism::ui::SortSpec>> sort{};
    bool sort_seeded = false;      // the same, for sort_column: a rebuilt view keeps the user's sort
    Field<std::vector<std::size_t>> selection{};   // the selected rows, in the source
    Field<std::optional<std::size_t>> to_reveal{};
    prism::core::SenderHub<std::size_t> activated;
    prism::core::SenderHub<std::size_t, std::size_t> cell_clicked;
    explicit SlotTable(nb::object py_obj)
        : PySourceSlot(std::move(py_obj)), data{py_src_holder, {}, {}} {}
    ViewBuilder::TableBuilder place(ViewBuilder& vb) {
        auto t = vb.table(data);
        t.depends_on(revision).columns(columns).sort(sort).selection(selection).reveal(to_reveal).on_activate([this](std::size_t row) { activated.emit(row); });
        t.on_cell_click([this](prism::ui::CellPlace cell) { cell_clicked.emit(cell.row, cell.column); });
        return t;
    }
    void build(ViewBuilder& vb) override { place(vb); }
};

struct BoundTable {
    std::shared_ptr<SlotBase> owner;
    SlotTable* slot = nullptr;
    void refresh() {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s] {
            s->revision.set(s->revision.get() + 1);
            s->data.images.clear();   // a file that could not be read then may be there now
        });
    }
    using Sort = std::optional<std::pair<std::size_t, bool>>;   // the column, descending
    Sort get_sort() const {
        if (!slot) return {};
        auto* s = slot;
        return dispatch_sync_read<Sort>([s]() -> Sort {
            const auto spec = s->sort.get();
            return spec ? Sort{{spec->column, spec->descending}} : std::nullopt;
        });
    }
    void set_sort(Sort by) {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s, by] {
            s->sort.set(by ? std::optional{prism::ui::SortSpec{by->first, by->second}} : std::nullopt);
        });
    }
    Connection observe_activate(nb::callable cb) {
        if (!slot) throw nb::value_error("observe_activate(): handle is not bound to a Model");
        auto c = slot->activated.connect(WeakCallback(cb));
        if (owner) c.keep_alive(owner);
        return c;
    }
    Connection observe_cell_click(nb::callable cb) {
        if (!slot) throw nb::value_error("observe_cell_click(): handle is not bound to a Model");
        auto c = slot->cell_clicked.connect(WeakCallback(cb));
        if (owner) c.keep_alive(owner);
        return c;
    }
    std::vector<std::size_t> get_selection() const {
        if (!slot) return {};
        auto* s = slot;
        return dispatch_sync_read<std::vector<std::size_t>>([s] { return s->selection.get(); });
    }
    void set_selection(std::vector<std::size_t> rows) {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s, rows = std::move(rows)] { s->selection.set(rows); });
    }
    void reveal(std::size_t row) {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s, row] { s->to_reveal.set(row); });
    }
    Connection observe_selection(nb::callable cb) {
        if (!slot) throw nb::value_error("observe_selection(): handle is not bound to a Model");
        auto c = slot->selection.on_change().connect(WeakCallback(cb));
        if (owner) c.keep_alive(owner);
        return c;
    }
    std::vector<std::size_t> get_columns() const {
        if (!slot) return {};
        auto* s = slot;
        return dispatch_sync_read<std::vector<std::size_t>>([s] { return s->columns.get(); });
    }
    std::string get_filter() const {
        if (!slot) return {};
        auto* s = slot;
        return dispatch_sync_read<std::string>([s] { return s->filter.get(); });
    }
    void set_filter(std::string text) {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s, text = std::move(text)] { s->filter.set(text); });
    }
    bool get_filter_fuzzy() const {
        if (!slot) return false;
        auto* s = slot;
        return dispatch_sync_read<bool>([s] { return s->filter_fuzzy.get(); });
    }
    void set_filter_fuzzy(bool on) {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s, on] { s->filter_fuzzy.set(on); });
    }
    void set_columns(std::vector<std::size_t> shown) {
        if (!slot) return;
        auto* s = slot;
        list_op_dispatch(owner, [s, shown = std::move(shown)] { s->columns.set(shown); });
    }
};

// The posted reader may run on the logic thread after the interpreter is finalized
// (see try_post_via_handle_impl's drain path), so it must not construct any nb::
// object — TreeRow is plain C++ data, safe to copy there. The namedtuple
// conversion happens back on the calling (GIL-holding) thread, in *_to_pylist below.
inline std::vector<prism::ui::TreeRow> snapshot_tree_rows(const prism::ui::TreeController* p) {
    std::vector<prism::ui::TreeRow> out;
    out.reserve(p->rows.size());
    for (size_t i = 0; i < p->rows.size(); ++i) out.push_back(p->rows[i]);
    return out;
}
// rows() returns a list of this namedtuple (label, depth, has_children, expanded,
// selected, checked, note) rather than anonymous dicts, so rows[0].label works. Created in
// NB_MODULE; deliberately leaked — a static nb::object would decref at static
// destruction, possibly after interpreter finalization.
inline nb::object* g_tree_row_type = nullptr;
inline nb::list tree_rows_to_pylist(const std::vector<prism::ui::TreeRow>& rows) {
    nb::list out;
    for (auto& r : rows) {
        out.append((*g_tree_row_type)(
            nb::str(r.label.c_str()), nb::int_(r.depth), nb::bool_(r.has_children),
            nb::bool_(r.expanded), nb::bool_(r.selected),
            r.checked ? nb::object(nb::bool_(*r.checked)) : nb::none(), nb::str(r.note.c_str())));
    }
    return out;
}
struct BoundTree {
    std::shared_ptr<SlotBase> owner;
    prism::ui::TreeController* ctrl = nullptr;
    bool fuzzy_seeded = false;   // vb.tree(fuzzy=True) runs on every view build: seed it once
    void refresh(){ if(ctrl){ auto* p=ctrl; list_op_dispatch(owner, [p](){ p->refresh(); }); } }
    nb::list rows(){
        if(!ctrl) return nb::list();
        auto* p = ctrl;
        auto snapshot = dispatch_sync_read<std::vector<prism::ui::TreeRow>>([p](){ return snapshot_tree_rows(p); });
        return tree_rows_to_pylist(snapshot);
    }
    void expand(prism::ui::TreeNodeId id){ if(ctrl){ auto* p=ctrl; list_op_dispatch(owner, [p, id](){ p->expand(id); }); } }
    void expand_all(std::vector<prism::ui::TreeNodeId> ids){
        if(ctrl){ auto* p=ctrl; list_op_dispatch(owner, [p, ids = std::move(ids)](){ p->expand_all(ids); }); }
    }
    void collapse(prism::ui::TreeNodeId id){ if(ctrl){ auto* p=ctrl; list_op_dispatch(owner, [p, id](){ p->collapse(id); }); } }
    void reveal(prism::ui::TreeNodeId id){ if(ctrl){ auto* p=ctrl; list_op_dispatch(owner, [p, id](){ p->reveal(id); }); } }
    bool is_expanded(prism::ui::TreeNodeId id) const {
        if (!ctrl) return false;
        auto* p = ctrl;
        return dispatch_sync_read<bool>([p, id] { return p->is_expanded(id); });
    }
    std::string get_filter() const {
        if (!ctrl) return {};
        auto* p = ctrl;
        return dispatch_sync_read<std::string>([p] { return p->filter.get().value; });
    }
    void set_filter(std::string text) {
        if (!ctrl) return;
        auto* p = ctrl;
        list_op_dispatch(owner, [p, text = std::move(text)] {
            auto box = p->filter.get();
            box.value = text;
            p->filter.set(box);
        });
    }
    bool get_filter_fuzzy() const {
        if (!ctrl) return false;
        auto* p = ctrl;
        return dispatch_sync_read<bool>([p] { return p->filter_fuzzy.get(); });
    }
    void set_filter_fuzzy(bool on) {
        if (!ctrl) return;
        auto* p = ctrl;
        list_op_dispatch(owner, [p, on] { p->filter_fuzzy.set(on); });
    }
    // The current node and every selected one (Ctrl/Shift-click, Shift+arrows), in row order.
    std::optional<prism::ui::TreeNodeId> get_selected() const {
        if (!ctrl) return std::nullopt;
        auto* p = ctrl;
        return dispatch_sync_read<std::optional<prism::ui::TreeNodeId>>([p] { return p->selected.get(); });
    }
    void set_selected(std::optional<prism::ui::TreeNodeId> id) {
        if (!ctrl) return;
        auto* p = ctrl;
        list_op_dispatch(owner, [p, id] { p->selected.set(id); });
    }
    std::vector<prism::ui::TreeNodeId> selection() const {
        if (!ctrl) return {};
        auto* p = ctrl;
        return dispatch_sync_read<std::vector<prism::ui::TreeNodeId>>([p] { return p->selection.get(); });
    }
    Connection observe_selection(nb::callable cb) {
        if (!ctrl) throw nb::value_error("observe_selection(): handle is not bound to a Model");
        auto c = ctrl->selection.on_change().connect(WeakCallback(cb));
        if (owner) c.keep_alive(owner);
        return c;
    }
    // A double click or Enter on a row: the node was opened, not merely selected.
    Connection observe_activate(nb::callable cb) {
        if (!ctrl) throw nb::value_error("observe_activate(): handle is not bound to a Model");
        // simplify: set from the calling thread, which is safe before the app runs (where views
        // connect it); a later call could race a double click being handled.
        ctrl->double_click_activates = true;
        auto c = ctrl->activated.connect(WeakCallback(cb));
        if (owner) c.keep_alive(owner);
        return c;
    }
};
struct TreeHandle {
    std::shared_ptr<nb::object> py_src_holder;
    std::shared_ptr<prism::ui::TreeController> ctrl;
    TreeHandle(nb::object py_obj)
        : py_src_holder(std::make_shared<nb::object>(std::move(py_obj))),
          ctrl(std::make_shared<prism::ui::TreeController>(PythonTreeSource::make(py_src_holder))) {}
    ~TreeHandle() { if (py_src_holder) release_py_object_guarded(*py_src_holder); }
    // The source is a Python object the controller's callbacks hold, so the cyclic GC has to see it:
    // a source that refers back to its handle (a bound method of an object that keeps it) is
    // otherwise a cycle no GC can break — the same reason SlotTree and SlotTable have these.
    static int traverse(PyObject* self, visitproc visit, void* arg) {
        Py_VISIT(Py_TYPE(self));
        if (!nb::inst_ready(self)) return 0;
        const auto& h = *nb::inst_ptr<TreeHandle>(self);
        if (h.py_src_holder) Py_VISIT(h.py_src_holder->ptr());
        return 0;
    }
    static int clear(PyObject* self) {
        if (!nb::inst_ready(self)) return 0;
        const auto& h = *nb::inst_ptr<TreeHandle>(self);
        if (h.py_src_holder) *h.py_src_holder = nb::none();
        return 0;
    }
};
inline PyType_Slot tree_handle_type_slots[] = {
    {Py_tp_traverse, (void*)TreeHandle::traverse},
    {Py_tp_clear, (void*)TreeHandle::clear},
    {0, nullptr},
};
