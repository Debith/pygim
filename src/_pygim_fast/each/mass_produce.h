#pragma once
// each/mass_produce.h — pygim.mass_produce(cls, n, *args, into=list, **kwargs): n objects from one
// call (docs/design/mass_produce.md).
//
//     mass_produce(Order, 1000, "EUR")          [Order("EUR"), …], 1000 calls
//     mass_produce(Uuid, 1000)                  Uuid's own way, its __mass_produce__ hook
//     mass_produce(Uuid, 1000, into=bytes)      the same hook, writing 16 000 bytes
//
// The loop is C's, so each call costs the class and nothing for the bytecode around it. The hook is
// the class's own, never an inherited one: it makes the class it was written for.

#include <cstddef>
#include <string>
#include <vector>

#include <pybind11/pybind11.h>

#include "../errors/adapter.h"

namespace pygim::adapter {

namespace mass_detail {
namespace py = pybind11;

inline constexpr const char* hook_name = "__mass_produce__";

inline std::string type_name(const py::handle& h) { return py::str(py::type::of(h).attr("__name__")); }
inline bool is_type(const py::handle& h, PyTypeObject& type) { return h.ptr() == reinterpret_cast<PyObject*>(&type); }

/// How many: an int of 0 or more.
inline py::ssize_t count_of(const py::object& n) {
    if (!PyIndex_Check(n.ptr()))
        errors::raise(&errors::table::argument_error, "mass_produce() takes a count, an int, not " + type_name(n));
    const py::ssize_t count = PyNumber_AsSsize_t(n.ptr(), PyExc_OverflowError);
    if (count == -1 && PyErr_Occurred()) {
        py::error_already_set e;
        if (!e.matches(PyExc_OverflowError)) throw e;
        errors::raise(&errors::table::invalid_value_error, "a count is 0 or more and fits a list, not " + std::string(py::repr(n)));
    }
    if (count < 0) errors::raise(&errors::table::invalid_value_error, "a count is 0 or more, not " + std::to_string(count));
    return count;
}

/// The hook `cls` defines itself, or none. An inherited hook makes the parent, so it does not count;
/// an instance is called, whatever its class defines.
inline py::object own_hook(const py::object& cls) {
    if (!PyType_Check(cls.ptr()) || !cls.attr("__dict__").contains(hook_name)) return py::none();
    return cls.attr(hook_name);
}

/// `n` calls of `cls`, each with the same arguments, their results in a list.
inline py::list call_many(const py::object& cls, py::ssize_t n, const py::args& args, const py::kwargs& kwargs) {
    // One vectorcall frame for every call: the slot before the arguments is the callee's to borrow.
    std::vector<PyObject*> frame;
    frame.reserve(1 + args.size() + kwargs.size());
    frame.push_back(nullptr);
    for (const py::handle a : args) frame.push_back(a.ptr());
    py::object names;
    if (!kwargs.empty()) {
        py::tuple keys(kwargs.size());
        std::size_t i = 0;
        for (const auto& [key, value] : kwargs) {
            keys[i++] = key;
            frame.push_back(value.ptr());
        }
        names = keys;
    }

    auto out = py::reinterpret_steal<py::list>(PyList_New(n));
    if (!out) throw py::error_already_set();
    // Until it is full the list has empty slots, so the collector, which hands out what it tracks, must not.
    PyObject_GC_UnTrack(out.ptr());
    constexpr py::ssize_t between_signals = 1024;   // Ctrl-C stops a loop of C calls too
    for (py::ssize_t i = 0; i < n; ++i) {
        PyObject* made = PyObject_Vectorcall(cls.ptr(), frame.data() + 1, args.size() | PY_VECTORCALL_ARGUMENTS_OFFSET, names.ptr());
        if (made == nullptr) throw py::error_already_set();
        PyList_SET_ITEM(out.ptr(), i, made);
        if (i % between_signals == between_signals - 1 && PyErr_CheckSignals() != 0) throw py::error_already_set();
    }
    PyObject_GC_Track(out.ptr());
    return out;
}

inline py::object mass_produce(const py::object& cls, const py::object& n, const py::args& args, const py::object& into,
                               const py::kwargs& kwargs) {
    if (!PyCallable_Check(cls.ptr()))
        errors::raise(&errors::table::argument_error, "mass_produce() takes a class or another callable, not " + type_name(cls));
    const py::ssize_t count = count_of(n);
    if (!is_type(into, PyList_Type) && !is_type(into, PyBytes_Type)) {
        py::list options;
        options.append("list");
        options.append("bytes");
        errors::raise(&errors::table::option_error, into, options);
    }
    if (const py::object hook = own_hook(cls); !hook.is_none()) return hook(count, *args, py::arg("into") = into, **kwargs);
    if (is_type(into, PyBytes_Type))
        errors::raise(&errors::table::argument_error,
                      "into=bytes needs a class whose own __mass_produce__ writes them, and " + std::string(py::repr(cls)) + " has none");
    return call_many(cls, count, args, kwargs);
}
}  // namespace mass_detail

inline void bind_mass_produce(pybind11::module_& m) {
    namespace py = pybind11;
    // cls and n are unnamed here, so a class may take keywords of those names.
    m.def("mass_produce", &mass_detail::mass_produce, py::arg(), py::arg(),
          py::arg("into") = py::reinterpret_borrow<py::object>(reinterpret_cast<PyObject*>(&PyList_Type)),
          "mass_produce(cls, n, /, *args, into=list, **kwargs)\n\n"
          "n new objects, each cls(*args, **kwargs), as a list. A class that defines __mass_produce__\n"
          "itself makes them its own way; into=bytes asks such a class for their bytes end to end.");
    m.attr("mass_produce").attr("__module__") = "pygim";
}

}  // namespace pygim::adapter
