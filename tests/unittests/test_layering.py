# -*- coding: utf-8 -*-
"""The layers point one way (docs/definition_of_done.md): a core header is pybind-free.

Everything under src/_pygim_fast/mapping/ and the named core headers must build
without Python — that is what lets their laws be compile-time proofs. Only
adapter headers and bindings may include pybind11."""

import pathlib
import re

import pytest

ROOT = pathlib.Path(__file__).resolve().parents[2] / "src" / "_pygim_fast"
# CI removes src/ before running the suite against the installed package: this
# is a source-tree check, so it skips there rather than fail.
pytestmark = pytest.mark.skipif(not ROOT.is_dir(), reason="source tree not present (testing the installed package)")
CORE = sorted(ROOT.glob("mapping/*.h")) + sorted(ROOT.glob("kernel/**/*.h")) + sorted(ROOT.glob("core/primitives/**/*.h")) + [
    ROOT / "utils" / "hash.h",
    ROOT / "utils" / "memory.h",
    ROOT / "pathlike" / "core.h",
    ROOT / "pathlike" / "uri.h",
    ROOT / "pathlike" / "path_table.h",
    ROOT / "pathlike" / "engine_list.h",
    ROOT / "errors" / "core.h",
    ROOT / "core" / "arrow" / "bridge.h",
    ROOT / "persistence" / "core" / "format.h",
]
PYBIND = re.compile(r'#\s*include\s*[<"]pybind11/')


def _code(header):
    """The header's text with line comments removed (a comment may quote an include)."""
    return "\n".join(re.sub(r"//.*$", "", line) for line in header.read_text(encoding="utf-8").splitlines())


def matches_outside(root, pattern, exempt=()):
    """Each match of `pattern` in the code of a header or source under `root` (line comments left
    out), outside kernel/platform/, third_party/ and the `exempt` files, as "file:line" under `root`."""
    found = []
    for file in sorted([*root.rglob("*.h"), *root.rglob("*.cpp")]):
        relative = file.relative_to(root).as_posix()
        if "third_party" in file.parts or relative.startswith("kernel/platform/") or relative in exempt:
            continue
        text = _code(file)
        found += [f"{relative}:{text.count(chr(10), 0, m.start()) + 1}" for m in pattern.finditer(text)]
    return found


@pytest.mark.parametrize("header", CORE or [ROOT], ids=lambda p: str(p.relative_to(ROOT.parent)))
def test_core_header_is_pybind_free(header):
    text = _code(header)
    assert not PYBIND.search(text), f"{header.relative_to(ROOT)} includes pybind11: core headers must not"
    assert "Py_" not in text and "PyObject" not in text, f"{header.relative_to(ROOT)} touches the Python C API"


def test_core_headers_include_only_core():
    """A core header may include the standard library and other core headers, nothing from adapter/."""
    for header in CORE:
        for inc in re.findall(r'#\s*include\s*"([^"]+)"', _code(header)):
            assert "adapter/" not in inc and "bindings" not in inc, f"{header.relative_to(ROOT)} includes {inc}"


# The kernel is the lowest layer: the platform's calls and the random numbers, C++ only, which
# core sits on (Debith, 2026-12-13: "kernel level means lowest level and core sits on top of it").
# A kernel header includes the standard library, the system's headers and other kernel headers,
# never one above it.
def kernel_reaches_up(root):
    """Each include in a header under `root`/kernel/ that leaves the kernel, as "file: include"."""
    found = []
    for header in sorted((root / "kernel").rglob("*.h")):
        for inc in re.findall(r'#\s*include\s*"([^"]+)"', _code(header)):
            target = (header.parent / inc).resolve()
            if not target.is_relative_to((root / "kernel").resolve()):
                found.append(f"{header.relative_to(root).as_posix()}: {inc}")
    return found


def test_the_kernel_check_finds_what_it_is_for(tmp_path):
    (tmp_path / "kernel" / "rng").mkdir(parents=True)
    (tmp_path / "kernel" / "rng" / "a.h").write_text('#include "../platform/process.h"\n#include "../../core/primitives/duration.h"\n')
    assert kernel_reaches_up(tmp_path) == ["kernel/rng/a.h: ../../core/primitives/duration.h"]


def test_the_kernel_includes_nothing_above_it():
    found = kernel_reaches_up(ROOT)
    assert found == [], "a kernel header includes a layer above it: the kernel is the lowest layer:\n" + "\n".join(found)


