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
- AMD Ryzen 7 5800X (8 cores, 16 threads), WSL2, Python 3.12.13 and 3.15.2.

`samples.jsonl` has every sample, and before each run its compiler, flags, commit and the hashes of what was
timed. `measure.py` makes it, `tables.py` prints the tables below from it.

## One fresh number

ns an id on one thread, `conda`:

| way | 128 bits | 256 bits | 1024 bits | 128 bits, packed |
|---|---|---|---|---|
| table | 7.20 (6.99 to 7.26) | 16.71 (16.32 to 16.97) | 20.66 (20.45 to 20.85) | 1.46 (1.44 to 1.53) |
| direct | 5.61 (5.52 to 5.68) | 16.83 (16.44 to 17.38) | 25.62 (25.53 to 26.30) | 2.09 (2.03 to 2.16) |
| fixed | 5.34 (5.29 to 5.44) | 16.58 (16.32 to 16.83) | 20.62 (19.87 to 20.85) | 1.47 (1.41 to 1.48) |
| streams | 6.73 (6.69 to 6.77) | 21.36 (21.13 to 21.67) | 19.84 (19.58 to 20.09) | 1.38 (1.35 to 1.39) |

The same, `wheel`:

| way | 128 bits | 256 bits | 1024 bits | 128 bits, packed |
|---|---|---|---|---|
| table | 9.42 (9.36 to 9.50) | 16.22 (15.85 to 16.57) | 19.85 (19.55 to 19.99) | 1.47 (1.44 to 1.90) |
| direct | 8.42 (8.30 to 8.48) | 16.84 (16.50 to 17.13) | 25.71 (25.25 to 26.41) | 2.14 (2.07 to 2.22) |
| fixed | 8.39 (8.33 to 8.43) | 16.07 (15.91 to 16.41) | 20.14 (19.74 to 20.37) | 1.48 (1.45 to 1.52) |
| streams | 8.88 (8.80 to 8.93) | 19.83 (19.60 to 19.93) | 19.45 (19.24 to 19.83) | 1.37 (1.35 to 1.43) |

Million 128-bit ids a second on 1, 8 and 16 threads, `conda`:

| way | one at a time | packed |
|---|---|---|
| table | 139 / 704 / 1000 | 686 / 3328 / 4949 |
| direct | 178 / 871 / 1227 | 479 / 2224 / 3719 |
| fixed | 187 / 893 / 1273 | 680 / 3374 / 4778 |
| streams | 149 / 710 / 1097 | 724 / 3792 / 5812 |

The same, `wheel`:

| way | one at a time | packed |
|---|---|---|
| table | 106 / 635 / 983 | 682 / 3389 / 5463 |
| direct | 119 / 751 / 1196 | 467 / 2215 / 3714 |
| fixed | 119 / 767 / 1226 | 674 / 3287 / 5195 |
| streams | 113 / 676 / 1037 | 730 / 3809 / 5922 |

ns a Python object, from classes alike but for how they get their number:

| class | conda | wheel |
|---|---|---|
| no number | 181 (162 to 186) | 171 (155 to 174) |
| table | 189 (170 to 200) | 173 (167 to 183) |
| direct | 187 (172 to 200) | 178 (167 to 188) |
| fixed | 186 (166 to 195) | 177 (171 to 188) |
| streams | 187 (178 to 199) | 172 (164 to 186) |
| `pygim.Uuid()` | 214 | 203 |
| `object()` | 26 | 24 |

- **No way is the fastest everywhere.** One 128-bit id is fastest from fixed and direct, and slowest from
  the table. At 256 bits the first three are within 1 ns of each other, and streams takes about 4 ns more.
  At 1024 bits streams is level with the table or a little ahead, and direct is the slowest. Packed,
  streams is the fastest and direct the slowest.
- **Python sees none of it.** Making an object takes about 180 ns, and the classes' spreads overlap,
  the one with no number included.
- **The table's 2.0 ns was the prototype's.** What ships takes 7.2 ns here and 9.4 in a wheel.
- Nothing is shared between threads: eight make five to six times what one makes, and sixteen, two to a
  core, seven to ten times.

## Filling a buffer

ns a 64-bit number, a buffer of 1024 at a time:

| loop | conda | wheel |
|---|---|---|
| one stream | 0.69 (0.69 to 0.70) | 0.71 (0.70 to 0.72) |
| four, one at a time | 1.50 (1.48 to 1.50) | 1.52 (1.50 to 1.53) |
| four at once | 0.27 (0.26 to 0.27) | 0.27 (0.26 to 0.27) |
| sixteen, four at once | 0.27 (0.27 to 0.28) | 0.27 (0.27 to 0.27) |

- Four streams stepped at once (AVX2) are 2.6 times as fast as one stream. Sixteen are no faster.
- The same four stepped one at a time are less than half as fast as one stream. That is the table's fill on
  a CPU without AVX2, where direct is likely the better way.

## The GIL

Ids a second when every request lets go of the GIL, over ids a second when every request keeps it, on 1, 2,
4 and 8 Python threads that pack at once:

