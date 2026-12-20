"""Builds bench.cpp and times the id engine pygim ships. Every sample goes to samples.jsonl.

    python measure.py conda            every section, built with the flags the extension gets here
    CXX=g++-14 python measure.py wheel one_at_a_time packed fill one_object
                                       the sections that compare the ways, built as a wheel is: no
                                       -march, GCC 14.2
    python3.15 measure.py conda gil stops
                                       the sections about the GIL, which need no pygim built
    python3.14t -X gil=0 measure.py conda without_gil
                                       the section that needs a Python with the GIL off
    python tables.py                   the README's tables, from samples.jsonl

Run it with nothing else running, with PYTHONPATH on the pygim to measure. A run appends a row of
its conditions, then one row a case: its section, the case and its samples in the order they were
taken. Cases are measured in a new random order each round, so a drift of the machine falls on all
of them alike.

Where the compiler happens to place a loop moves a few nanoseconds by a quarter, which is as much as
the ways differ. So the ways are compared over LAYOUTS, builds of the same code aligned differently,
and one is faster only if it is in all of them.
"""

import gc
import hashlib
import json
import os
import random
import subprocess
import sys
import sysconfig
import tempfile
import threading
import time
import timeit
from concurrent.futures import ThreadPoolExecutor
from importlib import import_module
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
COMMON = "-fPIC -fvisibility=hidden -std=c++23 -O3 -funroll-loops -fno-math-errno -flto -shared -pthread".split()
FLAGS = {"conda": ["-march=nocona", "-mtune=haswell", "-ftree-vectorize", "-fstack-protector-strong", "-fno-plt", "-ffunction-sections",
                   "-DNDEBUG", "-D_FORTIFY_SOURCE=2", *COMMON],
         "wheel": ["-fno-strict-overflow", "-fwrapv", "-DNDEBUG", *COMMON]}
LAYOUTS = [(16, 1), (16, 32), (32, 16), (32, 32), (64, 16), (64, 64)]   # -falign-functions, -falign-loops
WAYS = ["table", "direct", "fixed", "streams"]
MIB = 1 << 20


def out(*command):
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout.strip()


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()[:16]


def build(kind, into):
    """Builds every layout into `into`; what they were built with, and the modules."""
    import pybind11
    cxx = os.environ.get("CXX") or sysconfig.get_config_var("CXX").split()[0]

    def one(k):
        module = Path(into) / (f"idbench{k}" + sysconfig.get_config_var("EXT_SUFFIX"))
        functions, loops = LAYOUTS[k]
        subprocess.run([cxx, *FLAGS[kind], f"-falign-functions={functions}", f"-falign-loops={loops}", f"-DIDBENCH=idbench{k}",
                        f"-I{pybind11.get_include()}", f"-I{sysconfig.get_path('include')}", f"-I{ROOT / 'src/_pygim_fast'}",
                        str(HERE / "bench.cpp"), "-o", str(module)], check=True, stderr=subprocess.DEVNULL)
        return digest(module)

    with ThreadPoolExecutor(3) as pool:
        digests = list(pool.map(one, range(len(LAYOUTS))))
    sys.path.insert(0, into)
    built = {"build": kind, "compiler": out(cxx, "--version").splitlines()[0], "flags": " ".join(FLAGS[kind]), "layouts": LAYOUTS, "idbench": digests}
    return built, [import_module(f"idbench{k}") for k in range(len(LAYOUTS))]


def rounds(reps, plan, measure):
    """Measures every case of `plan` once a round, in a new order each round; its samples by case."""
    got = {case: [] for case in plan}
    for _ in range(reps):
        for case in random.sample(plan, len(plan)):
            got[case].append(measure(*case))
    return got


# -- native: no Python in the time ------------------------------------------------------------------

