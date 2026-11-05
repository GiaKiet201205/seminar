"""Compare the executable with exhaustive directed, label-preserving injections."""
import itertools
import json
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

BINARY = Path(sys.argv[1] if len(sys.argv) > 1 else 'build/src/main.o').resolve()
MODE = sys.argv[2] if len(sys.argv) > 2 else 'lazy'


def write_graph(path, labels, arcs):
    # Deliberately use legacy degrees: the loader must derive adjacency itself.
    lines = [f't {len(labels)} {len(arcs)}']
    lines += [f'v {u} {label} 0' for u, label in enumerate(labels)]
    lines += [f'e {u} {v}' for u, v in sorted(arcs)]
    path.write_text('\n'.join(lines) + '\n')


def expected_count(data_labels, data_arcs, query_labels, query_arcs):
    return sum(
        all(query_labels[u] == data_labels[v] for u, v in enumerate(mapping))
        and all((mapping[u], mapping[v]) in data_arcs for u, v in query_arcs)
        for mapping in itertools.permutations(range(len(data_labels)), len(query_labels))
    )


def check(directory, data_labels, data_arcs, query_labels, query_arcs, limit=None):
    data, query = directory / 'data.graph', directory / 'query.graph'
    write_graph(data, data_labels, data_arcs)
    write_graph(query, query_labels, query_arcs)
    output = directory / 'result.json'
    command = [str(BINARY), '--output-mode', 'matches', '--threads', '1', '--data', str(data), '--query', str(query), '--output', str(output), '--candidate-mode', MODE]
    if limit is not None:
        command += ['--num', str(limit)]
    result = subprocess.run(command, text=True, capture_output=True, timeout=10)
    expected = expected_count(data_labels, data_arcs, query_labels, query_arcs)
    if limit is not None:
        expected = min(expected, limit)
    match = re.search(r'Results #:(\d+)', result.stdout)
    assert result.returncode == 0 and match and int(match[1]) == expected, (
        data_labels, data_arcs, query_labels, query_arcs, expected,
        result.returncode, result.stdout, result.stderr,
    )
    document = json.loads(output.read_text())
    mappings = document['matches']
    assert document['query_vertex_ids'] == list(range(len(query_labels)))
    assert document['summary']['match_count'] == len(mappings) == expected
    assert len({tuple(mapping) for mapping in mappings}) == len(mappings)
    for mapping in mappings:
        assert len(set(mapping)) == len(query_labels)
        assert all(query_labels[u] == data_labels[v] for u, v in enumerate(mapping))
        assert all((mapping[u], mapping[v]) in data_arcs for u, v in query_arcs)
    output.unlink()


def main():
    rng = random.Random(42)
    count = 0
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        # Reverse arcs, reciprocal requirements, shared labels, sinks and sources.
        cases = [
            ([0, 1], {(0, 1)}, [0, 1], {(0, 1)}),
            ([0, 1], {(0, 1)}, [0, 1], {(1, 0)}),
            ([0, 1], {(0, 1)}, [0, 1], {(0, 1), (1, 0)}),
            ([0, 0], {(0, 1), (1, 0)}, [0, 0], {(0, 1), (1, 0)}),
            ([0, 0, 0], {(0, 1), (2, 1)}, [0, 0, 0], {(0, 1), (2, 1)}),
            ([0, 0, 0], {(1, 0), (1, 2)}, [0, 0, 0], {(0, 1), (2, 1)}),
            ([0, 0, 0], {(0, 1), (1, 2), (2, 0)}, [0, 0, 0], {(0, 1), (1, 2), (2, 0)}),
        ]
        cases += [
            ([0, 0, 1], {(0, 0), (0, 1)}, [0], set()),
            ([0, 0, 1], {(0, 0), (0, 1)}, [0], {(0, 0)}),
            ([0, 0, 1], {(0, 1)}, [2], set()),
            ([0, 0, 0, 0], {(0, 1), (2, 3)}, [0, 0, 0, 0], {(0, 1), (2, 3)}),
            ([0, 0, 1], set(), [0, 0], set()),
            ([0, 0], {(0, 0), (0, 1)}, [0, 0], {(0, 0), (0, 1)}),
            ([0, 0], {(0, 1)}, [0, 0], {(0, 0), (0, 1)}),
            ([], set(), [], set()),
        ]
        for case in cases:
            check(directory, *case)
            count += 1
        for _ in range(200):
            n, m = rng.randint(3, 7), rng.randint(2, 5)
            data_labels = [rng.randrange(2) for _ in range(n)]
            query_labels = [rng.randrange(2) for _ in range(m)]
            data_arcs = {(u, v) for u in range(n) for v in range(n) if u != v and rng.random() < .35}
            query_arcs = {(u, v) for u in range(m) for v in range(m) if u != v and rng.random() < .3}
            # Connect query weakly, with arbitrary edge orientations.
            for v in range(1, m):
                u = rng.randrange(v)
                query_arcs.add((u, v) if rng.random() < .5 else (v, u))
            check(directory, data_labels, data_arcs, query_labels, query_arcs)
            count += 1
        # Guaranteed positive cases exercise deeper search and pruning paths.
        for _ in range(250):
            n = rng.randint(3, 8)
            m = rng.randint(2, min(n, 6))
            data_labels = [rng.randrange(2) for _ in range(n)]
            data_arcs = {(u, v) for u in range(n) for v in range(n) if rng.random() < .5}
            chosen = rng.sample(range(n), m)
            query_labels = [data_labels[v] for v in chosen]
            query_arcs = {(u, v) for u in range(m) for v in range(m)
                          if (chosen[u], chosen[v]) in data_arcs and rng.random() < .8}
            check(directory, data_labels, data_arcs, query_labels, query_arcs)
            count += 1
        for limit in (0, 1, 3):
            check(directory, [0] * 4, {(u, v) for u in range(4) for v in range(4) if u != v},
                  [0] * 3, {(0, 1), (1, 2)}, limit=limit)
            count += 1
    print(f'Passed {count} directed matching cases.')


if __name__ == '__main__':
    main()
