# type: ignore
"""Making many objects at once with ``pygim.mass_produce``.

``mass_produce(cls, n)`` calls ``cls`` n times and returns the new objects as a
list. Every other argument goes to each call unchanged. A class that can make
many of itself faster says so with a ``__mass_produce__`` hook, as ``Uuid`` and
``Id`` do.

This example demonstrates:
- Making many of any class, with its arguments
- Random ids by the thousand, as objects or as one block of bytes
- Giving a class of your own a faster way
- What it refuses, and what it raises
"""

from dataclasses import dataclass

from pygim import Id, Uuid, mass_produce
from pygim.errors import ArgumentError, GimOptionError, InvalidValueError


@dataclass
class Particle:
    x: float
    y: float
    mass: float = 1.0


# ----------------------------------------------------------------------------
# 1. Any class, n times, with the arguments it takes
# ----------------------------------------------------------------------------
#                        ┌─ cls: what is called each time: a class or any callable
#                        │         ┌─ n: how many
#                        │         │     ┌─ the rest: the arguments of every call
#                        ▼         ▼     ▼
particles = mass_produce(Particle, 1000, 0.0, 0.0, mass=2.5)
assert len(particles) == 1000
assert particles[0] == Particle(0.0, 0.0, mass=2.5)
assert particles[0] is not particles[1]            # a new object each time
particles[0].x = 9.0
assert particles[1].x == 0.0

# Any callable will do, not only a class.
ticks = iter(range(100))
assert mass_produce(lambda: next(ticks), 3) == [0, 1, 2]

# ----------------------------------------------------------------------------
# 2. Random ids by the thousand
# ----------------------------------------------------------------------------
ids = mass_produce(Uuid, 1000)
assert len(set(ids)) == 1000
assert {i.version for i in ids} == {4}
assert {i.bits for i in mass_produce(Id, 10, bits=256)} == {256}

# into=bytes writes them end to end, for a database column or an array, and makes no object.
#                                 ┌─ into: what they come in, list (the default) or bytes
#                                 ▼
column = mass_produce(Uuid, 1000, into=bytes)
assert len(column) == 16 * 1000
assert Uuid.from_bytes(column[16:32]).version == 4
assert len(mass_produce(Id, 500, bits=256, into=bytes)) == 32 * 500


# ----------------------------------------------------------------------------
# 3. A class of your own with a faster way: the __mass_produce__ hook
# ----------------------------------------------------------------------------
class Ticket:
    issued = 0

    def __init__(self, number):
        self.number = number

    @staticmethod
    def __mass_produce__(n, *, into):
        if into is not list:
            raise TypeError("tickets come in a list")
        first = Ticket.issued                      # one step of the counter for all n, not n steps
        Ticket.issued += n
        return [Ticket(first + i) for i in range(n)]


assert [t.number for t in mass_produce(Ticket, 3)] == [0, 1, 2]
assert [t.number for t in mass_produce(Ticket, 2)] == [3, 4]


# A subclass does not inherit the hook: the hook makes the class it was written for.
class OrderId(Uuid):
    def __init__(self):
        super().__init__()
        self.paid = False


orders = mass_produce(OrderId, 10)
assert {type(o) for o in orders} == {OrderId}
assert [o.paid for o in orders] == [False] * 10

# ----------------------------------------------------------------------------
# 4. What it refuses
# ----------------------------------------------------------------------------
for error, call in [
    (InvalidValueError, lambda: mass_produce(Uuid, -1)),                  # also a ValueError
    (ArgumentError, lambda: mass_produce(Uuid, "ten")),                   # also a TypeError
    (GimOptionError, lambda: mass_produce(Uuid, 10, into=set)),           # set(...) around it does
    (ArgumentError, lambda: mass_produce(Particle, 10, 0, 0, into=bytes)),   # no hook to write them
]:
    try:
        call()
    except error:
        pass
    else:
        raise AssertionError(f"expected {error.__name__}")

print("example_02_mass_produce OK")
