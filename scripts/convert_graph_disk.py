#!/usr/bin/env python3
"""Convert SNAP edge lists to .tcsr using bounded SQLite caches and disk sorting."""
import argparse
import gzip
import os
from pathlib import Path
import resource
import sqlite3
import struct
import tempfile
import zlib


class Writer:
    def __init__(self, stream):
        self.stream, self.crc = stream, 0

    def block(self, payload):
        self.stream.write(payload)
        self.crc = zlib.crc32(payload, self.crc)

    def words(self, values, code):
        buffer = bytearray()
        pack = struct.Struct('<' + code).pack
        for value in values:
            buffer.extend(pack(value))
            if len(buffer) >= 65536:
                self.block(buffer); buffer.clear()
        if buffer:
            self.block(buffer)


def convert(source, target, heap_mb=512):
    source, target = Path(source), Path(target)
    if target.exists() or Path(str(target) + '.part').exists():
        raise ValueError('Output already exists')
    if heap_mb:
        soft, hard = resource.getrlimit(resource.RLIMIT_DATA)
        limits = [heap_mb * 1024**2]
        limits += [value for value in (soft, hard) if value != resource.RLIM_INFINITY]
        resource.setrlimit(resource.RLIMIT_DATA, (min(limits), hard))
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = Path(str(target) + '.part')
    signature = source.stat()
    owns_partial = False
    with tempfile.TemporaryDirectory(prefix='trifmatch-sort-', dir=target.parent) as work:
        database = sqlite3.connect(str(Path(work) / 'edges.sqlite'))
        try:
            database.executescript('''
                PRAGMA journal_mode=OFF;
                PRAGMA synchronous=OFF;
                PRAGMA temp_store=FILE;
                PRAGMA cache_size=-8192;
                PRAGMA mmap_size=0;
                CREATE TABLE vertices(original INTEGER PRIMARY KEY);
                CREATE TABLE raw(u INTEGER, v INTEGER, PRIMARY KEY(u,v)) WITHOUT ROWID;
            ''')
            batch = []
            opener = gzip.open if source.suffix == '.gz' else open
            with opener(source, 'rt') as stream:
                for line_number, line in enumerate(stream, 1):
                    line = line.strip()
                    if not line or line.startswith('#'):
                        continue
                    fields = line.split()
                    if len(fields) != 2:
                        raise ValueError(f'Line {line_number}: disk converter requires SNAP pairs u v')
                    u, v = map(int, fields)
                    if not 0 <= u < 2**63 or not 0 <= v < 2**63:
                        raise ValueError(f'Line {line_number}: IDs must be nonnegative signed 64-bit integers')
                    batch.append((u, v))
                    if len(batch) == 10000:
                        insert_batch(database, batch); batch.clear()
                insert_batch(database, batch)
            database.executescript('''
                CREATE TABLE ids AS SELECT original, row_number() OVER (ORDER BY original)-1 AS id FROM vertices;
                CREATE UNIQUE INDEX original_lookup ON ids(original);
                CREATE UNIQUE INDEX dense_lookup ON ids(id);
                CREATE TABLE edges(u INTEGER, v INTEGER, PRIMARY KEY(u,v)) WITHOUT ROWID;
                INSERT INTO edges SELECT a.id, b.id FROM raw r JOIN ids a ON a.original=r.u JOIN ids b ON b.original=r.v;
                DROP TABLE raw;
                DROP TABLE vertices;
                CREATE TABLE weak(u INTEGER, v INTEGER, PRIMARY KEY(u,v)) WITHOUT ROWID;
                INSERT INTO weak SELECT u,v FROM edges WHERE u!=v;
                INSERT OR IGNORE INTO weak SELECT v,u FROM edges WHERE u!=v;
            ''')
            n = database.execute('SELECT count(*) FROM ids').fetchone()[0]
            m = database.execute('SELECT count(*) FROM edges').fetchone()[0]
            weak = database.execute('SELECT count(*) FROM weak').fetchone()[0]
            if max(n, m, weak) >= 2**32-1:
                raise ValueError('Graph exceeds the uint32 CSR format limit')
            labels, groups = int(n > 0), int(weak > 0)
            with partial.open('xb') as stream:
                owns_partial = True
                writer = Writer(stream)
                writer.block(struct.pack('<8sII5Q', b'TRIFCSR1', 1, 3, n, m, weak, labels, groups))
                writer.words((0 for _ in range(n)), 'I')
                writer.words((row[0] for row in database.execute('SELECT original FROM ids ORDER BY id')), 'Q')
                writer.words(offsets(database, 'edges', n), 'I')
                writer.words((row[0] for row in database.execute('SELECT v FROM edges ORDER BY u,v')), 'I')
                writer.words(offsets(database, 'weak', n), 'I')
                writer.words((row[0] for row in database.execute('SELECT v FROM weak ORDER BY u,v')), 'I')
                writer.words([0, n] if labels else [0], 'I')
                writer.words(range(n), 'I')
                if groups:
                    writer.block(struct.pack('<QQ', 0, weak))
                    writer.words((value for row in database.execute('SELECT u,v FROM weak ORDER BY u,v') for value in row), 'I')
                stream.write(struct.pack('<I', writer.crc))
            current = source.stat()
            if (current.st_size, current.st_mtime_ns) != (signature.st_size, signature.st_mtime_ns):
                raise ValueError('Source changed during disk conversion')
            os.link(partial, target)
        finally:
            database.close()
            if owns_partial:
                partial.unlink(missing_ok=True)
    print(f'Disk CSR ready: {target}; vertices={n}, arcs={m}, weak={weak}')


def insert_batch(database, batch):
    if not batch:
        return
    database.executemany('INSERT OR IGNORE INTO raw VALUES (?,?)', batch)
    database.executemany('INSERT OR IGNORE INTO vertices VALUES (?)', ((v,) for row in batch for v in row))
    database.commit()


def offsets(database, table, n):
    # table is an internal constant, never user input.
    counts = iter(database.execute(f'SELECT u,count(*) FROM {table} GROUP BY u ORDER BY u'))
    current = next(counts, None)
    total = 0
    yield total
    for u in range(n):
        if current is not None and current[0] == u:
            total += current[1]
            current = next(counts, None)
        yield total


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--heap-limit-mb', type=int, default=512)
    args = parser.parse_args()
    if args.heap_limit_mb < 1:
        parser.error('heap limit must be positive')
    convert(args.source, args.output, args.heap_limit_mb)


if __name__ == '__main__':
    main()