# Every conditional on the operating system outside src/_pygim_fast/kernel/platform/, the boundary the
# system's rules and calls belong behind (docs/design/platform_boundary.md): 14 on main before
# the boundary, in five files — pathlike's path text and native rules, the ODBC headers and driver
# loading, the memory probes. None is left: a new one fails here, and belongs behind the boundary.
# A compiler's own checks (_MSC_VER, __clang__) are build portability, not the system's, and are
# not counted.
OS_MACRO = re.compile(r"^[ \t]*#[ \t]*(?:if|ifdef|ifndef|elif)\b.*\b(?:_WIN32|_WIN64|__APPLE__|__linux__|__unix__|__FreeBSD__)\b", re.M)


def test_the_os_check_finds_what_it_is_for(tmp_path):
    (tmp_path / "kernel" / "platform").mkdir(parents=True)
    (tmp_path / "kernel" / "platform" / "native.h").write_text("#ifdef _WIN32\n#endif\n")
    (tmp_path / "a.h").write_text("int x;\n#if defined(__APPLE__)\n#endif\n#ifdef _MSC_VER\n#endif\n")
    assert matches_outside(tmp_path, OS_MACRO) == ["a.h:2"]


def test_the_operating_system_is_asked_only_behind_the_platform_boundary():
    found = matches_outside(ROOT, OS_MACRO)
    assert found == [], "a conditional on the operating system outside kernel/platform/: put the system's rules and calls behind the boundary:\n" + "\n".join(found)


# A branch on a platform value is the same conditional in another spelling: `if constexpr
# (platform::some_flag)` lets a component pick the system's rule itself, where the one sanctioned form
# is a class per system chosen once by the family (kernel/platform/native.h). Five of them sat in
# pathlike's path text and the platform's own files header until 2026-11-08.
PLATFORM_BRANCH = re.compile(r"\bif\s*(?:constexpr\s*)?\(\s*!?\s*platform::")


def test_the_platform_branch_check_finds_what_it_is_for(tmp_path):
    (tmp_path / "kernel" / "platform").mkdir(parents=True)
    (tmp_path / "kernel" / "platform" / "files.h").write_text("if constexpr (platform::x) {}\n")
    (tmp_path / "a.h").write_text("using t = std::conditional_t<platform::native == platform::family::windows, W, P>;\nif constexpr (!platform::x) {}\nif (platform::y) {}\n")
    assert matches_outside(tmp_path, PLATFORM_BRANCH) == ["a.h:2", "a.h:3"]


def test_no_behaviour_branches_on_the_platform_outside_the_boundary():
    found = matches_outside(ROOT, PLATFORM_BRANCH)
    assert found == [], "a branch on a platform value outside kernel/platform/: give each system its class and let the family choose it once:\n" + "\n".join(found)


# Timing code takes its clock (#264): only core/primitives/timestamp.h reads std::chrono's clocks, in
# wall_clock and monotonic_clock. Everything else that times takes one of those as its clock, so a
# test can hand it a manual one. Found 2026-10-30:
# ScopeLog, the BCP profiler and the fetch benchmark each read steady_clock themselves.
CLOCK_READ = re.compile(r"std::chrono::(?:steady_clock|system_clock|high_resolution_clock)\b")
CLOCK_HOME = ("core/primitives/timestamp.h",)


def test_the_clock_check_finds_what_it_is_for(tmp_path):
    for folder in ("kernel/platform", "core/primitives"):
        (tmp_path / folder).mkdir(parents=True)
    (tmp_path / "kernel" / "platform" / "clocks.h").write_text("auto t = std::chrono::steady_clock::now();\n")
    (tmp_path / "core" / "primitives" / "timestamp.h").write_text("auto t = std::chrono::system_clock::now();\n")
    (tmp_path / "a.h").write_text("auto t = std::chrono::steady_clock::now();\n")
    (tmp_path / "b.h").write_text("// std::chrono::steady_clock, named in a comment only\nusing d = std::chrono::nanoseconds;\n")
    assert matches_outside(tmp_path, CLOCK_READ, CLOCK_HOME) == ["a.h:1"]


def test_the_primitives_are_core():
    """Time, timing and the thread pools are primitives (core/primitives/), pybind-free like every
    core header: their Python faces are adapters in the extension that binds them."""
    names = {p.name for p in ROOT.glob("core/primitives/*.h")}
    assert {"duration.h", "timestamp.h", "quick_timer.h", "hooks.h", "parallel.h"} <= names


