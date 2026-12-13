# -*- coding: utf-8 -*-
"""pygim.Uuid and pygim.Id are random: these pin what randomness owes them. No two threads make the
same id, a forked child makes none its parent makes, and every bit that is not a version or a
variant bit is a fair coin. docs/examples/primitives/example_03_uuid.py and example_04_id.py pin the
API itself."""

import os
import subprocess
import sys
import threading
import uuid

import pytest

from pygim import Id, Uuid


def test_threads_making_ids_at_once_make_none_twice():
    made = [[] for _ in range(8)]
    start = threading.Barrier(8)

    def make(out):
        start.wait()
        for _ in range(5000):
            out.append(Uuid())
        out.extend(Uuid.many(5000))

    threads = [threading.Thread(target=make, args=(out,)) for out in made]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    every = [u for out in made for u in out]
    assert len(set(every)) == len(every) == 8 * 10000


FORK = """
import os
from pygim import Uuid

Uuid()   # the parent's numbers are drawn before the fork
read, write = os.pipe()
pid = os.fork()
if pid == 0:
    os.write(write, Uuid.many_bytes(64))
    os._exit(0)
os.close(write)
child = b""
while chunk := os.read(read, 4096):
    child += chunk
os.waitpid(pid, 0)
parent = Uuid.many_bytes(64)
ids = lambda b: {b[i:i + 16] for i in range(0, len(b), 16)}
assert len(child) == 16 * 64, len(child)
assert not ids(child) & ids(parent), "the child repeated its parent"
"""


@pytest.mark.skipif(not hasattr(os, "fork"), reason="the system has no fork")
def test_a_forked_child_makes_none_of_the_ids_its_parent_makes():
    """In a process of its own: the suite's threads make forking it unsafe."""
    ran = subprocess.run([sys.executable, "-c", FORK], capture_output=True, text=True, timeout=60)
    assert ran.returncode == 0, ran.stderr


def _bit_counts(ids, bits):
    counts = [0] * bits
    for value in ids:
        n = int(value)
        for b in range(bits):
            counts[b] += (n >> b) & 1
    return counts


def test_every_bit_of_a_uuid_but_version_and_variant_is_a_fair_coin():
    n = 20000
    counts = _bit_counts(Uuid.many(n), 128)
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
    counts = _bit_counts(Id.many(n, bits=bits), bits)
    assert all(abs(c - n / 2) < 6 * (n ** 0.5) / 2 for c in counts), [b for b, c in enumerate(counts) if abs(c - n / 2) >= 6 * (n ** 0.5) / 2]


@pytest.mark.parametrize("bits", range(128, 1025, 64))
def test_every_width_reads_back_through_hex_bytes_int_and_pickle(bits):
    import pickle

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


def test_ids_are_values_of_their_own_type():
    u, i = Uuid(), Id()
    assert (u == i) is False and (u != i) is True
    with pytest.raises(TypeError):
        u < i
    with pytest.raises(TypeError):
        Uuid() < uuid.uuid4()


def test_a_count_below_zero_is_refused():
    from pygim.errors import InvalidValueError

    for call in (lambda: Uuid.many(-1), lambda: Uuid.many_bytes(-1), lambda: Id.many(-1), lambda: Id.many_bytes(-1)):
        with pytest.raises(InvalidValueError):
            call()
    assert Uuid.many(0) == [] and Id.many_bytes(0) == b""
