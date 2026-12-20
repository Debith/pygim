#pragma once
// utils/ids_adapter.h — Uuid and Id for Python (core/primitives/ids.h).
//
// Translation only: Python's int, bytes, str and uuid.UUID in, the core's words out. Every
// refusal is pygim's: a value that is not an id raises InvalidValueError (a ValueError, as
// uuid.UUID raises), an argument of the wrong type ArgumentError (a TypeError).
//
//     pygim.Uuid()                       a new version 4 id
//     pygim.Uuid("6ba7b810-9dad-…")      any standard UUID
//     pygim.Id(bits=256)                 a new 256-bit id, every bit random
//
// Each class's __massmake__ is how pygim.mass_make makes many of it (each/mass_make.h):
// a list of them, or with into=bytes their bytes end to end.

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include <pybind11/pybind11.h>
#include <pybind11/operators.h>

#include "../core/primitives/ids.h"
#include "../errors/adapter.h"
#include "adapter_utils.h"

namespace pygim::adapter {

namespace ids_detail {
namespace py = pybind11;
using primitives::id;
using primitives::uuid;

/// Python's int as `bytes_needed` bytes, most significant first; InvalidValueError when it does
/// not fit or is negative.
inline std::string int_bytes(const py::handle& value, std::size_t bytes_needed, std::string_view what) {
    if (!PyLong_Check(value.ptr()))
        errors::raise(&errors::table::argument_error, std::string(what) + " takes an int, not " + std::string(py::str(py::type::of(value).attr("__name__"))));
    try {
        return value.attr("to_bytes")(bytes_needed, "big").cast<std::string>();
    } catch (py::error_already_set& e) {
        if (!e.matches(PyExc_OverflowError)) throw;
        errors::raise(&errors::table::invalid_value_error,
                      std::string(what) + " takes an int from 0 to 2**" + std::to_string(bytes_needed * 8) + " - 1");
    }
}
inline py::int_ int_of_hex(std::string_view hex) {
    const std::string text(hex);
    return py::reinterpret_steal<py::int_>(PyLong_FromString(text.c_str(), nullptr, 16));
}
inline std::span<const std::uint8_t> byte_span(const std::string& s) {
    return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()};
}
inline py::ssize_t count_of(py::ssize_t n) {
    if (n < 0) errors::raise(&errors::table::invalid_value_error, "a count of ids is 0 or more, not " + std::to_string(n));
    return n;
}
/// What pygim.mass_make asks of a __massmake__ hook: bytes, or else a list.
inline bool wants_bytes(const py::object& into, std::string_view what) {
    if (into.is(py::handle(reinterpret_cast<PyObject*>(&PyBytes_Type)))) return true;
    if (into.is(py::handle(reinterpret_cast<PyObject*>(&PyList_Type)))) return false;
    errors::raise(&errors::table::argument_error, std::string(what) + "s come into a list or bytes, not " + std::string(py::repr(into)));
}

inline uuid uuid_of_bytes(const std::string& b) {
    if (b.size() != 16)
        errors::raise(&errors::table::invalid_value_error, "a Uuid is 16 bytes, not " + std::to_string(b.size()));
    return uuid::from_bytes(std::span<const std::uint8_t, 16>(byte_span(b).data(), 16));
}
inline uuid uuid_of_text(std::string_view text) {
    const auto parsed = uuid::parse(text);
    if (!parsed) errors::raise(&errors::table::invalid_value_error, "not a UUID: " + std::string(py::repr(py::str(std::string(text)))));
    return *parsed;
}
inline std::string uuid_text(const uuid& u) {
    const auto t = u.text();
    return std::string(t.data(), t.size());
}
inline std::string uuid_hex(const uuid& u) {
    const auto h = u.hex();
    return std::string(h.data(), h.size());
}
inline py::bytes uuid_bytes(const uuid& u) {
    const auto b = u.bytes();
    return py::bytes(reinterpret_cast<const char*>(b.data()), b.size());
}

inline std::size_t bits_of(const py::object& bits) {
    if (bits.is_none()) return id::min_bits;
    if (!PyLong_Check(bits.ptr()) || PyBool_Check(bits.ptr()))
        errors::raise(&errors::table::argument_error, "bits takes an int");
    const long long n = bits.cast<long long>();
    if (n < 0 || !id::takes_bits(static_cast<std::size_t>(n)))
        errors::raise(&errors::table::invalid_value_error,
                      "an Id is a multiple of 64 bits from 128 to 1024, not " + std::to_string(n));
    return static_cast<std::size_t>(n);
}
inline id id_of_bytes(const std::string& b) {
    const auto parsed = id::from_bytes(byte_span(b));
    if (!parsed)
        errors::raise(&errors::table::invalid_value_error,
                      "an Id is a multiple of 8 bytes from 16 to 128, not " + std::to_string(b.size()));
    return *parsed;
}
inline py::bytes id_bytes(const id& i) {
    std::uint8_t b[id::max_bits / 8];
    i.bytes(b);
    return py::bytes(reinterpret_cast<const char*>(b), i.bits() / 8);
}
/// `words` new words, written most significant byte first, a chunk at a time from the stack;
/// `shape` sets a chunk's fixed bits (a uuid's version and variant) before it is written.
template <class Shape>
void write_fresh(std::uint8_t* out, std::size_t words, Shape&& shape) {
    constexpr std::size_t chunk = 512;
    std::uint64_t w[chunk];
    for (std::size_t done = 0; done < words;) {
        const std::size_t k = std::min(chunk, words - done);
        rng::fresh::take(std::span(w, k));
        shape(std::span(w, k));
        for (std::size_t i = 0; i < k; ++i) {
            const std::uint64_t be = std::endian::native == std::endian::big ? w[i] : std::byteswap(w[i]);
            std::memcpy(out + 8 * (done + i), &be, 8);
        }
        done += k;
    }
}
/// A packed fill of this many bytes or more goes without the GIL, so other threads run beside it. A
/// shorter one keeps it: a thread that lets go waits its turn to take it back, and among busy
/// threads that wait is longer than the fill. This size and the next are measured in
/// docs/design/studies/2026-12-20T1410Z-shipped-id-engine/.
inline constexpr std::size_t long_fill = std::size_t{512} << 10;
/// After this many bytes a long fill takes the GIL back to handle signals, so Ctrl-C stops it.
inline constexpr std::size_t between_signals = std::size_t{64} << 20;

/// `n` new ids of `each` bytes, end to end: write_fresh straight into the bytes object.
template <class Shape>
py::bytes packed(py::ssize_t n, std::size_t each, Shape shape) {
    // Looked at before it is multiplied: a size that wraps makes a short object, written past its end.
    if (static_cast<std::size_t>(n) > (PY_SSIZE_T_MAX - sizeof(PyBytesObject)) / each)
        errors::raise(&errors::table::overflow_error,
                      std::to_string(n) + " ids of " + std::to_string(each) + " bytes do not fit a bytes object");
    const std::size_t size = static_cast<std::size_t>(n) * each;
    auto out = py::reinterpret_steal<py::bytes>(PyBytes_FromStringAndSize(nullptr, static_cast<py::ssize_t>(size)));
    if (!out) throw py::error_already_set();
    auto* const to = reinterpret_cast<std::uint8_t*>(PyBytes_AS_STRING(out.ptr()));
    if (size < long_fill) {
        write_fresh(to, size / 8, shape);
        return out;
    }
    for (std::size_t at = 0; at < size; at += between_signals) {
        {
            const py::gil_scoped_release others_run;   // `out` is this call's alone until it returns
            write_fresh(to + at, std::min(between_signals, size - at) / 8, shape);
        }
        if (PyErr_CheckSignals() != 0) throw py::error_already_set();
    }
    return out;
}
}  // namespace ids_detail

