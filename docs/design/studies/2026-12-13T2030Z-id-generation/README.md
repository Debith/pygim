# How long a random id takes: made on the fly, taken from a table, and other ways

What does a random id cost when it is made on the fly, taken from a table filled in advance, or made
another way? The ids are pygim's `Uuid` (version 4: 122 random bits) and `Id` (every bit
random) at 128, 256 and 1024 bits.

**A correction, 2026-12-20.** The numbers below are prototypes', in a program of their own. A
[later study](../2026-12-20T1410Z-shipped-id-engine/README.md) timed what pygim ships, inside an
extension and over several builds: an id from the shipped table takes 7.1 ns, not 2.0, and one made
directly 5.6. What holds is the order of the kinds: a generator a thread owns is far ahead of one
that threads share, of the system and of the CPU's own. Four things to know when reading the rest:

- The columns with work take off too much. The run of the work alone also times starting its
  threads, at 128 bits over half as many rounds, and one cell of `results.txt` is below zero (-3.1 ns).
- `rng_bench.cpp` cannot be built again: `rng_core.h` came from a branch that `kernel/rng/` has
  replaced. The later study times the fill that ships, 0.32 ns a number in cache.
- The first assertion of `py_refs.py` is always true. That its 3.14t run had the GIL off is shown by
  the line it printed, not by that check.
- The prototypes never free their tables, which costs the times nothing.

## How it was measured

- `idgen_bench.cpp`: every way as a function that hands out one id; each thread takes `n` ids back
  to back, or with about 40 ns of other work between them (as making an object is). Nanoseconds per
  id per thread = wall time / ids each thread took; the work alone is measured the same way and
  taken off. Nine runs, every way once per round (interleaved); min / median shown. Seeding and the
  first fill happen before the clock starts.
- Every way is checked before it is timed: 8 threads x 50,000 ids, the version 4 bits set, no id
  twice, every free bit seen as 0 and as 1.
- `py_refs.py`: Python's own ways and a bare `object()`, 1 and 8 threads, the cyclic collector off.
- x86-64 with AVX2, 8 cores and 16 threads, 32 MiB of L3, Linux in a virtual machine. GCC 15.2
  `-O2`, no `-march`: AVX2 and AES are chosen per function (`target` attribute), as a shipped wheel
  would. Python 3.12.13 and free-threaded 3.14.10. Build:
  `g++ -O2 -std=c++20 -pthread -o idgen_bench idgen_bench.cpp`.

`results.txt` holds the full output, with the hashes of the binary and the source, and the output
of `breakdown.cpp` and `table_take.cpp` (below).

## Results, 128 bits (ns per id per thread, min / median)

| Way | 1 thread | 8 threads | 1 thread, with work (min) |
|---|---:|---:|---:|
| table per thread, 256, xoshiro256++ four streams at once (AVX2) | 2.0 / 2.2 | 2.2 / 3.6 | 0.7 |
| on the fly: SplitMix64 per thread | 2.1 / 2.4 | 2.3 / 4.1 | 2.1 |
| on the fly: xoshiro256++ per thread | 3.1 / 3.3 | 3.2 / 3.5 | 3.1 |
| on the fly: AES-128 of a per-thread counter | 3.3 / 3.5 | 3.7 / 5.6 | 5.3 |
| on the fly: mt19937_64 per thread | 5.3 / 5.4 | 5.7 / 7.9 | 4.1 |
| table per thread, 16 / 256 / 4096, xoshiro256++ one stream | 3.6 to 4.0 | 4.0 to 4.3 | 1.3 to 2.6 |
| one generator for the process, one lock | 6.2 / 7.2 | 210 / 228 | 5.8 |
| one atomic counter and a random prefix (unique, not random) | 1.8 / 2.1 | 77 / 79 | 1.7 |
| table per thread, 4 KiB of `getrandom` at a time | 21.5 / 22.8 | 22.8 / 28.3 | 20.1 |
| RDRAND, the CPU's own generator | 33.6 / 35.0 | 38.6 / 43.6 | 36.4 |
| `getrandom` per id (a system call) | 37.1 / 43.6 | 43.6 / 51.0 | 36.9 |

Wider ids, 1 thread (min): at 256 bits the AVX2 table takes 3.4 ns and the others 5.3 to 8.1; at 1024
bits it takes 8.6 ns and the others 14.6 to 16.5. At 16 threads (two per core) every way takes about
twice as long, as the cores are shared.

Python, for scale (ns per id per thread, min):

