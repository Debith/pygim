"""pygim.Uuid and pygim.Id from Python: one new id a call, many from one call, and text.

Sections:

1. **one**     — a new id a call, vs uuid.uuid4() and an object that holds nothing.
2. **many**    — mass_make into a list and into bytes, vs a comprehension.
3. **text**    — an id to text and back, vs uuid.UUID.
4. **threads** — eight threads, each packing a million ids, against one.

Run:  python benchmarks/ids.py [--no-save]
Each run appends its raw measurements + environment metadata to
``results/ids.jsonl`` (see ``_results.py``).
"""

import threading
import uuid

from tabulate import tabulate

from pygim import Id, Uuid, mass_make
from _results import save, wants_save

from _bench import best_fresh, ns

REPS = 9
N = 200_000
PACKED = 1_000_000


def section(title, cases):
    """Times each (label, ids it makes, callable) and prints ns an id; the raw seconds by label."""
    rows, raw = [], {}
    for label, n, fn in cases:
        seconds, _ = best_fresh(fn, REPS)
        raw[label] = {"seconds": seconds, "ids": n}
        rows.append([label, f"{ns(seconds, n):,.1f}"])
    print(f"\n## {title} (ns an id, best of {REPS})\n")
    print(tabulate(rows, headers=["call", "ns/id"], tablefmt="github"))
    return raw


def in_threads(threads):
    crew = [threading.Thread(target=mass_make, args=(Uuid, PACKED), kwargs={"into": bytes}) for _ in range(threads)]
    for t in crew:
        t.start()
    for t in crew:
        t.join()


def main():
    ids, theirs = [Uuid() for _ in range(N)], [uuid.uuid4() for _ in range(N)]
    texts = [str(i) for i in ids]
    sections = {
        "one": section(f"1. one, {N:,} calls in a comprehension", [
            ("object()", N, lambda: [object() for _ in range(N)]),
            ("Uuid()", N, lambda: [Uuid() for _ in range(N)]),
            ("Id()", N, lambda: [Id() for _ in range(N)]),
            ("Id(bits=1024)", N, lambda: [Id(bits=1024) for _ in range(N)]),
            ("uuid.uuid4()", N, lambda: [uuid.uuid4() for _ in range(N)])]),
        "many": section("2. many from one call", [
            ("mass_make(Uuid, 200_000)", N, lambda: mass_make(Uuid, N)),
            ("mass_make(Id, 200_000)", N, lambda: mass_make(Id, N)),
            ("mass_make(Uuid, 1_000_000, into=bytes)", PACKED, lambda: mass_make(Uuid, PACKED, into=bytes)),
            ("mass_make(Id, 1_000_000, into=bytes)", PACKED, lambda: mass_make(Id, PACKED, into=bytes))]),
        "text": section(f"3. text, {N:,} ids", [
            ("str(Uuid)", N, lambda: [str(i) for i in ids]),
            ("str(uuid.UUID)", N, lambda: [str(i) for i in theirs]),
            ("Uuid(text)", N, lambda: [Uuid(t) for t in texts]),
            ("uuid.UUID(text)", N, lambda: [uuid.UUID(t) for t in texts])]),
        "threads": section(f"4. threads, each packing {PACKED:,} ids", [
            (f"{t} thread{'s' * (t > 1)}", t * PACKED, lambda t=t: in_threads(t)) for t in (1, 2, 4, 8)]),
    }
    if wants_save():
        print(f"\nrecorded in {save('ids', sections, reps=REPS)}")


if __name__ == "__main__":
    main()
