#pragma once
// prism.Chooser: the handle for widgets::Chooser, a popup to choose one thing by typing (vb.chooser).

#include "common.hpp"
#include "runtime.hpp"
#include "bound_handles.hpp"

#include <prism/widgets/chooser.hpp>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

// The Python functions a chooser holds, where the cyclic GC can be told of them: a row's is often a
// method of the model that shows the chooser, which would keep both for ever.
class HeldCalls : public std::enable_shared_from_this<HeldCalls> {
public:
    std::shared_ptr<PyHolder> hold(nb::object call) {
        auto held = std::make_shared<Held>(shared_from_this(), std::move(call));
        PyHolder* holder = &held->holder;
        return {std::move(held), holder};
    }

    int traverse(visitproc visit, void* arg) {
        std::lock_guard<std::mutex> lk(mutex_);
        for (PyHolder* holder : holders_) Py_VISIT(holder->obj.ptr());
        return 0;
    }

    void clear() {
        std::vector<nb::object> gone;   // released once the lock is: that may run any code
        std::lock_guard<std::mutex> lk(mutex_);
        for (PyHolder* holder : holders_) gone.push_back(std::move(holder->obj));
    }

private:
    struct Held {
        std::shared_ptr<HeldCalls> among;
        PyHolder holder;
        Held(std::shared_ptr<HeldCalls> calls, nb::object call) : among(std::move(calls)), holder(std::move(call)) {
            std::lock_guard<std::mutex> lk(among->mutex_);
            among->holders_.insert(&holder);
        }
        ~Held() {
            std::lock_guard<std::mutex> lk(among->mutex_);
            among->holders_.erase(&holder);
        }
    };

    std::mutex mutex_;
    std::unordered_set<PyHolder*> holders_;
};

// A row's function, run on the logic thread with its error going where the other callbacks' do.
inline void call_row(const PyHolder& held) {
    if (!Py_IsInitialized()) return;
    nb::gil_scoped_acquire gil;
    const nb::object chosen = held.obj;
    if (!chosen.is_valid()) return;
    try { chosen(); } catch (...) { report_python_callback_error(); }
}

// The rows of a list of (text, function) pairs; another shape is a TypeError. The caller holds the GIL.
inline std::vector<prism::widgets::Chooser::Row> chooser_rows(nb::handle given, HeldCalls& calls) {
    std::vector<prism::widgets::Chooser::Row> rows;
    for (nb::handle item : nb::iter(given)) {
        const nb::object row = nb::borrow<nb::object>(item);
        if ((!nb::isinstance<nb::tuple>(row) && !nb::isinstance<nb::list>(row)) || nb::len(row) != 2)
            throw nb::type_error("Chooser.open(): each row is (text, fn)");
        const nb::object chosen = nb::borrow<nb::object>(row[1]);
        if (!PyCallable_Check(chosen.ptr())) throw nb::type_error("Chooser.open(): a row's second is the function to run");
        rows.push_back({nb::cast<std::string>(row[0]),
                        [held = calls.hold(chosen)] { call_row(*held); }});
    }
    return rows;
}

// The rows find(typed) gives; one that raises has its error reported and leaves nothing to choose.
inline std::vector<prism::widgets::Chooser::Row> found_rows(const PyHolder& find, std::string_view typed, HeldCalls& calls) {
    if (!Py_IsInitialized()) return {};
    nb::gil_scoped_acquire gil;
    if (!find.obj.is_valid()) return {};
    try {
        return chooser_rows(find.obj(nb::cast(std::string(typed))), calls);
    } catch (...) {
        report_python_callback_error();
        return {};
    }
}

struct PyChooser {
    std::shared_ptr<prism::widgets::Chooser> chooser = std::make_shared<prism::widgets::Chooser>();
    std::shared_ptr<HeldCalls> calls = std::make_shared<HeldCalls>();

    void open(nb::object rows, std::string title) {
        using Find = prism::widgets::Chooser::Find;
        if (PyCallable_Check(rows.ptr())) {
            post([title = std::move(title), held = calls->hold(rows), calls = calls](auto& shown) {
                shown.open(Find{[held, calls](std::string_view typed) { return found_rows(*held, typed, *calls); }}, title);
            });
        } else {
            post([title = std::move(title), read = chooser_rows(rows, *calls)](auto& shown) { shown.open(read, title); });
        }
    }

    void close() { post([](auto& shown) { shown.close(); }); }

    // Whether this handle alone keeps the chooser: a view that shows it still needs what it holds.
    [[nodiscard]] bool alone() const { return chooser.use_count() == 1; }

    [[nodiscard]] bool is_open() const {
        return dispatch_sync_read<bool>([shown = chooser.get()] { return shown->is_open(); });
    }

private:
    template <typename Change>
    void post(Change change) {
        list_op_dispatch(chooser, [shown = chooser.get(), change = std::move(change)] { change(*shown); });
    }
};

inline int chooser_tp_traverse(PyObject* self, visitproc visit, void* arg) {
    Py_VISIT(Py_TYPE(self));
    if (!nb::inst_ready(self)) return 0;   // its constructor has not run yet
    const auto& shown = *nb::inst_ptr<PyChooser>(self);
    return shown.alone() ? shown.calls->traverse(visit, arg) : 0;
}

inline int chooser_tp_clear(PyObject* self) {
    if (!nb::inst_ready(self)) return 0;
    const auto& shown = *nb::inst_ptr<PyChooser>(self);
    if (shown.alone()) shown.calls->clear();
    return 0;
}

inline PyType_Slot chooser_type_slots[] = {
    {Py_tp_traverse, (void*)chooser_tp_traverse},
    {Py_tp_clear, (void*)chooser_tp_clear},
    {0, nullptr},
};