def test_time_is_read_in_one_header():
    found = matches_outside(ROOT, CLOCK_READ, CLOCK_HOME) + [f"tests/static/{f}" for f in matches_outside(ROOT.parents[1] / "tests" / "static", CLOCK_READ)]
    assert found == [], "a clock read outside core/primitives/timestamp.h: take a clock (wall_clock, monotonic_clock) instead"


# A length of time is the duration primitive's: pygim's own class over one count of
# nanoseconds, spelt in its units' literals (20_us, 1_min), with std::chrono behind it. Outside the
# time primitives (core/primitives/duration.h, timestamp.h) no code names std::chrono's lengths or
# clocks. A calendar conversion is not a length: bcp_types.h's dates take std::chrono's calendar
# under a using-directive, which this check does not count. Found 2026-11-09 (PR 49's review): the
# pools, the logging macros, the fetch benchmark and the persistence pool spelt lengths in std::chrono.
CHRONO_LENGTH = re.compile(r"std::chrono::(?:duration\b|duration_cast|nanoseconds|microseconds|milliseconds|seconds|minutes|hours|days|weeks|months|years|steady_clock|system_clock|high_resolution_clock)|chrono_literals")
TIME_PRIMITIVES = ("core/primitives/duration.h", "core/primitives/timestamp.h")


def test_the_length_check_finds_what_it_is_for(tmp_path):
    (tmp_path / "core" / "primitives").mkdir(parents=True)
    (tmp_path / "core" / "primitives" / "duration.h").write_text("using rep = std::chrono::nanoseconds;\n")
    (tmp_path / "a.h").write_text("auto t = std::chrono::milliseconds(50);\n")
    (tmp_path / "b.h").write_text("using namespace std::chrono;\nyear_month_day ymd{sys_days{days{3}}};\n")
    (tmp_path / "c.h").write_text("// std::chrono::seconds, named in a comment only\nauto t = 50_ms;\n")
    assert matches_outside(tmp_path, CHRONO_LENGTH, TIME_PRIMITIVES) == ["a.h:1"]


def test_a_length_of_time_is_spelt_by_the_duration_primitive():
    found = matches_outside(ROOT, CHRONO_LENGTH, TIME_PRIMITIVES)
    assert found == [], "a std::chrono length outside the time primitives: use pygim::primitives::duration and its literals (20_us, 1_min):\n" + "\n".join(found)


# Inside the boundary: each system's calls are a class in a folder of its own — kernel/platform/posix/,
# linux/, macos/, windows/ — and never ask which system they run on; a header directly in kernel/platform/
# asks once, in the one #if chain that picks the running system's class (an #elif continues it).
SYSTEM_FOLDERS = ("posix", "linux", "macos", "windows")
OS_ASK = re.compile(r"^[ \t]*#[ \t]*(?:if|ifdef|ifndef)\b.*\b(?:_WIN32|_WIN64|__APPLE__|__linux__|__unix__|__FreeBSD__)\b", re.M)


def platform_asks(platform):
    """How often each header under `platform` opens a conditional on the system, as {"file": n}."""
    return {f.relative_to(platform).as_posix(): len(OS_ASK.findall(f.read_text(encoding="utf-8")))
            for f in sorted(platform.rglob("*.h"))}


def test_the_platform_check_finds_what_it_is_for(tmp_path):
    (tmp_path / "linux").mkdir()
    (tmp_path / "linux" / "memory.h").write_text("#ifdef __linux__\n#endif\n")
    (tmp_path / "memory.h").write_text("#if defined(_WIN32)\n#elif defined(__APPLE__)\n#else\n#endif\n#ifdef _MSC_VER\n#endif\n")
    assert platform_asks(tmp_path) == {"linux/memory.h": 1, "memory.h": 1}


def test_inside_the_boundary_a_header_asks_once_and_a_systems_own_file_never():
    asks = platform_asks(ROOT / "kernel" / "platform")
    in_a_system = {f: n for f, n in asks.items() if f.split("/")[0] in SYSTEM_FOLDERS and n}
    more_than_once = {f: n for f, n in asks.items() if "/" not in f and n > 1}
    assert any(f.split("/")[0] in SYSTEM_FOLDERS for f in asks), "no system's folder under kernel/platform/"
    assert not in_a_system, f"a system's own file asks which system it is: {in_a_system}"
    assert not more_than_once, f"a platform header asks more than once (one #if chain picks the class): {more_than_once}"


