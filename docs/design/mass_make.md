# Making many objects at once

Status: decided and built 2026-12-14 · Owner: Debith

`mass_make(cls, n)` makes `n` objects by calling `cls` n times and returns them as a list. It
works for any callable. A class with a faster way to make many of itself says so with a hook,
`__massmake__`, and `mass_make` uses it.

```python
from pygim import Id, Uuid, mass_make

ids = mass_make(Uuid, 1000)                          # a list of 1000 new ids
wide = mass_make(Id, 500, bits=256)                  # bits goes to Id
column = mass_make(Uuid, 1_000_000, into=bytes)      # 16 000 000 bytes, end to end
```

It began as `Uuid.many(1000)`. As a function that takes the class, the way `map` takes a function,
it makes many of any kind of object.

## What a caller sees

| Given | When | Then |
|---|---|---|
| a Python class `Particle(x, y, mass=1.0)` | `mass_make(Particle, 1000, 0.0, 0.0, mass=2.5)` | 1000 separate particles, each `Particle(0.0, 0.0, mass=2.5)` |
| `Uuid`, which has a hook | `mass_make(Uuid, 1000)` | 1000 different version 4 ids |
| the same | `mass_make(Uuid, 1000, into=bytes)` | 16 000 bytes; every 16 are one version 4 id |
| `class OrderId(Uuid)` with its own `__init__` | `mass_make(OrderId, 10)` | ten `OrderId`s, each `__init__` run |
| a class whose fourth call raises `LookupError` | `mass_make(cls, 10)` | that `LookupError`; the three made are freed |
| any class | Ctrl-C while `mass_make(cls, 100_000_000)` runs | `KeyboardInterrupt`; what was made is freed |

## The call

`mass_make(cls, n, /, *args, into=list, **kwargs)`

| Part | Meaning |
|---|---|
| `cls` | what is called: a class, or any callable. Positional only, so a class may take a keyword named `cls` or `n`. |
| `n` | how many, an int. Below 0 raises `InvalidValueError`; not an int, `ArgumentError`. More ids than a `bytes` object can hold raise `GimOverflowError`; more of anything than there is memory for, Python's `MemoryError`. |
| `*args`, `**kwargs` | passed unchanged to every call |
| `into` | what the objects come in: `list`, or `bytes` for a class whose hook writes them. Anything else raises `GimOptionError`. |

- An error from a call stops it and reaches the caller as it was raised. No partial list comes back.
- The same arguments go to every call, so a list passed in is shared by all the objects. That is
  what a loop calling `cls(*args)` does too.
- `into` is the one word a class cannot take for itself. `functools.partial(cls, into=x)` passes it.
- `set(mass_make(Uuid, n))` makes any other container, so `into` has no value for one.

### One call, followed

```text
mass_make(Uuid, 1000)
  cls callable?                 no  -> ArgumentError
  n an int, 0 or more?          no  -> ArgumentError / InvalidValueError
  into list or bytes?           no  -> GimOptionError
  Uuid's own __massmake__?  yes -> return Uuid.__massmake__(1000, into=list)
                                no, into=bytes -> ArgumentError
                                no  -> call cls(*args, **kwargs) n times into a list
```

`Uuid`'s hook makes the 1000 objects itself, each with its number from the kernel's engine, and calls
nothing of Python's between them. The hook is looked up once for the whole call, not once an object.

One helper fills every list, the plain loop's and the hooks' alike: `filled_list`, in
`utils/adapter_utils.h`. Until the list is full the garbage collector does not track it, so no other
code can find a list with empty slots. Every 1024 objects it handles signals, so Ctrl-C stops a long
call.

## Threads

Making an object needs the GIL, so threads that make objects take turns. Packed ids are not objects:
from 512 KiB on (32,768 ids of 128 bits), `into=bytes` writes them without the GIL, and threads that
pack at once run side by side.

