#pragma once

#include "core_utils.h"
#include <pybind11/pybind11.h>
#include <pybind11/functional.h>

namespace py = pybind11;

inline bool is_dunder(const py::str &attr) {
    std::string s = static_cast<std::string>(attr);
    return is_dunder(s);
}

inline bool is_generator(const py::object &instance) {
    static py::object generator_type = py::module::import("types").attr("GeneratorType");
    return py::isinstance(instance, generator_type);
}

namespace pygim::adapter {

/// A new list of `n` objects, the i-th whatever `make(i)` returns: a new reference, or null with
/// Python's error set, which reaches the caller and frees the ones made. Until every slot is filled
/// the collector does not track the list: it hands out what it tracks, and an empty slot crashes
/// whoever reads it. Signals are handled on the way, so Ctrl-C stops a long call.
///
///     filled_list(1000, [](py::ssize_t) { return py::cast(uuid::make()).release().ptr(); })
template <class Make>
py::list filled_list(py::ssize_t n, Make&& make) {
    constexpr py::ssize_t between_signals = 1024;   // objects
    auto out = py::reinterpret_steal<py::list>(PyList_New(n));
    if (!out) throw py::error_already_set();
    PyObject_GC_UnTrack(out.ptr());
    for (py::ssize_t i = 0; i < n; ++i) {
        PyObject* made = make(i);
        if (made == nullptr) throw py::error_already_set();
        PyList_SET_ITEM(out.ptr(), i, made);
        if (i % between_signals == between_signals - 1 && PyErr_CheckSignals() != 0) throw py::error_already_set();
    }
    PyObject_GC_Track(out.ptr());
    return out;
}

}  // namespace pygim::adapter
