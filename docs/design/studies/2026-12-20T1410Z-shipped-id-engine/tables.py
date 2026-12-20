"""Prints the README's tables from samples.jsonl: medians of a case's samples in every run of the same
build and Python, and of the layouts' medians.

    python tables.py
"""

import json
from pathlib import Path
from statistics import median

WAYS = ["table", "direct", "fixed", "streams"]
NEVER = 1 << 20   # what measure.py calls a piece larger than any fill


def measured():
    """{(build, Python): {(section, *case): the median of its samples}}, the samples of every run."""
    got = {}
    for line in open(Path(__file__).with_name("samples.jsonl"), encoding="utf-8"):
        row = json.loads(line)
        if "run" in row:
            cases = got.setdefault((row["run"]["build"], row["run"]["python"][:4]), {})
        else:
            cases.setdefault((row["section"], *row["case"]), []).extend(row["values"])
    return {kind: {case: median(values) for case, values in cases.items()} for kind, cases in got.items()}


def layouts(rows, section, *case):
    """The case's medians, one for each layout it was built in."""
    return [v for key, v in rows.items() if (key[0], *key[2:]) == (section, *case)]


def spread(values, digits):
    return f"{median(values):.{digits}f} ({min(values):.{digits}f} to {max(values):.{digits}f})"


def table(title, head, rows):
    print(f"\n{title}\n")
    for row in (head, ["---"] * len(head), *rows):
        print("| " + " | ".join(map(str, row)) + " |")


def main():
    got = measured()
    a, b, c, free = got["conda", "3.12"], got["wheel", "3.12"], got["conda", "3.15"], got["conda", "3.14"]
    threads = (1, 2, 4, 8, 16)
    sizes = [("one_at_a_time", 128), ("one_at_a_time", 256), ("one_at_a_time", 1024), ("packed", 128)]
    for build, rows in (("conda", a), ("wheel", b)):
        table(f"{build}: ns an id on one thread, median (fastest to slowest layout)",
              ["way", "128 bits", "256 bits", "1024 bits", "128 bits, packed"],
              [[way, *(spread([1e3 / v for v in layouts(rows, s, way, bits, 1)], 2) for s, bits in sizes)] for way in WAYS])
    for build, rows in (("conda", a), ("wheel", b)):
        table(f"{build}: million 128-bit ids a second on 1, 8 and 16 threads", ["way", "one at a time", "packed"],
              [[way, *(" / ".join(f"{median(layouts(rows, s, way, 128, t)):.0f}" for t in (1, 8, 16)) for s in ("one_at_a_time", "packed"))] for way in WAYS])

    table("ns a Python object", ["class", "conda", "wheel"],
          [[way, *(spread(layouts(rows, "one_object", way), 0) for rows in (a, b))] for way in ("no number", *WAYS)]
          + [[f"`{way}`", *(f"{rows['one_object', None, way]:.0f}" for rows in (a, b))] for way in ("pygim.Uuid()", "object()")])
    table("ns a 64-bit number, a buffer of 1024 at a time", ["loop", "conda", "wheel"],
          [[way, *(spread(layouts(rows, "fill", way), 2) for rows in (a, b))] for way in ("one stream", "four, one at a time", "four at once", "sixteen, four at once")])

    sizes = (256, 1024, 4096, 8192, 16_384, 32_768, 65_536, 1_000_000)
    size = lambda n: f"{n * 16 // 1024} KiB" if n < 65_536 else f"{n * 16 / 2**20:.0f} MiB"
    crew = threads[:4]
    table("ids a second with the GIL let go of, over ids a second with it kept, on 1, 2, 4 and 8 threads", ["request", "Python 3.12", "Python 3.15"],
          [[size(n), *(" / ".join(f"{rows['gil', 'let go', n, t] / rows['gil', 'kept', n, t]:.2f}" for t in crew) for rows in (a, c))] for n in sizes])
    table("million ids a second on 1, 2, 4 and 8 threads, Python 3.12", ["request", "GIL kept", "GIL let go", "pygim"],
          [[size(n), *(" / ".join(f"{a['gil', how, n, t]:.0f}" for t in crew) for how in ("kept", "let go", "pygim"))] for n in sizes])
    table("ms to pack ten million ids beside 0, 1 and 3 busy threads", ["a stop every", "Python 3.12", "Python 3.15"],
          [["never" if mib == NEVER else f"{mib} MiB", *(" / ".join(f"{rows['stops', mib, busy]:.0f}" for busy in (0, 1, 3)) for rows in (a, c))] for mib in (4, 16, 64, NEVER)])

    table("million made a second with the GIL off, by threads (Python 3.14t)", ["made", *crew],
          [[way, *(f"{free['without_gil', way, t]:.{0 if way == 'ids, packed' else 1}f}" for t in crew)]
           for way in ("objects of a Python class", "of a pybind11 class, a constant in each", "the same, an id in each", "ids, packed")])
    table("GB/s of one request, by the threads it is split over", ["request", *threads],
          [[f"{ids:,} ids", *(f"{a['split', ids, t]:.1f}" for t in threads)] for ids in (1_000_000, 10_000_000)])
    table("ns a 64-bit number of the seeded fill, by its threads", ["request", *threads],
          [[f"{mib} MiB", *(f"{a['seeded', mib, t]:.2f}" for t in threads)] for mib in (1, 8, 64, 256)])
    table("to start and join threads that do nothing", ["threads", 1, 3, 7, 15], [["us", *(f"{a['start_and_join', k]:.0f}" for k in (1, 3, 7, 15))]])


if __name__ == "__main__":
    main()
