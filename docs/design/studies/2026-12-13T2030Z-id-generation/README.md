# How long a random id takes: made on the fly, taken from a table, and other ways

Asked by Debith, 2026-12-13: "Measure how much time it takes to generate those IDs on fly vs table
vs other options?" The ids are pygim's `Uuid` (version 4: 122 random bits) and `Id` (every bit
random) at 128, 256 and 1024 bits.

## How it was measured

- `idgen_bench.cpp`: every way as a function that hands out one id; each thread takes `n` ids back
  to back, or with about 40 ns of other work between them (as making an object is). Nanoseconds per
  id per thread = wall time / ids each thread took; the work alone is measured the same way and
  taken off. Nine runs, every way once per round (interleaved); min / median shown. Seeding and the
  first fill happen before the clock starts.
- Every way is checked before it is timed: 8 threads x 50,000 ids, the version 4 bits set, no id
  twice, every free bit seen as 0 and as 1.
- `py_refs.py`: Python's own ways and a bare `object()`, 1 and 8 threads, the cyclic collector off.
- AMD Ryzen 7 5800X (8 cores, 16 threads), WSL2, GCC 15.2 `-O2`, no `-march`: AVX2 and AES are
  chosen per function (`target` attribute), as a shipped wheel would. Python 3.12.13 and free-threaded
  3.14.10. Build: `g++ -O2 -std=c++20 -pthread -o idgen_bench idgen_bench.cpp`.

`results.txt` holds the full output, with the hashes of the binary and the source.

## Results, 128 bits (ns per id per thread, min / median)

| Way | 1 thread | 8 threads | 1 thread, with work |
|---|---:|---:|---:|
| table per thread, 256, xoshiro256++ four streams at once (AVX2) | 2.0 / 2.2 | 2.2 / 3.5 | 0.9 / 1.8 |
| on the fly: SplitMix64 per thread | 2.1 / 2.3 | 2.2 / 3.9 | 2.4 / 2.9 |
| on the fly: xoshiro256++ per thread | 3.1 / 3.4 | 3.3 / 4.9 | 4.3 / 4.9 |
| on the fly: AES-128 of a per-thread counter | 3.3 / 3.6 | 4.2 / 5.9 | 5.8 / 6.6 |
| on the fly: mt19937_64 per thread | 5.3 / 5.6 | 7.0 / 9.6 | 5.1 / 5.7 |
| table per thread, 16 / 256 / 4096, xoshiro256++ one stream | 6.4 to 7.3 | 7.0 to 7.7 | 5.6 to 6.1 |
| one generator for the process, one lock | 6.2 / 6.8 | 216 / 226 | 5.8 / 9.3 |
| one atomic counter and a random prefix (unique, not random) | 1.9 / 2.0 | 76 / 78 | 1.6 / 3.6 |
| table per thread, 4 KiB of `getrandom` at a time | 21.9 / 22.6 | 23.8 / 28.6 | 22.1 / 24.2 |
| RDRAND, the CPU's own generator | 33.3 / 34.9 | 40.6 / 43.0 | 37.0 / 46.0 |
| `getrandom` per id (a system call) | 37.3 / 42.2 | 40.4 / 51.7 | 35.5 / 44.5 |

Wider ids, 1 thread (min): at 256 bits the AVX2 table takes 3.4 ns and the others 5.6 to 7.9; at 1024
bits it takes 8.8 ns and the others 14.1 to 17.0. At 16 threads (two per core) every way takes about
twice as long, as the cores are shared.

Python, for scale (ns per id per thread, min):

| Way | 3.12, 1 thread | 3.12, 8 threads | 3.14t, 1 thread | 3.14t, 8 threads |
|---|---:|---:|---:|---:|
| `uuid.uuid4()` | 1252 | 159,451 | 965 | 2435 |
| `os.urandom(16)` | 376 | 156,496 | 361 | 444 |
| `object()`, an object with no id | 28 | 234 | 32 | 36 |

## What it shows

- **Anything shared stops scaling.** One lock or one atomic counter is as fast as any way on one
  thread and 30 to 100 times slower on eight. Each thread needs its own state.
- **The system and the CPU are too slow for every object.** `getrandom` and RDRAND take 22 to 42 ns,
  as much as making the object itself; a seed is all they are for.
- **A table pays only when it is filled four streams at a time.** Filled one stream at a time, a
  table costs twice what making the id on the fly does at 128 bits (7.3 against 3.1 ns), and no less
  at 256 or 1024: writing ids out and reading them back costs more than it saves. Filled by AVX2 it
  is the fastest at every width (2.0, 3.4, 8.8 ns).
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
