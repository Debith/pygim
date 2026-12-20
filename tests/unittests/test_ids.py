# -*- coding: utf-8 -*-
"""pygim.Uuid and pygim.Id are random: these pin what randomness owes them. No two threads make the
same id, a forked child makes none its parent makes, and every bit that is not a version or a
variant bit is a fair coin. They also pin how making many behaves when the count is too large, a
signal arrives or other threads wait. docs/examples/primitives/example_03_uuid.py and
example_04_id.py pin the API itself."""

import gc
import os
import pickle
import random
import signal
import subprocess
import sys
import threading
import time
import uuid

import pytest

from pygim import Id, Uuid, mass_make
from pygim.errors import InvalidValueError


def test_threads_making_ids_at_once_make_none_twice():
    made = [[] for _ in range(8)]
    start = threading.Barrier(8)

    def make(out):
        start.wait()
        for _ in range(5000):
            out.append(Uuid())
        out.extend(mass_make(Uuid, 5000))

    threads = [threading.Thread(target=make, args=(out,)) for out in made]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    every = [u for out in made for u in out]
    assert len(set(every)) == len(every) == 8 * 10000


FORK = """
import os
from pygim import Uuid, mass_make

Uuid()   # the parent's numbers are drawn before the fork
read, write = os.pipe()
pid = os.fork()
if pid == 0:
    os.write(write, mass_make(Uuid, 64, into=bytes))
    os._exit(0)
os.close(write)
child = b""
while chunk := os.read(read, 4096):
    child += chunk
os.waitpid(pid, 0)
parent = mass_make(Uuid, 64, into=bytes)
ids = lambda b: {b[i:i + 16] for i in range(0, len(b), 16)}
assert len(child) == 16 * 64, len(child)
assert not ids(child) & ids(parent), "the child repeated its parent"
"""


def _in_a_process_of_its_own(code):
    ran = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, timeout=120)
    assert ran.returncode == 0, f"exit {ran.returncode}: {ran.stderr}"


@pytest.mark.skipif(not hasattr(os, "fork"), reason="the system has no fork")
def test_a_forked_child_makes_none_of_the_ids_its_parent_makes():
    """In a process of its own: the suite's threads make forking it unsafe."""
    _in_a_process_of_its_own(FORK)


TOO_MANY = """
import sys
from pygim import Id, Uuid, mass_make
from pygim.errors import GimOverflowError


def refused_with(error, cls, n, **options):
    try:
        mass_make(cls, n, **options)
    except error:
        return True
    raise AssertionError(f"{cls.__name__} {options} made {n}")


for cls, width, options in ((Uuid, 16, {}), (Id, 16, {}), (Id, 128, {"bits": 1024})):
    wraps = 2 * (sys.maxsize // width + 1)   # this many ids' bytes are 2**64, which a size wraps to 0
    for n in (wraps // 2, wraps, wraps + 1, sys.maxsize):
        refused_with(GimOverflowError, cls, n, into=bytes, **options)
        refused_with(MemoryError, cls, n, **options)
    refused_with(MemoryError, cls, sys.maxsize // width - 8, into=bytes, **options)   # a size, and no memory for it
"""


def test_more_ids_than_an_object_can_hold_are_refused():
    """In a process of its own: bytes made for a size that wrapped are written past their end."""
    _in_a_process_of_its_own(TOO_MANY)


SIGNALS = """
import gc
import signal
import time
from pygim import Id, Uuid, mass_make


class Stop(Exception): ...


def call(cls, n, into, stop_after=0):
    '''How long one call took, and how many unfinished lists the handler that stopped it was handed.'''
    unfinished = 0

    def stop(*_):
        nonlocal unfinished
        unfinished = sum(type(o) is list and len(o) == n for o in gc.get_objects())
        raise Stop

    signal.signal(signal.SIGALRM, stop)
    begin = time.perf_counter()
    signal.setitimer(signal.ITIMER_REAL, stop_after)
    try:
        mass_make(cls, n, into=into)
    except Stop:
        pass
    return time.perf_counter() - begin, unfinished


for cls in (Uuid, Id):
    for n, into in ((300_000, list), (12_000_000, bytes)):
        whole = min(call(cls, n, into)[0] for _ in range(3))
        stopped = [call(cls, n, into, stop_after=0.001) for _ in range(3)]
        soonest = min(took for took, _ in stopped)
        what = f"{cls.__name__} into {into.__name__}"
        assert soonest < 0.75 * whole, f"{what}: stopped after {soonest:.3f} s, a whole call takes {whole:.3f} s"
        assert not any(seen for _, seen in stopped), f"{what}: the collector handed out a list with empty slots"
"""