def native(section, sizes, reps=7):
    """Million ids a second over all threads, by layout, way, bits and threads."""
    def run(benches):
        plan = [(k, way, bits, t) for k in range(len(LAYOUTS)) for bits, counts in sizes.items() for way in WAYS for t in counts]
        ids = {bits: (1 << 23) // (bits // 128) for bits in sizes}
        return rounds(reps, plan, lambda k, way, bits, t: ids[bits] / getattr(benches[k], section)(way, t, ids[bits], bits) * 1e3)
    return run


def fill(benches, reps=9, n=1 << 24):
    """ns a 64-bit number, a buffer of 1024 at a time, by layout and way."""
    ways = ["one stream", "four, one at a time", "four at once", "sixteen, four at once"]
    return rounds(reps, [(k, way) for k in range(len(LAYOUTS)) for way in ways], lambda k, way: benches[k].fill(way, n) / n)


def split(benches, reps=9):
    """GB/s of one packed request of `ids` ids shared by `threads`, into new memory."""
    return rounds(reps, [(ids, t) for ids in (1_000_000, 10_000_000) for t in (1, 2, 4, 8, 16)], lambda ids, t: 16 * ids / benches[0].split(t, ids))


def seeded(benches, reps=9):
    """ns a 64-bit number of rng::seeded_blocks's fill, by MiB and threads."""
    return rounds(reps, [(mib, t) for mib in (1, 8, 64, 256) for t in (1, 2, 4, 8, 16)],
                  lambda mib, t: benches[0].seeded(t, mib * MIB // 8) / (mib * MIB // 8))


def start_and_join(benches, reps=99):
    """us to start and join threads that do nothing."""
    return rounds(reps, [(k,) for k in (1, 3, 7, 15)], lambda k: benches[0].start_and_join(k) / 1e3)


# -- from Python ------------------------------------------------------------------------------------

def one_object(benches, reps=9, n=200_000):
    """ns an object from a call each: one class but for how it gets its number, by layout; then what ships."""
    import pygim
    ways = {"no number": "NoNumber", "table": "Table", "direct": "Direct", "fixed": "Fixed", "streams": "Streams"}
    made = {None: {"pygim.Uuid()": pygim.Uuid, "object()": object}, **{k: {way: getattr(b, name) for way, name in ways.items()} for k, b in enumerate(benches)}}
    return rounds(reps, [(k, way) for k in made for way in made[k]], lambda k, way: timeit.timeit("c()", globals={"c": made[k][way]}, number=n) / n * 1e9)


def in_threads(threads, calls, f):
    """Seconds from a common start to the last of `threads` threads finishing `calls` calls of f."""
    start, finish = threading.Barrier(threads + 1), [0.0] * threads

    def body(k):
        start.wait()
        for _ in range(calls):
            f()
        finish[k] = time.perf_counter()

    crew = [threading.Thread(target=body, args=(k,)) for k in range(threads)]
    for t in crew:
        t.start()
    begin = time.perf_counter()
    start.wait()
    for t in crew:
        t.join()
    return max(finish) - begin


def gil(benches, reps=9):
    """Million packed ids a second over Python threads, the GIL kept, let go of, and as pygim decides."""
    how = {"kept": lambda n: benches[0].pack_bytes(n, 0), "let go": lambda n: benches[0].pack_bytes(n, 1 << 40)}
    try:
        from pygim import Uuid, mass_make
        how["pygim"] = lambda n: mass_make(Uuid, n, into=bytes)
    except ImportError:   # a Python with no pygim built for it
        pass

    def measure(way, n, t):
        calls = max(1, min(1 << 24, n * 24_000) // n // t)
        return calls * t * n / in_threads(t, calls, lambda: how[way](n)) / 1e6

    sizes = (256, 1024, 4096, 8192, 16_384, 32_768, 65_536, 1_000_000)
    return rounds(reps, [(way, n, t) for way in how for n in sizes for t in (1, 2, 4, 8)], measure)


def stops(benches, reps=11, n=10_000_000):
    """ms to pack ten million ids beside busy Python threads, by MiB between two stops for signals."""
    def measure(mib, others):
        done = False

        def spin():
            while not done:
                pass

        crew = [threading.Thread(target=spin) for _ in range(others)]
        for t in crew:
            t.start()
        begin = time.perf_counter()
        benches[0].pack_bytes(n, mib * MIB)
        took = time.perf_counter() - begin
        done = True
        for t in crew:
            t.join()
        return took * 1e3

    never = 1 << 20
    return rounds(reps, [(mib, others) for mib in (4, 16, 64, never) for others in (0, 1, 3)], measure)


class Slots:
    __slots__ = ("a",)

    def __init__(self):
        self.a = 1


def without_gil(benches, reps=9, n=400_000):
    """Million made a second over Python threads with the GIL off; nothing where it is on."""
    if getattr(sys, "_is_gil_enabled", lambda: True)():
        return {}
    bench = benches[0]
    classes = {"objects of a Python class": Slots, "of a pybind11 class, a constant in each": bench.NoNumber, "the same, an id in each": bench.Table}
    thousand = {name: lambda cls=cls: [cls() for _ in range(1000)] for name, cls in classes.items()} | {"ids, packed": lambda: bench.pack_bytes(1000, 0)}
    return rounds(reps, [(way, t) for way in thousand for t in (1, 2, 4, 8)], lambda way, t: t * n / in_threads(t, n // 1000, thousand[way]) / 1e6)


SECTIONS = {"one_at_a_time": native("one_at_a_time", {128: [1, 8, 16], 256: [1, 8], 1024: [1, 8]}),
            "packed": native("packed", {128: [1, 8, 16]}), "fill": fill, "one_object": one_object, "gil": gil, "stops": stops, "split": split, "seeded": seeded,
            "start_and_join": start_and_join, "without_gil": without_gil}


def main(kind, *names):
    random.seed(20261220)
    with tempfile.TemporaryDirectory() as into, open(HERE / "samples.jsonl", "a", encoding="utf-8") as samples:
        built, benches = build(kind, into)
        run = {**built, "python": sys.version.split()[0], "switch_interval_s": sys.getswitchinterval()}
        try:
            import pygim.utils
            run["pygim_utils"] = digest(pygim.utils.__file__)
        except ImportError:   # a Python with no pygim built for it: the sections that need none
            run["pygim_utils"] = None
        run["commit"] = out("git", "-C", str(ROOT), "rev-parse", "--short=12", "HEAD")
        run["source_changed"] = bool(out("git", "-C", str(ROOT), "status", "--porcelain", "src"))
        run["cpu"] = next((l.split(":", 1)[1].strip() for l in open("/proc/cpuinfo", encoding="utf-8") if l.startswith("model name")), "unknown")
        run["system"] = " ".join(os.uname()[i] for i in (0, 2))
        samples.write(json.dumps({"run": run}) + "\n")
        gc.disable()
        for name in names or SECTIONS:
            for case, values in SECTIONS[name](benches).items():
                samples.write(json.dumps({"section": name, "case": case, "values": [float(f"{v:.6g}") for v in values]}) + "\n")
            assert not gc.isenabled()


if __name__ == "__main__":
    main(*sys.argv[1:])