inline void bind_ids(pybind11::module_& m) {
    namespace py = pybind11;
    using namespace ids_detail;

    py::class_<uuid>(m, "Uuid",
                     "A 128-bit id in the standard UUID form. Uuid() makes a new version 4 id; any standard\n"
                     "UUID reads in, whatever its version: Uuid(text), Uuid(uuid.UUID), Uuid.from_bytes(b),\n"
                     "Uuid.from_int(n). Equal, hashed and ordered by value; immutable.")
        .def(py::init([] { return uuid::make(); }))
        .def(py::init([](const py::object& value) {
                 if (value.is_none()) return uuid::make();
                 if (py::isinstance<uuid>(value)) return value.cast<uuid>();
                 if (PyUnicode_Check(value.ptr())) return uuid_of_text(value.cast<std::string>());
                 if (py::isinstance(value, py::module_::import("uuid").attr("UUID")))
                     return uuid_of_bytes(value.attr("bytes").cast<std::string>());
                 errors::raise(&errors::table::argument_error,
                               "Uuid() reads text or a uuid.UUID; bytes go through Uuid.from_bytes, ints through Uuid.from_int, not " +
                                   std::string(py::str(py::type::of(value).attr("__name__"))));
             }),
             py::arg("value") = py::none())
        .def_static("from_bytes", [](const py::bytes& b) { return uuid_of_bytes(b.cast<std::string>()); }, py::arg("data"),
                    "16 bytes, most significant first, as uuid.UUID.bytes.")
        .def_static("from_int", [](const py::object& n) { return uuid_of_bytes(int_bytes(n, 16, "Uuid.from_int()")); }, py::arg("value"),
                    "The id whose 128 bits are this int, as uuid.UUID(int=...).")
        .def_static("__massmake__", [](py::ssize_t n, const py::object& into) -> py::object {
                        if (!wants_bytes(into, "Uuid"))
                            return filled_list(count_of(n), [](py::ssize_t) { return py::cast(uuid::make()).release().ptr(); });
                        return packed(count_of(n), 16, [](std::span<std::uint64_t> w) {
                            for (std::size_t i = 0; i < w.size(); i += 2) {
                                const uuid u = uuid::from_words(w[i], w[i + 1]).as_version_4();
                                w[i] = u.hi();
                                w[i + 1] = u.lo();
                            }
                        });
                    }, py::arg("n"), py::kw_only(), py::arg("into"),
                    "pygim.mass_make's way to n new version 4 ids: a list, or 16 * n bytes end to end,\n"
                    "each most significant first.")
        .def_property_readonly("version", [](const uuid& u) { return u.version(); },
                               "The version, as uuid.UUID.version: None unless the variant is the standard one.")
        .def_property_readonly("hex", &uuid_hex, "32 lowercase hex digits.")
        .def("__bytes__", &uuid_bytes)
        .def("__int__", [](const uuid& u) { return int_of_hex(uuid_hex(u)); })
        .def("__index__", [](const uuid& u) { return int_of_hex(uuid_hex(u)); })
        .def("__str__", &uuid_text)
        .def("__repr__", [](const uuid& u) { return "Uuid('" + uuid_text(u) + "')"; })
        .def("__hash__", [](const uuid& u) { return static_cast<py::ssize_t>(u.hash()); })
        .def(py::self == py::self)
        .def(py::self != py::self)
        .def(py::self < py::self)
        .def(py::self <= py::self)
        .def(py::self > py::self)
        .def(py::self >= py::self)
        .def(py::pickle([](const uuid& u) { return py::make_tuple(uuid_bytes(u)); },
                        [](const py::tuple& t) { return uuid_of_bytes(t[0].cast<std::string>()); }));

    py::class_<id>(m, "Id",
                   "A random id, every bit random, a multiple of 64 bits from 128 to 1024 wide. Id() makes\n"
                   "128 bits, Id(bits=256) more; Id(hex) reads one, its width the text's. Equal, hashed\n"
                   "and ordered by width, then by value; immutable.")
        .def(py::init([] { return id::make(); }))
        .def(py::init([](const py::object& value, const py::object& bits) {
                 if (value.is_none()) return id::make(bits_of(bits));
                 if (!bits.is_none())
                     errors::raise(&errors::table::argument_error, "Id() takes text or bits, not both: the text gives the width");
                 if (py::isinstance<id>(value)) return value.cast<id>();
                 if (!PyUnicode_Check(value.ptr()))
                     errors::raise(&errors::table::argument_error,
                                   "Id() reads hex text; bytes go through Id.from_bytes, ints through Id.from_int, not " +
                                       std::string(py::str(py::type::of(value).attr("__name__"))));
                 const auto text = value.cast<std::string>();
                 const auto parsed = id::parse_hex(text);
                 if (!parsed)
                     errors::raise(&errors::table::invalid_value_error,
                                   "not an Id's hex (16 digits a 64 bits, 128 to 1024 bits): " + std::string(py::repr(value)));
                 return *parsed;
             }),
             py::arg("value") = py::none(), py::kw_only(), py::arg("bits") = py::none())
        .def_static("from_bytes", [](const py::bytes& b) { return id_of_bytes(b.cast<std::string>()); }, py::arg("data"),
                    "Bytes, most significant first; their count is the width.")
        .def_static("from_int", [](const py::object& n, const py::object& bits) {
                        return id_of_bytes(int_bytes(n, bits_of(bits) / 8, "Id.from_int()"));
                    }, py::arg("value"), py::kw_only(), py::arg("bits") = py::none(),
                    "The id of `bits` bits (128 unless told) whose value is this int.")
        .def_static("__massmake__", [](py::ssize_t n, const py::object& bits, const py::object& into) -> py::object {
                        const std::size_t b = bits_of(bits);
                        if (!wants_bytes(into, "Id"))
                            return filled_list(count_of(n), [b](py::ssize_t) { return py::cast(id::make(b)).release().ptr(); });
                        return packed(count_of(n), b / 8, [](std::span<std::uint64_t>) {});
                    }, py::arg("n"), py::kw_only(), py::arg("bits") = py::none(), py::arg("into"),
                    "pygim.mass_make's way to n new ids: a list, or their bytes end to end, bits / 8 each.")
        .def_property_readonly("bits", &id::bits, "The width in bits.")
        .def_property_readonly("hex", &id::hex, "Lowercase hex, two digits a byte.")
        .def("__bytes__", &id_bytes)
        .def("__int__", [](const id& i) { return int_of_hex(i.hex()); })
        .def("__index__", [](const id& i) { return int_of_hex(i.hex()); })
        .def("__str__", &id::hex)
        .def("__repr__", [](const id& i) { return "Id('" + i.hex() + "')"; })
        .def("__hash__", [](const id& i) { return static_cast<py::ssize_t>(i.hash()); })
        .def(py::self == py::self)
        .def(py::self != py::self)
        .def(py::self < py::self)
        .def(py::self <= py::self)
        .def(py::self > py::self)
        .def(py::self >= py::self)
        .def(py::pickle([](const id& i) { return py::make_tuple(id_bytes(i)); },
                        [](const py::tuple& t) { return id_of_bytes(t[0].cast<std::string>()); }));
}

}  // namespace pygim::adapter
