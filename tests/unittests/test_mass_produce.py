# -*- coding: utf-8 -*-
"""pygim.mass_produce at its edges. docs/examples/each/example_02_mass_produce.py pins the API; these
pin what it must not do: hand back a wrong class, lose or leak a reference, or swallow an error."""

import functools
import gc
import sys

import pytest

import pygim
from pygim import Id, Uuid, mass_produce
from pygim.errors import ArgumentError, GimOptionError, InvalidValueError


class Plain:
    def __init__(self, *args, **kwargs):
        self.args, self.kwargs = args, kwargs


def test_it_is_a_top_level_name_whose_home_is_pygim():
    assert "mass_produce" in pygim.__all__
    assert mass_produce.__module__ == "pygim" and mass_produce.__name__ == "mass_produce"


def test_arguments_reach_every_call_unchanged():
    shared = []
    made = mass_produce(Plain, 3, 1, shared, key="v", other=shared)
    assert [(m.args, m.kwargs) for m in made] == [((1, shared), {"key": "v", "other": shared})] * 3
    assert all(m.args[1] is shared for m in made)


class Slotted:
    __slots__ = ("value",)

    def __init__(self, value=None):
        self.value = value


@pytest.mark.parametrize("cls, args, kwargs", [
    (int, (), {}), (int, ("ff", 16), {}), (complex, (1,), {"imag": 2}), (list, ("ab",), {}), (dict, (), {"a": 1}),
    (max, (3, 9), {"key": abs}), ("{}-{x}".format, (1,), {"x": 2}), (int, ("no",), {}), (len, (), {}), (dict, (1,), {}),
])
@pytest.mark.parametrize("n", [0, 1, 7])
def test_it_is_the_comprehension_in_one_call(cls, args, kwargs, n):
    def outcome(make):
        try:
            return make()
        except Exception as e:
            return type(e), str(e)

    assert outcome(lambda: mass_produce(cls, n, *args, **kwargs)) == outcome(lambda: [cls(*args, **kwargs) for _ in range(n)])


def test_each_object_is_its_own():
    first, second = mass_produce(Slotted, 2, "same")
    first.value = "changed"
    assert second.value == "same"


def test_a_class_may_take_keywords_named_cls_and_n():
    assert mass_produce(Plain, 2, n=5, cls=6)[1].kwargs == {"n": 5, "cls": 6}


def test_into_reaches_a_class_through_partial():
    assert mass_produce(functools.partial(Plain, into=7), 1)[0].kwargs == {"into": 7}


def test_none_made_is_an_empty_list():
    assert mass_produce(Plain, 0) == [] and mass_produce(Uuid, 0) == [] and mass_produce(Id, 0, into=bytes) == b""


@pytest.mark.parametrize("cls", [Plain, Uuid, Id])
def test_a_count_is_an_int_of_0_or_more(cls):
    with pytest.raises(InvalidValueError):
        mass_produce(cls, -1)
    for n in (1.5, "3", None):
        with pytest.raises(ArgumentError):
            mass_produce(cls, n)


def test_what_is_not_callable_is_refused_even_for_none_made():
    for n in (0, 3):
        with pytest.raises(ArgumentError):
            mass_produce(5, n)


def test_an_error_in_a_call_reaches_the_caller_and_frees_what_was_made():
    alive = []

    class Fails:
        def __init__(self):
            if len(alive) == 3:
                raise LookupError("the fourth")
            alive.append(1)

        def __del__(self):
            if alive:
                alive.pop()

    with pytest.raises(LookupError, match="the fourth"):
        mass_produce(Fails, 10)
    gc.collect()
    assert alive == []


@pytest.mark.skipif(not hasattr(sys, "getrefcount"), reason="counts references")
def test_it_keeps_no_reference_to_the_class_or_its_arguments():
    class Local:
        def __init__(self, a, *, k): ...

    a, k = object(), object()
    before = [sys.getrefcount(x) for x in (a, k)]
    for _ in range(50):
        mass_produce(Local, 20, a, k=k)
    assert [sys.getrefcount(x) for x in (a, k)] == before


def test_the_list_is_not_seen_half_made():
    """The collector can hand out any object it tracks, so it must not track a list with empty slots."""
    half = []

    def look():
        if len(half) < 3:
            half.append(sum(1 for o in gc.get_objects() if type(o) is list and len(o) == 4321))
        return object()

    made = mass_produce(look, 4321)
    assert half == [0, 0, 0]
    assert gc.is_tracked(made)


# -- the hook ---------------------------------------------------------------------------------------

class Hooked:
    @classmethod
    def __mass_produce__(cls, n, *args, into, **kwargs):
        return (cls, n, args, into, kwargs)


def test_the_hook_gets_the_count_the_arguments_and_into():
    assert mass_produce(Hooked, 4, 1, k=2) == (Hooked, 4, (1,), list, {"k": 2})
    assert mass_produce(Hooked, 4, into=bytes) == (Hooked, 4, (), bytes, {})


def test_count_and_into_are_checked_before_the_hook():
    with pytest.raises(InvalidValueError):
        mass_produce(Hooked, -1)
    with pytest.raises(GimOptionError):
        mass_produce(Hooked, 1, into=tuple)


def test_what_the_hook_returns_or_raises_is_the_callers():
    class Odd:
        @staticmethod
        def __mass_produce__(n, *, into):
            if n == 0:
                raise LookupError("none left")
            return None

    assert mass_produce(Odd, 1) is None
    with pytest.raises(LookupError, match="none left"):
        mass_produce(Odd, 0)


def test_an_inherited_hook_is_not_used():
    class Child(Hooked): ...

    made = mass_produce(Child, 2)
    assert [type(m) for m in made] == [Child, Child]
    with pytest.raises(ArgumentError):
        mass_produce(Child, 2, into=bytes)


def test_an_instance_is_called_not_its_class_hook():
    class Maker:
        def __call__(self):
            return "called"

        @staticmethod
        def __mass_produce__(n, *, into):
            return ["hook"] * n

    assert mass_produce(Maker(), 2) == ["called", "called"]
    assert mass_produce(Maker, 2) == ["hook", "hook"]


def test_ids_made_at_once_are_new_so_they_take_no_value_to_read():
    text = str(Uuid())
    for call in (lambda: mass_produce(Uuid, 2, text), lambda: mass_produce(Id, 2, Id().hex), lambda: mass_produce(Uuid, 2, bits=128)):
        with pytest.raises(TypeError):
            call()
    with pytest.raises(InvalidValueError):
        mass_produce(Id, 2, bits=100)


def test_the_ids_have_no_bulk_methods_of_their_own():
    for cls in (Uuid, Id):
        assert not hasattr(cls, "many") and not hasattr(cls, "many_bytes")
