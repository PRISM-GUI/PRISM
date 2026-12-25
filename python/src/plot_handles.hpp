#pragma once
// The plot handles: BoundPlot (a Model's plot field) and PlotHandle (a plot of its own). Their
// methods are the same (plot_bound.hpp).

#include "bound_handles.hpp"
#include "plot_model.hpp"

struct PlotOps {
    using PyPlot = prism_py::PyPlot;

    std::shared_ptr<void> owner;   // keeps the plot alive in posted operations
    PyPlot* plot = nullptr;

    void post(std::function<void(PyPlot&)> change) const {
        if (plot) list_op_dispatch(owner, [p = plot, change = std::move(change)] { change(*p); });
    }
    template <typename T>
    T read(std::function<T(const PyPlot&)> reader) const {
        return plot ? dispatch_sync_read<T>([p = plot, &reader] { return reader(*p); }) : T{};
    }
};

struct BoundPlot : PlotOps {};

struct PlotHandle : PlotOps {
    PlotHandle() {
        auto own = std::make_shared<PyPlot>();
        plot = own.get();
        owner = std::move(own);
    }
};
