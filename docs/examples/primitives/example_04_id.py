# type: ignore
"""A random id with every bit random, as wide as asked: ``pygim.Id``.

An ``Id`` is random through and through: no version or variant bits, so a
128-bit ``Id`` has six more random bits than a ``Uuid``. ``Id(bits=...)``
chooses the width, any multiple of 64 from 128 to 1024; ``Id()`` is 128.
Its text is its bits in lowercase hex, two characters a byte.

It is made the way a ``Uuid`` is: each thread from its own generator, seeded
from the operating system, with no lock between threads.

This example demonstrates:
- Making ids of each width, one or many at a time
- Reading one in from hex, bytes or an int
- Comparing, hashing, sorting and pickling by value, width included
- What it refuses
"""

import pickle

from pygim import Id, Uuid, mass_make
from pygim.errors import ArgumentError, InvalidValueError

# ----------------------------------------------------------------------------
# 1. Id() is 128 random bits; Id(bits=...) is wider
# ----------------------------------------------------------------------------
session = Id()
assert session.bits == 128
assert len(str(session)) == 32                   # hex, two characters a byte
assert session != Id()

key = Id(bits=1024)
assert key.bits == 1024 and len(bytes(key)) == 128
assert 0 <= int(key) < 1 << 1024

batch = mass_make(Id, 500, bits=256)
assert len(set(batch)) == 500 and {i.bits for i in batch} == {256}
assert len(mass_make(Id, 500, bits=256, into=bytes)) == 32 * 500

# ----------------------------------------------------------------------------
# 2. Read in from hex, bytes or an int: the width is the input's
# ----------------------------------------------------------------------------
text = "00112233445566778899aabbccddeeff"
known = Id(text)
assert known.bits == 128 and str(known) == text and known.hex == text
assert repr(known) == f"Id('{text}')"
assert Id(text.upper()) == known
assert Id.from_bytes(bytes(known)) == known
assert Id.from_int(int(known)) == known                  # bits=128 unless told
assert Id.from_int(int(known), bits=256).bits == 256     # the same number, a wider id
assert Id(str(key)) == key                               # 256 hex characters: 1024 bits

# ----------------------------------------------------------------------------
# 3. A value: equal, hashed and ordered by width, then by its bits
# ----------------------------------------------------------------------------
assert Id(text) == known and hash(Id(text)) == hash(known)
assert Id.from_int(5) != Id.from_int(5, bits=256)        # a different width is a different id
assert Id.from_int(1) < Id.from_int(2)
assert Id.from_int(1 << 100) < Id.from_int(0, bits=256)  # narrower first
assert pickle.loads(pickle.dumps(key)) == key
assert Id.from_int(int(Uuid(text))) != Uuid(text)        # an Id never equals a Uuid

# ----------------------------------------------------------------------------
# 4. What it refuses
# ----------------------------------------------------------------------------
for bits in (0, 64, 100, 1088):
    try:
        Id(bits=bits)
    except InvalidValueError:                    # also a ValueError
        pass
    else:
        raise AssertionError(f"{bits} bits is not a width an Id takes")
for bad in ("", "xyz", "0" * 31, "0" * 30):
    try:
        Id(bad)
    except InvalidValueError:
        pass
    else:
        raise AssertionError(f"{bad!r} is not an Id's hex")
try:
    Id.from_int(1 << 128)
except InvalidValueError:
    pass
else:
    raise AssertionError("2**128 does not fit in 128 bits")
try:
    Id(3.5)
except ArgumentError:                            # also a TypeError
    pass
else:
    raise AssertionError("an Id reads hex text, bytes through from_bytes, ints through from_int")

print("example_04_id OK")
