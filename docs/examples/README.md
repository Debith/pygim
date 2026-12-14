# pygim examples

Runnable, self-verifying examples for the public `pygim` API. Every file is a
standalone script: it sets up everything it needs, backs every behaviour
claim with an `assert`, and prints a single `... OK` line at the end -- so
the examples double as living documentation that can be executed to verify
the library.

## Running

Run any example directly:

```bash
python docs/examples/ioc/example_01_basic_container.py
```

Or run them all:

```bash
for f in docs/examples/*/example_*.py; do python "$f" || break; done
```

## Index

| Area | Example | What it teaches |
| ------ | --------- | ----------------- |
| ioc | [example_01_basic_container.py](ioc/example_01_basic_container.py) | Registering providers, transient vs. singleton lifecycles, named variants, decorator registration, provider decorators, interface validation, introspection |
| ioc | [example_02_autowire.py](ioc/example_02_autowire.py) | Opt-in constructor autowiring from type hints across a multi-layer object graph, default-value fallback, guard rails |
| ioc | [example_03_testing_with_overrides.py](ioc/example_03_testing_with_overrides.py) | Swapping real implementations for fakes in tests, strict two-way override semantics, singleton cache invalidation |
| registry | [example_01_basic_registry.py](registry/example_01_basic_registry.py) | String- and object-keyed registration, strict override semantics, introspection, `find_id`, the identity policy |
| registry | [example_02_registry_with_hooks.py](registry/example_02_registry_with_hooks.py) | `on_register` / `on_pre` / `on_post` hooks, decorator registration, manual post triggering, capacity pre-reservation |
| factory | [example_01_basic_factory.py](factory/example_01_basic_factory.py) | Name-to-creator mapping, decorator registration, creation with arguments, override semantics, `use_module` plugin loading |
| factory | [example_02_interface_enforcement.py](factory/example_02_interface_enforcement.py) | Factories that validate every product against an interface at creation time |
| each | [example_01_broadcasting.py](each/example_01_broadcasting.py) | Broadcasting attribute reads and method calls over any iterable, argument forwarding, the dunder guard rail |
| each | [example_02_mass_produce.py](each/example_02_mass_produce.py) | `from pygim import mass_produce`: n objects of any class from one call with its arguments, random ids as a list or as bytes, the `__mass_produce__` hook, what it refuses |
| pathlike | [example_01_read_a_config.py](pathlike/example_01_read_a_config.py) | One call from a path to native Python objects |
| pathlike | [example_02_typed_files.py](pathlike/example_02_typed_files.py) | `.engine` naming the decoding library (rapidyaml/simdjson/toml++); `yamlpath`/`jsonpath`/`tomlpath` types mirroring it through pins and derived paths |
| pathlike | [example_03_pathlib_parity.py](pathlike/example_03_pathlib_parity.py) | os.PathLike integration, name components, `/` composition |
| pathlike | [example_04_yaml_12_scalars.py](pathlike/example_04_yaml_12_scalars.py) | YAML 1.2 scalar typing: hex/octal/big ints, 1.1-isms staying strings, dot-form floats, quoting |
| pathlike | [example_05_json_and_toml.py](pathlike/example_05_json_and_toml.py) | Strict JSON with filename in errors; TOML with real datetime objects |
| pathlike | [example_06_engine_pinning.py](pathlike/example_06_engine_pinning.py) | Pinning an engine at construction, refusal to guess, pin inheritance, per-call override, one engine reading and writing a path, `pathlike.ENGINES` and every name `engine=` takes |
| pathlike | [example_07_writing.py](pathlike/example_07_writing.py) | write() round-trips for all three formats, trap-string quoting, non-finite float policies, TOML mapping roots |
| pathlike | [example_08_traversal.py](pathlike/example_08_traversal.py) | glob/rglob/iterdir, sorted+deduplicated results, pin inheritance, the PathSet bridge |
| pathlike | [example_09_parallel_and_key_cache.py](pathlike/example_09_parallel_and_key_cache.py) | GIL-released parallel reads, key_cache interning semantics and proof |
| pathlike | [example_12_path_stores.py](pathlike/example_12_path_stores.py) | `PathStore` and `store=`: the default table and a private one, derived paths inheriting their table, equality across stores without identity, a PathSet over a store, a lifetime chosen by argument |
| utils | [example_01_process_memory.py](utils/example_01_process_memory.py) | `rss_bytes` / `peak_rss_bytes` and the MiB forms: a before/after delta around an allocation, and why only the delta means anything |
| primitives | [example_01_durations_and_timestamps.py](primitives/example_01_durations_and_timestamps.py) | `from pygim import Duration, Timestamp, ManualTime`: `Duration` spelt in units and held as nanoseconds, exact rounding and the refusals past 64 bits; `Timestamp` and the duration between two moments; `ManualTime` for testing code that keeps time |
| primitives | [example_02_quick_timer.py](primitives/example_02_quick_timer.py) | `from pygim import QuickTimer, Report`: `QuickTimer` with its clock and report given: laps measured exactly on a `ManualTime`, laps as with blocks on `QuickTimer.silent()`, `Report.hooks()` callbacks, the default stderr text |
| primitives | [example_03_uuid.py](primitives/example_03_uuid.py) | `from pygim import Uuid`: new version 4 ids, reading any standard UUID, `uuid.UUID`'s forms, comparing and pickling by value |
| primitives | [example_04_id.py](primitives/example_04_id.py) | `from pygim import Id`: ids with every bit random, 128 to 1024 bits wide, read from hex, bytes or an int |
| errors | [example_01_catching_pygims_errors.py](errors/example_01_catching_pygims_errors.py) | `from pygim.errors import GimError, GimOptionError, MissingKeyError`: each a `GimError` and the Python exception its meaning needs; one `except GimError` for everything pygim raises, `except ValueError` still catching the same error; a `GimOptionError`'s `value` and `options` as data to act on; an error pickled across a process boundary arriving as itself |
| pathlike | [example_11_path_collections.py](pathlike/example_11_path_collections.py) | `PathSet` as one table: set semantics, `+`/`-` with paths or sets, `clone`, Filters (`ext`/`name`/`absolute`, `& | ~`) and lazy Queries, `read_all_files`, `match_pattern`, counting without building |
| persistence | [arrow_bcp_quickstart.md](arrow_bcp_quickstart.md) | Quickstart for the Arrow/BCP persistence layer (prose walkthrough, requires a database) |

## Conventions

- Files are ordered per area: `example_01_*` introduces the area, later
  numbers build on it.
- Every claim in a comment is backed by a nearby `assert`; if the library's
  behaviour changes, the example fails rather than silently going stale.
- When a call introduces an argument for the first time, an arrow callout
  above the call explains it in place:

  ```text
  #                   ┌─ interface: what call sites ask for; also the lookup key
  #                   │           ┌─ provider: how to build it
  #                   ▼           ▼
  container.register(Repository, MemoryRepository)
  ```

  Later calls reuse the argument without re-explaining it. When the argument
  sits on the last line of a multi-line call, the callout goes below it
  instead, pointing up (`▲ ... └─`), so it never interrupts the call.
- Examples clean up any files they create and require nothing beyond an
  installed `pygim` (the persistence quickstart is the documented exception).
- Each file starts with `# type: ignore`: the compiled extension modules
  ship no type stubs yet, and the examples favour runtime-verified behaviour
  over static typing.
