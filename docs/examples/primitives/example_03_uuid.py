# type: ignore
"""A random id as databases store one: ``pygim.Uuid``.

A ``Uuid`` is 128 bits in the standard UUID form. ``Uuid()`` makes a new one,
version 4: 122 random bits, the version and variant bits fixed. Any standard
UUID reads in, whatever its version, so an id a database made is a ``Uuid``
too; pygim only ever makes version 4.

Each thread makes its ids from its own generator, seeded from the operating
system, with no lock between threads; a forked child seeds again, so it never
repeats its parent's ids.

This example demonstrates:
- Making ids, one or many at a time
- Reading one in from text, bytes, an int or Python's ``uuid.UUID``
- Its text, bytes, int and version, as ``uuid.UUID`` gives them
- Comparing, hashing, sorting and pickling by value
- What it refuses, and what it raises
"""

import pickle
import uuid

from pygim import Uuid, mass_make
from pygim.errors import ArgumentError, InvalidValueError

# ----------------------------------------------------------------------------
# 1. Uuid() makes a new version 4 id; no two are alike
# ----------------------------------------------------------------------------
order_id = Uuid()
assert order_id.version == 4
assert order_id != Uuid()
assert uuid.UUID(bytes=bytes(order_id)).version == 4      # Python reads it as the same version 4

# Many at once: a list of ids, or their bytes end to end for a database or an array.
batch = mass_make(Uuid, 1000)
assert len(batch) == len(set(batch)) == 1000
packed = mass_make(Uuid, 1000, into=bytes)
assert len(packed) == 16 * 1000
assert Uuid.from_bytes(packed[16:32]).version == 4

# ----------------------------------------------------------------------------
# 2. Any standard UUID reads in, whatever made it
# ----------------------------------------------------------------------------
text = "6ba7b810-9dad-11d1-80b4-00c04fd430c8"     # a version 1 id, made by a clock
known = Uuid(text)
assert known.version == 1                         # read in as it is; never made by pygim
assert str(known) == text
assert repr(known) == f"Uuid('{text}')"

# The spellings uuid.UUID reads: braces, a urn, no dashes, either case.
for spelling in ("{6BA7B810-9DAD-11D1-80B4-00C04FD430C8}",
                 "urn:uuid:6ba7b810-9dad-11d1-80b4-00c04fd430c8",
                 "6ba7b8109dad11d180b400c04fd430c8"):
    assert Uuid(spelling) == known

# From bytes (16 of them, most significant first), an int, or Python's own uuid.UUID.
assert Uuid.from_bytes(bytes(known)) == known
assert Uuid.from_int(int(known)) == known
assert Uuid(uuid.UUID(text)) == known

# ----------------------------------------------------------------------------
# 3. Its forms are uuid.UUID's
# ----------------------------------------------------------------------------
python_uuid = uuid.UUID(text)
assert str(known) == str(python_uuid)
assert bytes(known) == python_uuid.bytes
assert int(known) == python_uuid.int
assert known.hex == python_uuid.hex
assert uuid.UUID(str(order_id)) == uuid.UUID(bytes=bytes(order_id))   # back to Python's, by text or bytes

# ----------------------------------------------------------------------------
# 4. A value: equal, hashed and ordered by its 128 bits; immutable; it pickles
# ----------------------------------------------------------------------------
assert Uuid(text) == known and hash(Uuid(text)) == hash(known)
assert len({known, Uuid(text), order_id}) == 2
low, high = Uuid.from_int(1), Uuid.from_int(2)
assert low < high and sorted([high, low]) == [low, high]   # by value, as uuid.UUID orders
assert pickle.loads(pickle.dumps(order_id)) == order_id
try:
    order_id.hex = "0" * 32
except AttributeError:
    pass
else:
    raise AssertionError("a Uuid cannot be changed")

# ----------------------------------------------------------------------------
# 5. What it refuses
# ----------------------------------------------------------------------------
for bad in ("not a uuid", "6ba7b810-9dad-11d1-80b4-00c04fd430c", "6ba7b810-9dad-11d1-80b4-00c04fd430cz"):
    try:
        Uuid(bad)
    except InvalidValueError:                     # also a ValueError, as uuid.UUID raises
        pass
    else:
        raise AssertionError(f"{bad!r} is not a UUID")
for bad_bytes in (b"", b"\x00" * 15, b"\x00" * 17):
    try:
        Uuid.from_bytes(bad_bytes)
    except InvalidValueError:
        pass
    else:
        raise AssertionError("a Uuid is 16 bytes")
for bad_int in (-1, 1 << 128):
    try:
        Uuid.from_int(bad_int)
    except InvalidValueError:
        pass
    else:
        raise AssertionError("a Uuid's int is 0 to 2**128 - 1")
try:
    Uuid(42)
except ArgumentError:                             # also a TypeError
    pass
else:
    raise AssertionError("an int is read by Uuid.from_int")

print("example_03_uuid OK")
