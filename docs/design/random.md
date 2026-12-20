# Random numbers and random ids

Status: decided and built 2026-12-13 · Owner: Debith

pygim makes random numbers in one place, the kernel's engine (`src/_pygim_fast/kernel/rng/`), and
two kinds of id on top of it, the primitives `Uuid` and `Id` (`core/primitives/ids.h`). The engine is
C++ only. Python sees the ids, made through core, and nothing of the engine itself: the kernel is
not visible to Python, and whatever Python gets is exposed through core. The seeded generator gets no
Python name yet.

## One engine, a strategy per need

There are two needs. An object being made wants one fresh id now, from any thread, with no lock. A
caller filling a buffer wants many numbers fast, and the same numbers again for the same seed. Both
use one generator, xoshiro256++, with a strategy for each need, and a new need adds a strategy:

| Strategy | For | How |
|---|---|---|
| `rng::per_thread_table<>` (`rng::fresh`) | one id now, from any thread | each thread keeps a table of 1024 numbers that four streams fill at once (AVX2 where the CPU has it), seeded from the system; it takes its next number with no lock |
| `rng::per_thread_direct` | the same need without a table | each thread steps one generator per number |
| `rng::seeded_blocks` | many numbers, the same for a seed | blocks of 2^18 numbers, each block with 16 streams derived from the seed and its index, so any thread can fill any block |

Every strategy gives the same numbers with AVX2 as without it. A seed's bulk fill gives the same
numbers at any thread count and however the calls split it.

A forked child seeds itself again before its next number, so it never repeats what its parent draws
next. `kernel/platform/process.h`'s `at_fork` counts forks, and a thread compares that count at every
call. Where the system has no memory for the hook a fork would go uncounted, so every call seeds
again instead: slower, and still nothing a child shares with its parent.

The streams come from the seed by SplitMix64 (`rng::derive_stream`), the derivation datagen's
generator used before. datagen now draws from the engine (stream 0 of its seed), so one seed still
gives one table, though a different one from before.

## Why these strategies, measured

Two studies, on one machine (x86-64 with AVX2, 8 cores and 16 threads).

`docs/design/studies/2026-12-13T2030Z-id-generation/` compared the kinds of way there are, as
prototypes. On 8 threads a generator of its own took each thread 3.2 ns an id, one generator behind a
lock 210 ns, and a system call for every id 44 ns. So threads share nothing, and the system gives only
seeds.

`docs/design/studies/2026-12-20T1410Z-shipped-id-engine/` times the strategies as they ship, ns an id on
one thread:

| Strategy | a 128-bit id | a 1024-bit id | 128-bit ids, packed |
|---|---:|---:|---:|
| `per_thread_table<>` | 7.1 | 20.6 | 1.5 |
| `per_thread_direct` | 5.6 | 25.7 | 2.1 |

The table is ahead where many numbers are taken at once, the generator alone where an id is two of them.
From Python neither shows, as making the object takes about 180 ns.

The seeded fill takes 0.32 ns a number in cache. For 64 MiB, four threads take 0.51 ns a number against
one's 0.79, and more than four are slower again.

What the ids cost from Python 3.12 (`benchmarks/ids.py`, the fastest of 9 runs):

| Call | ns per id |
|---|---:|
| `uuid.uuid4()` | 1266 |
| `pygim.Uuid()` | 206 |
| `pygim.Id()` / `Id(bits=1024)` | 310 / 512 |
| `pygim.mass_make(Uuid, 1_000_000, into=bytes)` | 1.6 |
| `str(Uuid())` / `str(uuid.uuid4())` | 172 / 484 |
| `Uuid(text)` / `uuid.UUID(text)` | 427 / 690 |

## The ids

- **`Uuid`**: 128 bits in the standard UUID form, so a database stores it as one. It makes only
  version 4 and reads any version, as a database may hold others. It reads text, bytes, an int or a
  `uuid.UUID`, and gives back `uuid.UUID`'s text, bytes, int, hex and version. Text is read in
  `uuid.UUID`'s order, whatever its length: every `urn:` and `uuid:` dropped, braces stripped from
  the ends, dashes dropped, and 32 hex digits left. `uuid.UUID` then hands those 32 characters to
  `int()`, which also takes an underscore, a sign, a space or `0x` among them; `Uuid` takes digits.
- **`Id`**: every bit random. Its width is a number, `Id(bits=256)`, any multiple of 64 from 128 to
  1024, and text gives the width it was read from. Ids compare by width first,
  then by value, so ids of different widths never collide. The object has room for 1024 bits whatever
  its width, so for 128 bits a `Uuid` is the smaller one.
- Both are values: equal, hashed and ordered by their bits; immutable; they pickle. A `Uuid` never
  equals an `Id`.
- Many at once come from `pygim.mass_make(Uuid, n)`, as a list or, with `into=bytes`, as their
  bytes end to end for a database or an array ([mass_make.md](mass_make.md)).
- A value that is not an id raises `InvalidValueError` (a `ValueError`, as `uuid.UUID` raises). An
  argument of the wrong type raises `ArgumentError` (a `TypeError`).

The API, by example: `docs/examples/primitives/example_03_uuid.py` and `example_04_id.py`.

## Layers

`kernel/rng/` includes only the standard library and other kernel headers (`kernel/platform/` for
`at_fork`). `test_layering` refuses a kernel header that includes a layer above it.
`core/primitives/ids.h` is pybind-free and constexpr when its source of numbers is. Its Python face
is `utils/ids_adapter.h`.

## How it is proven

| Where | What |
|---|---|
| `tests/static/rng_proofs.cpp` (every build) | xoshiro256++ and SplitMix64 give their reference implementations' numbers; four streams deal round and a split fill continues one sequence; a new uuid keeps version 4's bits whatever the numbers |
| `tests/static/threads_stress.cpp`, parts `rng`, `rngfork` and `rnghook` (CI's threads-stress job, under ThreadSanitizer and AddressSanitizer with UndefinedBehaviorSanitizer) | AVX2 against the scalar path at every length and split; a seed's fill on 2, 8 and 16 threads against one thread's, from 1 to 32 blocks and in odd splits; requests across a table's end and longer than it; eight threads making ids with none twice; a forked child repeating none of its parent's numbers, also where no fork hook can be set |
| `tests/unittests/test_ids.py` | the same from Python, with every free bit a fair coin at each width; text read as `uuid.UUID` reads it; a count too large, a signal and other threads while many are made |
| `tests/unittests/test_datagen_seed.py` | datagen's seed still decides its table |