@pytest.mark.skipif(not hasattr(signal, "setitimer"), reason="the system has no interval timer")
def test_a_signal_stops_the_making_of_many_and_sees_no_half_made_list():
    """As Ctrl-C does. In a process of its own: a signal handler is the whole process's."""
    _in_a_process_of_its_own(SIGNALS)


@pytest.mark.parametrize("cls", [Uuid, Id])
def test_a_finished_list_is_the_collectors_again(cls):
    assert gc.is_tracked(mass_make(cls, 3)) and gc.is_tracked(mass_make(cls, 0))


def test_a_long_packed_fill_lets_other_threads_run_and_leaves_no_gap():
    """A thread that looks at the clock every millisecond sees the middle of the fill, not only its
    ends. The fill stops for signals on the way and goes on where it stopped."""
    n, seen, done = 8_000_000, [], threading.Event()

    def look():
        while not done.wait(0.001):
            seen.append(time.perf_counter())

    looking = threading.Thread(target=look)
    looking.start()
    try:
        begin = time.perf_counter()
        packed = mass_make(Uuid, n, into=bytes)
        end = time.perf_counter()
    finally:
        done.set()
        looking.join()
    quarter = (end - begin) / 4
    assert any(begin + quarter < t < end - quarter for t in seen)
    assert {Uuid.from_bytes(packed[16 * i:16 * i + 16]).version for i in (*range(0, n, 997), n - 1)} == {4}


@pytest.mark.parametrize("cls, options, n", [(Uuid, {}, 40_000), (Id, {}, 40_000), (Id, {"bits": 1024}, 5_000)])
def test_threads_packing_at_once_repeat_no_id(cls, options, n):
    """Batches on both sides of the size from which a fill goes without the GIL."""
    packed = [[] for _ in range(8)]
    start = threading.Barrier(8)

    def pack(out):
        start.wait()
        for count in (1, 7, n):
            out.append(mass_make(cls, count, into=bytes, **options))

    threads = [threading.Thread(target=pack, args=(out,)) for out in packed]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    width = len(packed[0][0])
    every = [b[i:i + width] for out in packed for b in out for i in range(0, len(b), width)]
    assert len(set(every)) == len(every) == 8 * (n + 8)
    if cls is Uuid:
        assert {Uuid.from_bytes(b).version for b in every} == {4}


def _bit_counts(ids, bits):
    counts = [0] * bits
    for value in ids:
        n = int(value)
        for b in range(bits):
            counts[b] += (n >> b) & 1
    return counts


def test_every_bit_of_a_uuid_but_version_and_variant_is_a_fair_coin():
    n = 20000
    counts = _bit_counts(mass_make(Uuid, n), 128)
    fixed = {76: 0, 77: 0, 78: 1, 79: 0, 62: 0, 63: 1}   # version 0100 at bits 76-79, variant 10 at 62-63
    for bit, count in enumerate(counts):
        if bit in fixed:
            assert count == fixed[bit] * n, f"bit {bit} is fixed"
        else:
            # 20000 coins: 6 standard deviations either side of 10000 is about +-424
            assert abs(count - n / 2) < 6 * (n ** 0.5) / 2, f"bit {bit} came up {count} of {n}"


@pytest.mark.parametrize("bits", [128, 192, 256, 512, 1024])
def test_every_bit_of_an_id_is_a_fair_coin(bits):
    n = 4000
    counts = _bit_counts(mass_make(Id, n, bits=bits), bits)
    assert all(abs(c - n / 2) < 6 * (n ** 0.5) / 2 for c in counts), [b for b, c in enumerate(counts) if abs(c - n / 2) >= 6 * (n ** 0.5) / 2]