| Way | 3.12, 1 thread | 3.12, 8 threads | 3.14t, 1 thread | 3.14t, 8 threads |
|---|---:|---:|---:|---:|
| `uuid.uuid4()` | 1252 | 159,451 | 965 | 2435 |
| `os.urandom(16)` | 376 | 156,496 | 361 | 444 |
| `object()`, an object with no id | 28 | 234 | 32 | 36 |

## Where an id's time goes

`breakdown.cpp` times each part alone, on one thread, with no harness around it (ns per 128-bit id):

| Part | ns |
|---|---:|
| fill the table, one stream | 1.50 |
| fill the table, four streams (AVX2), raw words | 0.58 |
| the same, with each id's version 4 bits set in a second pass | 0.89 |
| read one id back from a full table | 0.23 |
| make one id on the fly, one stream | 1.49 |

`table_take.cpp` shows what the rest is: finding the thread's table through a `thread_local`
pointer costs 1.2 ns a call (3.5 against 2.3 ns through a plain pointer).

**A correction, 2026-12-13.** The first run put the one-stream table at 6.4 to 7.3 ns, and this
page then said writing ids out and reading them back costs more than it saves. Both were wrong. GCC
packed the generic fill loop (`for (auto& w : x) w = g.next()`) into 128-bit SSE registers, which
took the table from 3.5 to 7.1 ns; the AVX2 fill, written with explicit intrinsics, was untouched.
The bench now keeps that fill out of line and away from the vectoriser
(`no-tree-slp-vectorize`), and every number on this page is from the corrected run. Reading an id
back costs 0.23 ns.

## What it shows

- **Anything shared stops scaling.** One lock or one atomic counter is as fast as any way on one
  thread and 30 to 45 times slower on eight. Each thread needs its own state.
- **The system and the CPU are too slow for every object.** `getrandom` and RDRAND take 21 to 37 ns,
  as much as making the object itself; a seed is all they are for.
- **A table pays when it is filled four streams at a time.** Filled by AVX2 it is the fastest at
  every width (2.0, 3.4, 8.6 ns). Filled one stream at a time it is about as fast as making the id on
  the fly: 3.6 to 4.0 against 3.1 ns at 128 bits, 5.3 to 5.5 against 8.1 at 256, 15 against 15 at 1024.
- **The id is a small part of an object's cost.** `object()` takes 28 ns; the spike's gimmick object
  took 47 ns against a plain one's 38. On the fly or from the table, the id is 2 to 3 ns of that.
- **Releasing the GIL for an id is ruinous on 3.12 with threads.** `os.urandom` and `uuid.uuid4()`
  release it for their system call; eight threads then wait on each other at every id (156 µs per
  id). pygim's ids never leave the thread and never release the GIL.
- SplitMix64 is as fast as the AVX2 table at 128 bits, but its 64-bit state repeats a stream after
  2^64 ids and two seeds can overlap; xoshiro256++'s 256-bit state, read whole from the system, is
  the design's reason for choosing it (`gimmick.md`, "The id").

Not measured: a 3.10 or 3.11 interpreter; ARM (NEON instead of AVX2); a machine without AVX2, where
the table would be filled one stream at a time.

## Bulk random numbers, for comparison

`rng_bench.cpp` times core/rng's bulk fill (`rng/core.h` on branch `core/rng`, copied beside it as
`rng_core.h` to build): 16 xoshiro256++ streams, four AVX2 groups of four, filling the caller's
buffer, the work split across threads in blocks of 262,144 numbers so a seed gives the same numbers
at any thread count.

| Buffer | AVX2, 1 thread | AVX2, 8 threads | one stream, 1 thread | one stream, 8 threads |
|---|---:|---:|---:|---:|
| 1 MiB (in cache) | 0.22 ns, 36 GB/s | 0.22 ns, 36 GB/s | 1.01 ns, 7.9 GB/s | 0.97 ns, 8.3 GB/s |
| 8 MiB | 0.22 ns, 36 GB/s | 0.20 ns, 41 GB/s | 0.86 ns, 9.4 GB/s | 0.36 ns, 22 GB/s |
| 1 GiB (memory) | 0.37 ns, 22 GB/s | 0.32 ns, 25 GB/s | 0.91 ns, 8.8 GB/s | 0.43 ns, 18.7 GB/s |

Nanoseconds per 64-bit number. A 128-bit id is two of them: 0.44 ns in bulk, against 2.0 ns taken one
at a time from the id table. Below 2 MiB the fill is one block and runs on one thread. numpy was not
measured: no environment here has it.
