# What the id engine costs as pygim ships it

Three questions about `kernel/rng/` and the ids built on it:

1. Which way to a fresh number is the fastest: the table a thread keeps, which is the default, or one of
   three others?
2. From what size should `mass_make(Uuid, n, into=bytes)` write its bytes without the GIL, and how often
   may it take the GIL back to handle signals?
3. What would one large request gain from being split over threads, and what does the seeded fill gain
   from the threads it can already take?

The [older study](../2026-12-13T2030Z-id-generation/README.md) compared the kinds of way there are, as
prototypes in a program of their own. This one times the headers pygim ships, inside an extension.

## The four ways

| way | ships | how it gets a number |
|---|---|---|
| table | yes, the default (`per_thread_table<>`) | each thread's table of 1024 numbers, filled by four streams at once |
| direct | yes (`per_thread_direct`) | one stream a thread, stepped once a number |
| fixed | no, a candidate | the table; an array whose size the compiler knows, as a uuid's is, skips the copy loop |
| streams | no, a candidate | the table's four streams, with no table between them and the caller |

## How it was measured

- `bench.cpp` includes pygim's own headers and is built as a Python extension, so finding a thread's state
  costs what it costs in `pygim.utils`.
- Two builds: `conda`, with the flags the extension gets on this machine (GCC 14.3), and `wheel`, as a
  release builds it (GCC 14.2, no `-march`).
- Each build comes in six layouts: the same code, its functions and loops aligned differently. Where a loop
  happens to lie changes these times by as much as the ways differ, so one way counts as faster only when
  its slowest layout beats the other's fastest. A cell gives the median of the layouts, and in brackets
  the fastest and the slowest.
- Threads are pinned, one to a core up to eight. Starting them and seeding them is outside the time.
- The cases of a section run in a new random order each round, 7 to 11 rounds (99 for starting threads).
  Python's cyclic collector is off.
- All but the part with the GIL off was run twice, twenty minutes apart, and the tables pool both runs.
  Between the two, the median case of each section moved by 2% at most (starting threads, 10%); single
  cases beside busy threads moved by up to 40%.
- x86-64 with AVX2, 8 cores and 16 threads, 32 MiB of L3, Linux in a virtual machine. Python 3.12.13
  and 3.15.2, and 3.14.10 without the GIL.

`samples.jsonl` has every sample, and before each run its compiler, flags, commit and the hashes of what was
timed. `measure.py` makes it, `tables.py` prints the tables below from it.

## One fresh number

ns an id on one thread, `conda`:

| way | 128 bits | 256 bits | 1024 bits | 128 bits, packed |
|---|---|---|---|---|
| table | 7.14 (7.05 to 7.25) | 16.71 (16.37 to 16.93) | 20.60 (20.40 to 20.65) | 1.48 (1.46 to 1.52) |
| direct | 5.57 (5.52 to 5.66) | 16.68 (16.61 to 17.14) | 25.74 (25.46 to 26.08) | 2.10 (2.05 to 2.15) |
| fixed | 5.35 (5.33 to 5.37) | 16.58 (16.31 to 16.83) | 20.65 (19.89 to 20.83) | 1.51 (1.48 to 1.56) |
| streams | 6.75 (6.70 to 6.82) | 21.37 (21.21 to 21.64) | 19.80 (19.71 to 20.06) | 1.39 (1.35 to 1.43) |

The same, `wheel`:

| way | 128 bits | 256 bits | 1024 bits | 128 bits, packed |
|---|---|---|---|---|
| table | 9.47 (9.42 to 9.50) | 16.24 (15.87 to 16.47) | 20.02 (19.69 to 20.14) | 1.49 (1.47 to 1.69) |
| direct | 8.39 (8.33 to 8.42) | 16.88 (16.59 to 17.31) | 25.87 (25.14 to 26.24) | 2.13 (2.06 to 2.25) |
| fixed | 8.43 (8.35 to 8.51) | 16.02 (15.98 to 16.37) | 20.16 (19.90 to 20.40) | 1.53 (1.48 to 1.56) |
| streams | 8.90 (8.84 to 8.95) | 19.89 (19.63 to 20.07) | 19.58 (19.48 to 19.72) | 1.40 (1.38 to 1.47) |

Million 128-bit ids a second on 1, 8 and 16 threads, `conda`:

| way | one at a time | packed |
|---|---|---|
| table | 140 / 688 / 1006 | 674 / 3369 / 5253 |
| direct | 179 / 864 / 1263 | 477 / 2230 / 3684 |
| fixed | 187 / 904 / 1398 | 663 / 3349 / 4791 |
| streams | 148 / 719 / 1114 | 722 / 3810 / 6080 |