A shorter fill keeps the GIL. A thread that lets go of it waits its turn to take it back, and among
busy threads that wait is longer than a short fill. A long fill takes the GIL back every 64 MiB to
handle signals, so Ctrl-C stops it too.

Both sizes are measured (`docs/design/studies/2026-12-20T1410Z-shipped-id-engine/`). Four threads that
pack 1 MiB at a time make four times the ids a second they would make with the GIL kept. Eight that let
go of it for 4 KiB would make 3% of theirs.

## The hook

```python
class Row:
    @staticmethod
    def __massmake__(n, *args, into, **kwargs):
        ...                                             # return what `into` asks for
```

`mass_make` checks `cls`, `n` and `into`, then returns what the hook returns, unchecked. The
hook's side of the contract:

- it returns `n` new objects in a list, or for `into=bytes` their bytes end to end;
- each object is what `cls(*args, **kwargs)` would make;
- it always gets `into`, and raises for one it does not make. Its error reaches the caller unchanged.

**Only the class's own hook counts, never an inherited one.** `Uuid`'s hook makes `Uuid`s. Were it
inherited, `mass_make(OrderId, 1000)` for a Python `class OrderId(Uuid)` would return a thousand
plain `Uuid`s and skip `OrderId.__init__`. A subclass that has no hook of its own is called n times,
which is slower and always right.

A hook takes the arguments it has a use for. `Uuid`'s takes none and `Id`'s only `bits`: many new ids
read no value, so `mass_make(Uuid, 3, text)` raises a `TypeError` instead of reading one id three
times.

**`into=bytes` needs a hook.** Without one it raises `ArgumentError`. Joining `bytes(obj)` instead
would be a trap: `bytes(5)` is five zero bytes, not the number 5.

Python reserves `__*__` names for itself. numpy's `__array__` and pygim's `__gim__` use the form all
the same, and so does `__massmake__`.

## What it costs

ns per object on Python 3.12, on one x86-64 machine (`benchmarks/mass_make.py`, 200 lists of 1000,
the fastest of 9 runs):

| Class | `[cls() for _ in range(n)]` | `mass_make(cls, n)` |
|---|---:|---:|
| `object` | 37 | 15 |
| Python class with `__init__` | 97 | 81 |
| `__slots__` class | 75 | 54 |
| dataclass | 109 | 89 |
| `Takes(5, b=6)` | 163 | 129 |
| `Uuid`, through its hook | 198 | 119 |
| `Id`, through its hook | 258 | 187 |

Without a hook it saves the loop's own cost, 17 to 34 ns an object; the class's own call stays.
`map` over a list of values already runs its loop in C, so `list(map(Uuid, texts))` gains nothing
here.

With `into=bytes` a `Uuid` takes 1.6 ns, a million at a time (`benchmarks/ids.py`).

## What was weighed

| Question | Chosen | Instead of |
|---|---|---|
| Name | `mass_make`, hook `__massmake__` | `many`, an adjective that does not say what happens; `make`, `replicate`, `bulk`; `mass_produce`, the first choice, shortened before release |
| Home | top level, `from pygim import mass_make`, built in the `each` extension | an extension of its own |
| `Uuid.many(n)` | gone: the hook replaces it, so there is one way to make many | kept beside the hook |
| `Uuid.many_bytes(n)` | `into=bytes`: the same job with another output, so an argument | a second function |

## Where it lives

`src/_pygim_fast/each/mass_make.h` holds it, bound by `each/bindings.cpp` beside `each`: one
applies a call to the objects you have, the other makes the objects. `Uuid`'s and `Id`'s hooks are in
`utils/ids_adapter.h`, with the two sizes above beside the fill they govern.

The API, by example: `docs/examples/each/example_02_mass_make.py`. The edges:
`tests/unittests/test_mass_make.py`, which also holds the plain loop to
`[cls(*args, **kwargs) for _ in range(n)]`, errors included.
