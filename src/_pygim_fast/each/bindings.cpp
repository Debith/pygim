// each/bindings.cpp – pybind11 module definition
// ------------------------------------------------------
// This file *only* contains the binding glue.  All runtime logic lives in
// adapter.h so that this translation unit stays tiny and fast to
// compile.

#include <pybind11/pybind11.h>
#include "adapter.h"
#include "mass_produce.h"
#include "../errors/adapter.h"

namespace py = pybind11;

PYBIND11_MODULE(each, m) {
    pygim::errors::load();
    m.doc() = "One call across many objects: each, to the objects you have; mass_produce, making them";

    // ---------------------- Bind Proxy ---------------------- //
    py::class_<Proxy, std::shared_ptr<Proxy>>(m, "_Proxy", R"doc(
Lightweight helper returned by `each`.  Users never construct it directly;
Python code sees it only when doing `obj.each.attr` or `obj.each.method()`.
)doc")
        .def("__repr__", &Proxy::representation)
        .def("__getattr__", &Proxy::getattr)
        .def("__call__", &Proxy::call);

    // ---------------------- Bind Each ----------------------- //
    py::class_<Each>(m, "each", R"doc(
`each` can be used either as a *descriptor* (declare `each = each()` inside
an iterable class) or as a *factory* (`each(iterable)`).
)doc")
        .def(py::init<py::object>(), py::arg("iterable") = py::none())
        .def("__repr__", &Each::representation)
        .def("__getattr__", &Each::getattr)
        .def("__set_name__", &Each::set_name)
        .def("__get__", &Each::get);

    pygim::adapter::bind_mass_produce(m);
}