| request | Python 3.12 | Python 3.15 |
|---|---|---|
| 4 KiB | 0.92 / 0.38 / 0.05 / 0.03 | 0.95 / 0.34 / 0.05 / 0.03 |
| 16 KiB | 0.96 / 1.56 / 0.11 / 0.09 | 0.96 / 1.44 / 0.11 / 0.09 |
| 64 KiB | 0.99 / 1.91 / 0.93 / 0.30 | 0.99 / 1.92 / 0.80 / 0.30 |
| 128 KiB | 0.96 / 1.98 / 3.20 / 0.59 | 0.99 / 1.97 / 3.25 / 0.58 |
| 256 KiB | 1.01 / 1.93 / 3.78 / 1.30 | 0.99 / 2.00 / 3.76 / 1.30 |
| 512 KiB | 1.00 / 1.98 / 3.91 / 3.06 | 1.00 / 2.00 / 3.75 / 2.91 |
| 1 MiB | 1.01 / 1.97 / 3.97 / 6.13 | 0.98 / 2.00 / 3.89 / 5.72 |
| 15 MiB | 1.00 / 1.79 / 2.01 / 2.01 | 1.01 / 1.81 / 2.15 / 2.13 |

Million ids a second on 1, 2, 4 and 8 threads, Python 3.12. `pygim` is `mass_make(Uuid, n, into=bytes)` as it
ships, its Python call included:

| request | GIL kept | GIL let go | pygim |
|---|---|---|---|
| 4 KiB | 495 / 483 / 480 / 452 | 454 / 183 / 22 / 13 | 171 / 168 / 165 / 165 |
| 16 KiB | 629 / 616 / 605 / 599 | 600 / 960 / 68 / 52 | 410 / 398 / 392 / 393 |
| 64 KiB | 682 / 654 / 650 / 639 | 674 / 1251 / 602 / 190 | 626 / 608 / 594 / 586 |
| 128 KiB | 684 / 659 / 643 / 645 | 657 / 1307 / 2058 / 382 | 680 / 664 / 649 / 643 |
| 256 KiB | 682 / 671 / 664 / 639 | 687 / 1293 / 2511 / 830 | 713 / 690 / 685 / 665 |
| 512 KiB | 688 / 673 / 664 / 649 | 686 / 1331 / 2592 / 1982 | 719 / 1388 / 2532 / 1351 |
| 1 MiB | 679 / 666 / 656 / 647 | 686 / 1311 / 2603 / 3969 | 743 / 1400 / 2679 / 2398 |
| 15 MiB | 655 / 604 / 603 / 560 | 656 / 1084 / 1215 / 1124 | 713 / 1186 / 1179 / 1136 |

- **A short request must keep the GIL.** Eight threads that let go of it for 4 KiB pack 3% of what they
  pack when they keep it: each waits its turn to take it back.
- 256 KiB is the first size at which letting go costs nothing that shows, on either Python. pygim lets go
  from 512 KiB, where eight threads gain three times.
- At 15 MiB the gain stops at two times. Why was not looked into.

Ten million ids (153 MiB) packed beside 0, 1 and 3 threads that run Python code, in ms, by how often the
fill takes the GIL back to handle signals:

| a stop every | Python 3.12 | Python 3.15 |
|---|---|---|
| 4 MiB | 82 / 286 / 3790 | 86 / 288 / 1739 |
| 16 MiB | 82 / 136 / 1439 | 85 / 138 / 553 |
| 64 MiB | 82 / 99 / 362 | 85 / 102 / 194 |
| never | 82 / 91 / 235 | 85 / 93 / 112 |

- Alone, a stop costs nothing that shows. Beside busy threads each stop is a wait for the GIL: a stop every
  4 MiB makes 0.24 s into 3.8.
- pygim stops every 64 MiB, about 35 ms of work: the longest Ctrl-C waits when nothing else runs.

## Splitting one request

GB/s of one packed request in new memory, by the threads it is split over. pygim does not split one; the
caller's thread writes it all.

| request | 1 | 2 | 4 | 8 | 16 |
|---|---|---|---|---|---|
| 1,000,000 ids | 2.1 | 4.1 | 7.3 | 12.1 | 14.5 |
| 10,000,000 ids | 2.2 | 4.2 | 8.1 | 12.8 | 15.7 |

The seeded fill (`rng::seeded_blocks`), ns a 64-bit number, by the threads it is given. No part of pygim
gives it more than one yet.

| request | 1 | 2 | 4 | 8 | 16 |
|---|---|---|---|---|---|
| 1 MiB | 0.33 | 0.32 | 0.34 | 0.33 | 0.34 |
| 8 MiB | 0.44 | 0.35 | 0.42 | 0.37 | 0.38 |
| 64 MiB | 0.79 | 0.58 | 0.49 | 0.56 | 0.69 |
| 256 MiB | 0.72 | 0.54 | 0.52 | 0.60 | 0.79 |

It starts its threads anew at every call. Starting and joining that many that do nothing:

| threads | 1 | 3 | 7 | 15 |
|---|---|---|---|---|
| us | 65 | 119 | 259 | 593 |

- One packed request would go 3.5 times as fast on four threads and almost 6 times on eight.
- The seeded fill gains less. From 64 MiB on, four threads are the best, 1.4 to 1.6 times as fast as one,
  and more are slower again. Below 4 MiB it has one whole block at most, so it runs on one thread whatever
  it is given.
- Starting its threads is about a quarter of an 8 MiB fill and 3% of a 64 MiB one on four threads. A pool
  kept alive would help the small fills, not the large.

## Not measured

A CPU without AVX2, ARM, Windows, macOS, Clang and MSVC; a thread's first id, which reads its seed from the
system; what the table's 8 KiB a thread push out of the cache of a program that uses it for other things;
Python objects made on several threads with the GIL off.
