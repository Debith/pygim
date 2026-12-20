"""pygim.mass_make against the comprehension it replaces: plain classes, then two with a hook.

Run:  python benchmarks/mass_make.py [--no-save]
Each run appends its raw measurements + environment metadata to
``results/mass_make.jsonl`` (see ``_results.py``).
"""

from dataclasses import dataclass

from tabulate import tabulate

from pygim import Id, Uuid, mass_make
from _results import save, wants_save

from _bench import best_fresh, ns

REPS = 9
CALLS, EACH = 200, 1000   # a short list each, so the objects and not the list's growth are timed


class Plain:
    def __init__(self):
        self.a = 1


class Slots:
    __slots__ = ("a",)

    def __init__(self):
        self.a = 1


@dataclass
class Data:
    a: int = 1


class Takes:
    def __init__(self, a, b=0):
        self.a, self.b = a, b


def main():
    raw, rows = {}, []
    for label, cls, args, kwargs in [("object", object, (), {}), ("Python class with __init__", Plain, (), {}), ("__slots__ class", Slots, (), {}),
                                     ("dataclass", Data, (), {}), ("Takes(5, b=6)", Takes, (5,), {"b": 6}),
                                     ("Uuid, through its hook", Uuid, (), {}), ("Id, through its hook", Id, (), {})]:
        if args:
            loop, _ = best_fresh(lambda: [[cls(5, b=6) for _ in range(EACH)] for _ in range(CALLS)], REPS)
        else:
            loop, _ = best_fresh(lambda: [[cls() for _ in range(EACH)] for _ in range(CALLS)], REPS)
        many, _ = best_fresh(lambda: [mass_make(cls, EACH, *args, **kwargs) for _ in range(CALLS)], REPS)
        raw[label] = {"comprehension_seconds": loop, "mass_make_seconds": many, "objects": CALLS * EACH}
        rows.append([label, f"{ns(loop, CALLS * EACH):,.0f}", f"{ns(many, CALLS * EACH):,.0f}"])
    print(f"\n## {CALLS} lists of {EACH:,} objects (ns an object, best of {REPS})\n")
    print(tabulate(rows, headers=["class", "[cls(...) for _ in range(n)]", "mass_make(cls, n, ...)"], tablefmt="github"))
    if wants_save():
        print(f"\nrecorded in {save('mass_make', {'classes': raw}, reps=REPS)}")


if __name__ == "__main__":
    main()