def test_every_package_that_ships_holds_something():
    """A package of one empty __init__.py ships in every wheel and imports as if it offered
    something: pygim.ai did from 2025-08-07 until Debith dropped it on 2026-10-31."""
    src = ROOT.parent
    empty = []
    for package in ("pygim", "_pygim"):
        for init in sorted((src / package).rglob("__init__.py")):
            others = [p for p in init.parent.iterdir() if p.name not in ("__init__.py", "__pycache__")]
            if not init.read_text(encoding="utf-8").strip() and not others:
                empty.append(init.parent.relative_to(src).as_posix())
    assert empty == [], "a package holding nothing: give it its code, or remove it"


# pygim's C++ never imports a pygim module by name (docs/design/errors.md): an extension that
# imported pygim's Python as it loaded closed a loop with any of that Python which imported the
# extension back, and the loop failed in one import order only (`import pygim.core.explib` first:
# "ImportError: initialization failed", 2026-11-16). An extension reaches another through the C
# table it publishes: pygim.errors' classes through errors/adapter.h, which imports pygim.errors,
# the one module that imports nothing of pygim, by its table's constant. pygim's Python imports the
# extensions.
PYGIM_IMPORT = re.compile(r'(?:module_::import|PyImport_ImportModule\w*)\s*\(\s*"_?pygim\b')


def test_the_pygim_import_check_finds_what_it_is_for(tmp_path):
    (tmp_path / "a.cpp").write_text(
        'auto e = py::module_::import("pygim.core.explib");\n'
        'auto s = py::module_::import("sys");\n'
        'PyImport_ImportModule("_pygim._core");\n'
        'auto t = PyCapsule_Import("pygim.errors._C_API", 0);\n'
    )
    assert matches_outside(tmp_path, PYGIM_IMPORT) == ["a.cpp:1", "a.cpp:3"]


def test_no_extension_imports_a_pygim_module():
    assert matches_outside(ROOT, PYGIM_IMPORT) == []


# Every failure pygim raises is a class of pygim.errors (docs/design/errors.md). A raise of a builtin
# (py::type_error, std::runtime_error, Python's `raise ValueError`) escapes `except GimError`: there
# is none (151 on 2026-11-17, before the conversion). An extension that refuses to load raises
# ImportError, which Python's import machinery catches: not counted.
BUILTIN_RAISE_CPP = re.compile(
    r"\bthrow\s+(?:py::(?:key|value|type|index|attribute|stop_iteration|buffer|cast)_error"
    r"|std::(?:[a-z_]+_error|invalid_argument|out_of_range|exception|bad_[a-z_]+))\b")
BUILTIN_RAISE_PY = re.compile(
    r"^\s*raise\s+(?:KeyError|ValueError|TypeError|IndexError|AttributeError|RuntimeError|NotImplementedError"
    r"|FileNotFoundError|OSError|LookupError|OverflowError)\b", re.M)


def matches_in_pygim(cpp, python, exempt=()):
    """Each match of `cpp` in pygim's C++ and of `python` in its Python, outside third_party/ and the
    `exempt` files (relative to src/_pygim_fast/), as "file:line"."""
    found = []
    for file in sorted([*ROOT.rglob("*.h"), *ROOT.rglob("*.cpp")]):
        if "third_party" in file.parts or file.relative_to(ROOT).as_posix() in exempt:
            continue
        text = _code(file)
        found += [f"{file.relative_to(ROOT).as_posix()}:{text.count(chr(10), 0, m.start()) + 1}"
                  for m in cpp.finditer(text)]
    for package in (ROOT.parent / "pygim", ROOT.parent / "_pygim"):
        for file in sorted(package.rglob("*.py")):
            text = file.read_text(encoding="utf-8")
            found += [f"{file.relative_to(ROOT.parent).as_posix()}:{text.count(chr(10), 0, m.start()) + 1}"
                      for m in python.finditer(text)]
    return found


def builtin_raises():
    """Each builtin raise in pygim's own code, as "file:line"."""
    return matches_in_pygim(BUILTIN_RAISE_CPP, BUILTIN_RAISE_PY)


def test_the_builtin_raise_check_finds_what_it_is_for(tmp_path):
    assert BUILTIN_RAISE_CPP.search('throw py::type_error("x");') and BUILTIN_RAISE_CPP.search("throw std::runtime_error(why);")
    assert BUILTIN_RAISE_CPP.search('throw std::out_of_range("x");') and BUILTIN_RAISE_CPP.search('throw std::invalid_argument("x");')
    assert not BUILTIN_RAISE_CPP.search("throw py::error_already_set();")
    assert BUILTIN_RAISE_PY.search("    raise ValueError('x')") and not BUILTIN_RAISE_PY.search("    raise GimError('x')")


