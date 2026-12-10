#pragma once
// prism.Diagram: the handle for nodes::Diagram, a read-only board of cards and links (vb.diagram).

#include "common.hpp"
#include <nanobind/stl/map.h>
#include <prism/nodes/diagram.hpp>

// What the board and the Python handle share. The callbacks live here, not on the handle, so they
// last as long as the board does; the Diagram's std::functions only point at this state.
struct DiagramState {
    prism::nodes::Diagram diagram;
    PyHolder on_click, on_activate;

    DiagramState() {
        diagram.on_click = [this](prism::nodes::CardId id) { call(on_click, id); };
        diagram.on_activate = [this](prism::nodes::CardId id) { call(on_activate, id); };
    }

    static void call(PyHolder& slot, prism::nodes::CardId id) {
        if (!Py_IsInitialized()) return;
        nb::gil_scoped_acquire gil;
        const nb::object cb = slot.obj;   // a copy: the callback may set a new one
        if (!cb.is_valid() || cb.is_none()) return;
        try { cb(id); } catch (...) { report_python_callback_error(); }
    }
};

struct PyDiagram {
    std::shared_ptr<DiagramState> state = std::make_shared<DiagramState>();

    prism::nodes::Diagram& diagram() const { return state->diagram; }
    std::shared_ptr<prism::nodes::Diagram> shared_diagram() const {
        return std::shared_ptr<prism::nodes::Diagram>(state, &state->diagram);
    }

    template <typename Fn>
    void post(Fn fn) {
        auto d = &state->diagram;
        list_op_dispatch(state, [d, fn = std::move(fn)] { fn(*d); });
    }

    prism::nodes::CardId add(std::string title, std::string subtitle, std::string family, std::pair<float, float> at,
                             std::string tooltip) {
        auto d = &state->diagram;
        return dispatch_sync_read<prism::nodes::CardId>([=] {
            return d->add({.title = title, .subtitle = subtitle, .family = family,
                           .at = prism::core::Point{X{at.first}, Y{at.second}}, .tooltip = tooltip});
        });
    }

    std::vector<prism::nodes::CardId> cards() const {
        auto d = &state->diagram;
        return dispatch_sync_read<std::vector<prism::nodes::CardId>>([d] { return d->cards(); });
    }

    std::pair<float, float> position(prism::nodes::CardId id) const {
        auto d = &state->diagram;
        auto at = dispatch_sync_read<std::optional<std::pair<float, float>>>([d, id]() -> std::optional<std::pair<float, float>> {
            try {
                auto p = d->position(id);
                return std::pair{p.x.raw(), p.y.raw()};
            } catch (const std::out_of_range&) {
                return std::nullopt;
            }
        });
        if (!at) throw nb::index_error("Diagram.position: no such card");
        return *at;
    }

    int weight(prism::nodes::CardId from, prism::nodes::CardId to) const {
        auto d = &state->diagram;
        return dispatch_sync_read<int>([d, from, to] { return d->weight(from, to); });
    }

    // Under the GIL, which is also what the board's calls take: no posting needed.
    void on_click(nb::callable cb) { state->on_click.obj = std::move(cb); }
    void on_activate(nb::callable cb) { state->on_activate.obj = std::move(cb); }

    // simplify: a callback's references are visited and dropped here only; one closing over its own
    // board (not its handle) stays until the board goes.
    static int traverse(PyObject* self, visitproc visit, void* arg) {
        Py_VISIT(Py_TYPE(self));
        if (!nb::inst_ready(self)) return 0;
        auto& st = *nb::inst_ptr<PyDiagram>(self)->state;
        Py_VISIT(st.on_click.obj.ptr());
        Py_VISIT(st.on_activate.obj.ptr());
        return 0;
    }
    static int clear(PyObject* self) {
        if (!nb::inst_ready(self)) return 0;
        auto& st = *nb::inst_ptr<PyDiagram>(self)->state;
        st.on_click.obj.reset();
        st.on_activate.obj.reset();
        return 0;
    }
};

static PyType_Slot py_diagram_type_slots[] = {
    {Py_tp_traverse, (void*)PyDiagram::traverse},
    {Py_tp_clear, (void*)PyDiagram::clear},
    {0, nullptr},
};