@pytest.mark.parametrize("bits", range(128, 1025, 64))
def test_every_width_reads_back_through_hex_bytes_int_and_pickle(bits):
    made = Id(bits=bits)
    assert made.bits == bits and len(bytes(made)) == bits // 8 and len(made.hex) == bits // 4
    assert Id(made.hex) == made == Id.from_bytes(bytes(made)) == Id.from_int(int(made), bits=bits)
    assert pickle.loads(pickle.dumps(made)) == made


def test_a_uuid_python_made_reads_in_and_back_unchanged():
    for made in (uuid.uuid1(), uuid.uuid3(uuid.NAMESPACE_DNS, "pygim"), uuid.uuid4(), uuid.uuid5(uuid.NAMESPACE_URL, "x")):
        ours = Uuid(made)
        assert (str(ours), bytes(ours), int(ours), ours.version) == (str(made), made.bytes, made.int, made.version)


def test_a_uuid_of_another_variant_has_no_version_as_python_says():
    ncs = uuid.UUID("00000000-0000-1000-0000-000000000000")   # variant 0xx: NCS
    assert ncs.version is None and Uuid(ncs).version is None


DIGITS = "6ba7b8109dad11d180b400c04fd430c8"


@pytest.mark.parametrize("text", [
    DIGITS.upper(), "{" * 300 + DIGITS + "}" * 300, "}{" + DIGITS + "{", "-" * 500 + DIGITS + "-" * 500,
    "urn:" * 100 + "uuid:" * 100 + DIGITS, "uuurn:id:" + DIGITS, DIGITS[:9] + "urn:" + DIGITS[9:]])
def test_text_is_read_as_uuid_reads_it_whatever_its_length(text):
    assert str(Uuid(text)) == str(uuid.UUID(text))


@pytest.mark.parametrize("text", [
    "", "-", "{}", "urn:uuid:", DIGITS[1:], DIGITS + "0", DIGITS + "0" * 1000, "{" + DIGITS + "}-", "-{" + DIGITS + "}",
    DIGITS[:5] + "}" + DIGITS[5:], "g" + DIGITS[1:]])
def test_text_uuid_refuses_is_refused(text):
    with pytest.raises(ValueError):
        uuid.UUID(text)
    with pytest.raises(InvalidValueError):
        Uuid(text)


def read_or_none(cls, text):
    try:
        return str(cls(text))
    except ValueError:
        return None


def test_uuid_and_uuid_agree_on_text_put_together_at_random():
    """An id with up to five pieces dropped into it: prefixes whole, cut and nested, braces, dashes and
    digits. About a third still read; a digit too many, or a piece that is no prefix, is refused."""
    rng, read = random.Random(62), 0
    pieces = ["urn:", "uuid:", "uuurn:id:", "u", "urn", "id:", ":", "{", "}", "-", "--", "a", "F", "g"]
    for _ in range(20_000):
        text = DIGITS[:rng.choice((32, 32, 32, 31, 0))]
        for _ in range(rng.randrange(6)):
            at = rng.choice((0, len(text), rng.randint(0, len(text))))
            text = text[:at] + rng.choice(pieces) + text[at:]
        theirs = read_or_none(uuid.UUID, text)
        assert read_or_none(Uuid, text) == theirs, text
        read += theirs is not None
    assert 2_000 < read < 18_000   # both kinds were put together


@pytest.mark.parametrize("text", ["6ba7b810_dad11d180b400c04fd430c8", "+" + DIGITS[1:], " " + DIGITS[1:], "0x" + DIGITS[2:]])
def test_what_only_int_reads_is_no_uuid(text):
    """uuid.UUID hands its 32 characters to int(), which also takes an underscore, a sign, a space or
    0x where a digit belongs. Uuid takes digits."""
    uuid.UUID(text)
    with pytest.raises(InvalidValueError):
        Uuid(text)


def test_ids_are_values_of_their_own_type():
    u, i = Uuid(), Id()
    assert (u == i) is False and (u != i) is True
    with pytest.raises(TypeError):
        u < i
    with pytest.raises(TypeError):
        Uuid() < uuid.uuid4()
