"""datagen.generate is a pure function of its seed: the same seed gives the same table, another
seed another, and a uuid column holds version 4 ids. Pinned before datagen moved onto the
kernel's random-number engine (kernel/rng/), so the move keeps these and changes only the numbers."""

import uuid

import pyarrow as pa

from pygim import datagen

SCHEMA = {"n": "int64", "f": "float64", "flag": "bool", "name": "string", "when": "timestamp",
          "key": "uuid", "pk": "serial"}


def table(seed, rows=2000, null_fraction=0.1):
    return pa.RecordBatchReader.from_stream(datagen.generate(SCHEMA, rows=rows, seed=seed,
                                                             null_fraction=null_fraction)).read_all()


def test_the_same_seed_gives_the_same_table():
    assert table(7).equals(table(7))


def test_another_seed_gives_another_table():
    first, second = table(7), table(8)
    for column in ("n", "f", "name", "key"):
        assert first.column(column) != second.column(column), column


def test_a_uuid_column_holds_version_4_ids_in_sql_servers_byte_order():
    """A uniqueidentifier's bytes as SQL Server keeps them (SQLGUID): the first three fields
    little-endian, so Python reads them with bytes_le."""
    keys = [k for k in table(7, null_fraction=0.0).column("key").to_pylist()]
    assert len(set(keys)) == len(keys)
    assert {uuid.UUID(bytes_le=bytes(k)).version for k in keys} == {4}


def test_about_the_asked_fraction_is_null():
    nulls = table(7, rows=20000, null_fraction=0.25).column("n").null_count
    assert 0.2 * 20000 < nulls < 0.3 * 20000
