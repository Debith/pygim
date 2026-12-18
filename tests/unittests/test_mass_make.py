# -*- coding: utf-8 -*-
"""pygim.mass_make at its edges. docs/examples/each/example_02_mass_make.py pins the API; these
pin what it must not do: hand back a wrong class, lose or leak a reference, or swallow an error."""

import functools
import gc
import sys

import pytest

import pygim
from pygim import Id, Uuid, mass_make
from pygim.errors import ArgumentError, GimOptionError, InvalidValueError


class Plain:
    def __init__(self, *args, **kwargs):
        self.args, self.kwargs = args, kwargs


def test_it_is_a_top_level_name_whose_home_is_pygim():
    assert "mass_make" in pygim.__all__
    assert mass_make.__module__ == "pygim" and mass_make.__name__ == "mass_make"


def test_the_names_before_mass_make_are_gone():
    assert not hasattr(pygim, "mass_produce") and "mass_produce" not in pygim.__all__
    assert "__mass_produce__" not in vars(Uuid) and "__mass_produce__" not in vars(Id)
    assert "__massmake__" in vars(Uuid) and "__massmake__" in vars(Id)


def test_arguments_reach_every_call_unchanged():
    shared = []
    made = mass_make(Plain, 3, 1, shared, key="v", other=shared)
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

    assert outcome(lambda: mass_make(cls, n, *args, **kwargs)) == outcome(lambda: [cls(*args, **kwargs) for _ in range(n)])


def test_each_object_is_its_own():
    first, second = mass_make(Slotted, 2, "same")
    first.value = "changed"
    assert second.value == "same"


def test_a_class_may_take_keywords_named_cls_and_n():
    assert mass_make(Plain, 2, n=5, cls=6)[1].kwargs == {"n": 5, "cls": 6}


def test_into_reaches_a_class_through_partial():
    assert mass_make(functools.partial(Plain, into=7), 1)[0].kwargs == {"into": 7}


def test_none_made_is_an_empty_list():
    assert mass_make(Plain, 0) == [] and mass_make(Uuid, 0) == [] and mass_make(Id, 0, into=bytes) == b""


@pytest.mark.parametrize("cls", [Plain, Uuid, Id])
def test_a_count_is_an_int_of_0_or_more(cls):
    with pytest.raises(InvalidValueError):
        mass_make(cls, -1)
    for n in (1.5, "3", None):
        with pytest.raises(ArgumentError):
            mass_make(cls, n)


def test_what_is_not_callable_is_refused_even_for_none_made():
    for n in (0, 3):
        with pytest.raises(ArgumentError):
            mass_make(5, n)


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
        mass_make(Fails, 10)
    gc.collect()
    assert alive == []


@pytest.mark.skipif(not hasattr(sys, "getrefcount"), reason="counts references")
def test_it_keeps_no_reference_to_the_class_or_its_arguments():
    class Local:
        def __init__(self, a, *, k): ...

    a, k = object(), object()
    before = [sys.getrefcount(x) for x in (a, k)]
    for _ in range(50):
        mass_make(Local, 20, a, k=k)
    assert [sys.getrefcount(x) for x in (a, k)] == before


def test_the_list_is_not_seen_half_made():
    """The collector can hand out any object it tracks, so it must not track a list with empty slots."""
    half = []

    def look():
        if len(half) < 3:
            half.append(sum(1 for o in gc.get_objects() if type(o) is list and len(o) == 4321))
        return object()

    made = mass_make(look, 4321)
    assert half == [0, 0, 0]
    assert gc.is_tracked(made)


# -- the hook ---------------------------------------------------------------------------------------

class Hooked:
    @classmethod
    def __massmake__(cls, n, *args, into, **kwargs):
        return (cls, n, args, into, kwargs)


def test_the_hook_gets_the_count_the_arguments_and_into():
    assert mass_make(Hooked, 4, 1, k=2) == (Hooked, 4, (1,), list, {"k": 2})
    assert mass_make(Hooked, 4, into=bytes) == (Hooked, 4, (), bytes, {})


def test_count_and_into_are_checked_before_the_hook():
    with pytest.raises(InvalidValueError):
        mass_make(Hooked, -1)
    with pytest.raises(GimOptionError):
        mass_make(Hooked, 1, into=tuple)


def test_what_the_hook_returns_or_raises_is_the_callers():
    class Odd:
        @staticmethod
        def __massmake__(n, *, into):
            if n == 0:
                raise LookupError("none left")
            return None

    assert mass_make(Odd, 1) is None
    with pytest.raises(LookupError, match="none left"):
        mass_make(Odd, 0)


def test_an_inherited_hook_is_not_used():
    class Child(Hooked): ...

    made = mass_make(Child, 2)
    assert [type(m) for m in made] == [Child, Child]
    with pytest.raises(ArgumentError):
        mass_make(Child, 2, into=bytes)


def test_an_instance_is_called_not_its_class_hook():
    class Maker:
        def __call__(self):
            return "called"

        @staticmethod
        def __massmake__(n, *, into):
            return ["hook"] * n

    assert mass_make(Maker(), 2) == ["called", "called"]
    assert mass_make(Maker, 2) == ["hook", "hook"]


def test_ids_made_at_once_are_new_so_they_take_no_value_to_read():
    text = str(Uuid())
    for call in (lambda: mass_make(Uuid, 2, text), lambda: mass_make(Id, 2, Id().hex), lambda: mass_make(Uuid, 2, bits=128)):
        with pytest.raises(TypeError):
            call()
    with pytest.raises(InvalidValueError):
        mass_make(Id, 2, bits=100)


def test_the_ids_have_no_bulk_methods_of_their_own():
    for cls in (Uuid, Id):
        assert not hasattr(cls, "many") and not hasattr(cls, "many_bytes")