def test_pygim_raises_only_its_own_classes():
    found = builtin_raises()
    assert found == [], "a builtin raise; raise a class of pygim.errors:\n" + "\n".join(found)


# Every class pygim raises is made once, in pygim.errors; core C++ throws its counterparts from
# errors/core.h. A class made anywhere else, from a builtin or from one of pygim's own, is one
# `except GimError` may miss, and one more class beside the catalogue.
EXCEPTION_CLASS_CPP = re.compile(
    r"\b(?:class|struct)\s+\w+(?:\s+final)?\s*:\s*(?:(?:public|protected|private)\s+)?"
    r"(?:std::(?:[a-z_]+_error|invalid_argument|out_of_range|exception|bad_[a-z_]+)|(?:pygim::)?errors::\w+)\b")
EXCEPTION_CLASS_PY = re.compile(r"^\s*class\s+\w+\s*\([^)]*\b(?:BaseException|\w*Exception|\w*Error)\b", re.M)


def test_the_exception_class_check_finds_what_it_is_for():
    assert EXCEPTION_CLASS_CPP.search("class engine_error : public std::runtime_error {")
    assert EXCEPTION_CLASS_CPP.search("struct refused final : pygim::errors::error {")
    assert not EXCEPTION_CLASS_CPP.search("class reader : public std::enable_shared_from_this<reader> {")
    assert EXCEPTION_CLASS_PY.search("class ServeError(RuntimeError):") and EXCEPTION_CLASS_PY.search("class Mine(GimError):")
    assert not EXCEPTION_CLASS_PY.search("class Handler(http.server.SimpleHTTPRequestHandler):")


def test_every_exception_class_is_made_in_pygim_errors():
    found = matches_in_pygim(EXCEPTION_CLASS_CPP, EXCEPTION_CLASS_PY, exempt=("errors/core.h",))
    assert found == [], "an exception class made outside pygim.errors; raise one of its classes:\n" + "\n".join(found)


# Adapter code raises every failure that reaches Python through pygim::errors::raise(); a core class
# thrown there is a rule that is not Python's, in the wrong layer, and belongs in the core. The known
# ones are pathlike's parsing, its conversion to Python and its UTF-8 checks, which move to
# pygim.content, where the parse happens in the core (docs/design/content.md). Each count may only
# shrink.
CORE_THROW = re.compile(r"\b(?:throw\s+|throw_with_nested\(\s*)(?:pygim::)?errors::\w+")
MOVES_WITH_CONTENT = {
    "pathlike/adapter/common.h": 2,
    "pathlike/adapter/engines/json.h": 2,
    "pathlike/adapter/engines/jsonl.h": 3,
    "pathlike/adapter/engines/toml.h": 2,
    "pathlike/adapter/engines/yaml.h": 2,
    "pathlike/adapter/pathset.h": 1,
}


def core_throws_in_adapters():
    """Each throw of a core class in adapter code, as "file:line"."""
    found = []
    for file in sorted([*ROOT.rglob("*.h"), *ROOT.rglob("*.cpp")]):
        relative = file.relative_to(ROOT).as_posix()
        if "third_party" in file.parts or relative.startswith("errors/"):
            continue
        if "/adapter/" in f"/{relative}" or "adapter" in file.stem or file.stem.endswith("bindings"):
            text = _code(file)
            found += [f"{relative}:{text.count(chr(10), 0, m.start()) + 1}" for m in CORE_THROW.finditer(text)]
    return found


def test_the_core_throw_check_finds_what_it_is_for():
    assert CORE_THROW.search('throw pygim::errors::argument_error("x");') and CORE_THROW.search("throw errors::overflow(why);")
    assert CORE_THROW.search("std::throw_with_nested(pygim::errors::parse_error(why));")
    assert not CORE_THROW.search("pygim::errors::raise(&pygim::errors::table::argument_error, why);")


def test_adapter_code_raises_and_throws_no_core_class():
    found = core_throws_in_adapters()
    counts = {}
    for site in found:
        counts[site.rsplit(":", 1)[0]] = counts.get(site.rsplit(":", 1)[0], 0) + 1
    assert counts == MOVES_WITH_CONTENT, "a core class thrown in adapter code; raise it, or move the rule to the core:\n" + "\n".join(
        site for site in found if counts.get(site.rsplit(":", 1)[0]) != MOVES_WITH_CONTENT.get(site.rsplit(":", 1)[0]))