The same, `wheel`:

| way | one at a time | packed |
|---|---|---|
| table | 106 / 634 / 975 | 672 / 3348 / 5433 |
| direct | 119 / 751 / 1181 | 469 / 2237 / 3516 |
| fixed | 119 / 774 / 1217 | 654 / 3292 / 5233 |
| streams | 112 / 672 / 1023 | 715 / 3800 / 5875 |

ns a Python object, from classes alike but for how they get their number:

| class | conda | wheel |
|---|---|---|
| no number | 179 (162 to 186) | 172 (154 to 175) |
| table | 188 (170 to 196) | 171 (167 to 183) |
| direct | 188 (172 to 200) | 179 (166 to 185) |
| fixed | 183 (172 to 196) | 176 (169 to 187) |
| streams | 185 (179 to 196) | 172 (164 to 187) |
| `pygim.Uuid()` | 213 | 202 |
| `object()` | 24 | 24 |

- **No way is the fastest everywhere.** One 128-bit id is fastest from fixed and direct, and slowest from
  the table. At 256 bits the first three are within 1 ns of each other, and streams takes about 4 ns more.
  At 1024 bits and packed, direct is the slowest and streams is 2 to 6% ahead of the table, with spreads
  that touch in the wheel's build.
- **Python sees none of it.** Making an object takes about 180 ns, and the classes' spreads overlap,
  the one with no number included.
- **The table's 2.0 ns was the prototype's.** What ships takes 7.1 ns here and 9.5 in a wheel.
- Nothing is shared between threads: eight make five to six times what one makes, and sixteen, two to a
  core, seven to ten times.

## Filling a buffer

ns a 64-bit number, a buffer of 1024 at a time:

| loop | conda | wheel |
|---|---|---|
| one stream | 0.70 (0.69 to 0.70) | 0.70 (0.70 to 0.72) |
| four, one at a time | 1.50 (1.48 to 1.50) | 1.51 (1.50 to 1.52) |
| four at once | 0.27 (0.27 to 0.27) | 0.27 (0.27 to 0.27) |
| sixteen, four at once | 0.27 (0.27 to 0.28) | 0.27 (0.27 to 0.27) |

- Four streams stepped at once (AVX2) are 2.6 times as fast as one stream. Sixteen are no faster.
- The same four stepped one at a time are less than half as fast as one stream. That is the table's fill on
  a CPU without AVX2, where direct is likely the better way.

## The GIL

Ids a second when every request lets go of the GIL, over ids a second when every request keeps it, on 1, 2,
4 and 8 Python threads that pack at once:

| request | Python 3.12 | Python 3.15 |
|---|---|---|
| 4 KiB | 0.91 / 0.37 / 0.05 / 0.03 | 0.91 / 0.34 / 0.05 / 0.03 |
| 16 KiB | 0.96 / 1.55 / 0.11 / 0.09 | 0.97 / 1.45 / 0.11 / 0.09 |
| 64 KiB | 0.98 / 1.91 / 0.74 / 0.30 | 0.98 / 1.90 / 0.68 / 0.30 |
| 128 KiB | 0.98 / 1.97 / 3.26 / 0.59 | 0.99 / 1.98 / 3.23 / 0.58 |
| 256 KiB | 1.01 / 1.95 / 3.78 / 1.29 | 1.00 / 1.97 / 3.76 / 1.29 |
| 512 KiB | 1.00 / 1.99 / 3.88 / 3.16 | 1.00 / 2.03 / 3.80 / 2.74 |
| 1 MiB | 1.01 / 1.98 / 3.92 / 6.02 | 1.00 / 2.02 / 3.91 / 5.74 |
| 15 MiB | 1.00 / 1.78 / 2.03 / 2.00 | 0.99 / 1.79 / 2.11 / 2.13 |

Million ids a second on 1, 2, 4 and 8 threads, Python 3.12. `pygim` is `mass_make(Uuid, n, into=bytes)` as it
ships, its Python call included:

| request | GIL kept | GIL let go | pygim |
|---|---|---|---|
| 4 KiB | 493 / 475 / 474 / 450 | 450 / 176 / 22 / 14 | 170 / 166 / 163 / 163 |
| 16 KiB | 629 / 607 / 602 / 596 | 602 / 943 / 66 / 52 | 404 / 394 / 390 / 390 |
| 64 KiB | 677 / 652 / 650 / 632 | 667 / 1244 / 478 / 191 | 624 / 602 / 593 / 585 |
| 128 KiB | 684 / 658 / 657 / 645 | 673 / 1299 / 2143 / 380 | 682 / 662 / 653 / 645 |
| 256 KiB | 682 / 670 / 664 / 644 | 687 / 1308 / 2507 / 833 | 717 / 697 / 686 / 669 |
| 512 KiB | 685 / 671 / 663 / 653 | 684 / 1334 / 2570 / 2061 | 720 / 1403 / 2521 / 1344 |
| 1 MiB | 682 / 667 / 661 / 648 | 686 / 1320 / 2594 / 3900 | 743 / 1416 / 2685 / 2374 |
| 15 MiB | 656 / 606 / 604 / 565 | 656 / 1080 / 1229 / 1128 | 714 / 1187 / 1182 / 1126 |

