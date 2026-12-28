#pragma once
// prism.Chooser: the handle for widgets::Chooser, a popup to choose one thing by typing (vb.chooser).

#include "common.hpp"
#include "runtime.hpp"
#include "bound_handles.hpp"

#include <prism/widgets/chooser.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A row's function, run on the logic thread with its error going where the other callbacks' do.
inline void call_row(const PyHolder& held) {
    if (!Py_IsInitialized()) return;
    nb::gil_scoped_acquire gil;
    const nb::object chosen = held.obj;
    if (!chosen.is_valid()) return;
    try { chosen(); } catch (...) { report_python_callback_error(); }
}

// The rows of a list of (text, function) pairs; another shape is a TypeError. The caller holds the GIL.
inline std::vector<prism::widgets::Chooser::Row> chooser_rows(nb::handle given) {
    std::vector<prism::widgets::Chooser::Row> rows;
    for (nb::handle item : nb::iter(given)) {
        const nb::object row = nb::borrow<nb::object>(item);
        if ((!nb::isinstance<nb::tuple>(row) && !nb::isinstance<nb::list>(row)) || nb::len(row) != 2)
            throw nb::type_error("Chooser.open(): each row is (text, fn)");
        const nb::object chosen = nb::borrow<nb::object>(row[1]);
        if (!PyCallable_Check(chosen.ptr())) throw nb::type_error("Chooser.open(): a row's second is the function to run");
        rows.push_back({nb::cast<std::string>(row[0]),
                        [held = std::make_shared<PyHolder>(chosen)] { call_row(*held); }});
    }
    return rows;
}

// The rows find(typed) gives; one that raises has its error reported and leaves nothing to choose.
inline std::vector<prism::widgets::Chooser::Row> found_rows(const PyHolder& find, std::string_view typed) {
    if (!Py_IsInitialized()) return {};
    nb::gil_scoped_acquire gil;
    if (!find.obj.is_valid()) return {};
    try {
        return chooser_rows(find.obj(nb::cast(std::string(typed))));
    } catch (...) {
        report_python_callback_error();
        return {};
    }
}

struct PyChooser {
    std::shared_ptr<prism::widgets::Chooser> chooser = std::make_shared<prism::widgets::Chooser>();

    void open(nb::object rows, std::string title) {
        using Find = prism::widgets::Chooser::Find;
        if (PyCallable_Check(rows.ptr())) {
            auto held = std::make_shared<PyHolder>(rows);
            post([title = std::move(title), held](auto& shown) {
                shown.open(Find{[held](std::string_view typed) { return found_rows(*held, typed); }}, title);
            });
        } else {
            post([title = std::move(title), read = chooser_rows(rows)](auto& shown) { shown.open(read, title); });
        }
    }

    void close() { post([](auto& shown) { shown.close(); }); }

    [[nodiscard]] bool is_open() const {
        return dispatch_sync_read<bool>([shown = chooser.get()] { return shown->is_open(); });
    }

private:
    template <typename Change>
    void post(Change change) {
        list_op_dispatch(chooser, [shown = chooser.get(), change = std::move(change)] { change(*shown); });
    }
};
