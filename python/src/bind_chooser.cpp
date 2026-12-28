// prism.Chooser: a popup to choose one thing by typing a part of its name.
#include "bindings.hpp"

void bind_chooser(nb::module_& m) {
    nb::class_<PyChooser>(m, "Chooser", nb::type_slots(chooser_type_slots),
                          "A popup to choose one thing by typing a part of its name, a command to run or a "
                          "file to open: shown with vb.chooser(chooser). open() asks; the rows holding the "
                          "typed letters in order are left, best first; Enter or a click takes one, Escape "
                          "none. Its functions are let go once it closes. Any thread: writes are posted to the logic thread, reads wait for it.")
        .def(nb::init<>())
        .def("open", &PyChooser::open, nb::arg("rows"), nb::arg("title") = "",
             "rows: a list of (text, fn), in their order until something is typed; fn of the row taken "
             "runs on the logic thread. A function instead: fn(typed) gives the rows each time the text "
             "changes, in the order it chooses. title: what is asked, over the rows.")
        .def("close", &PyChooser::close, "Closes it, with nothing chosen.")
        .def_prop_ro("is_open", &PyChooser::is_open, "Whether it is asking.");
}