- **A short request must keep the GIL.** Eight threads that let go of it for 4 KiB pack 3% of what they
  pack when they keep it: each waits its turn to take it back.
- 256 KiB is the first size at which letting go costs nothing that shows, on either Python. pygim lets go
  from 512 KiB, where eight threads gain about three times.
- At 15 MiB the gain stops at two times. Why was not looked into.

Ten million ids (153 MiB) packed beside 0, 1 and 3 threads that run Python code, in ms, by how often the
fill takes the GIL back to handle signals:

| a stop every | Python 3.12 | Python 3.15 |
|---|---|---|
| 4 MiB | 82 / 285 / 4276 | 86 / 288 / 1370 |
| 16 MiB | 82 / 136 / 1583 | 85 / 138 / 456 |
| 64 MiB | 82 / 100 / 365 | 85 / 102 / 194 |
| never | 82 / 90 / 193 | 85 / 92 / 110 |

- Alone, a stop costs nothing that shows. Beside busy threads each stop is a wait for the GIL: a stop every
  4 MiB makes 0.19 s into 4.3.
- pygim stops every 64 MiB, about 35 ms of work: the longest Ctrl-C waits when nothing else runs.

## With the GIL off

Million made a second by the number of threads that make them at once, free-threaded Python 3.14 run with
`-X gil=0`:

| made | 1 | 2 | 4 | 8 |
|---|---|---|---|---|
| objects of a Python class | 13.4 | 26.5 | 51.6 | 78.3 |
| of a pybind11 class, a constant in each | 4.2 | 4.2 | 4.1 | 2.8 |
| the same, an id in each | 4.1 | 4.1 | 4.1 | 2.7 |
| ids, packed | 553 | 974 | 1703 | 2258 |

- Packed ids gain four times from eight threads. Objects of a pybind11 class lose: eight threads make 0.7
  times what one makes, with an id in the object or without. The limit is in how pybind11 makes an object,
  not in the ids. A class written in Python gains almost six times.
- pygim does not declare that it runs without the GIL, so importing it turns the GIL on unless that option
  is given.

## Splitting one request

GB/s of one packed request in new memory, by the threads it is split over. pygim does not split one; the
caller's thread writes it all.

| request | 1 | 2 | 4 | 8 | 16 |
|---|---|---|---|---|---|
| 1,000,000 ids | 2.1 | 4.0 | 7.4 | 12.0 | 14.2 |
| 10,000,000 ids | 2.2 | 4.2 | 8.0 | 12.6 | 15.6 |

The seeded fill (`rng::seeded_blocks`), ns a 64-bit number, by the threads it is given. No part of pygim
gives it more than one yet.

| request | 1 | 2 | 4 | 8 | 16 |
|---|---|---|---|---|---|
| 1 MiB | 0.32 | 0.32 | 0.33 | 0.34 | 0.33 |
| 8 MiB | 0.45 | 0.35 | 0.39 | 0.37 | 0.38 |
| 64 MiB | 0.79 | 0.59 | 0.51 | 0.58 | 0.69 |
| 256 MiB | 0.74 | 0.54 | 0.52 | 0.61 | 0.79 |

It starts its threads anew at every call. Starting and joining that many that do nothing:

| threads | 1 | 3 | 7 | 15 |
|---|---|---|---|---|
| us | 65 | 125 | 274 | 632 |

- One packed request would go 3.5 times as fast on four threads and almost 6 times on eight.
- The seeded fill gains less. From 64 MiB on, four threads are the best, about 1.5 times as fast as one, and
  more are slower again. Below 4 MiB it has one whole block at most, so it runs on one thread whatever
  it is given.
- Starting its threads is about 30% of an 8 MiB fill and 3% of a 64 MiB one on four threads. A pool
  kept alive would help the small fills, not the large.

## Not measured

A CPU without AVX2, ARM, Windows, macOS, Clang and MSVC; a thread's first id, which reads its seed from the
system; what the table's 8 KiB a thread push out of the cache of a program that uses it for other things.
