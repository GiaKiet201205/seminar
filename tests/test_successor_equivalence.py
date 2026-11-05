"""Compare directed successor compression with plain enumeration and brute force."""
import itertools
import json
from pathlib import Path
import random
import subprocess
import sys
import tempfile

BINARY = Path(sys.argv[1]).resolve()


def write_graph(path, labels, arcs):
    path.write_text(f't {len(labels)} {len(arcs)}\n' +
                    ''.join(f'v {u} {label} 0\n' for u, label in enumerate(labels)) +
                    ''.join(f'e {u} {v}\n' for u, v in sorted(arcs)))


def execute(data, query, output, mode, limit=None):
    command = [str(BINARY), '--output-mode', 'matches', '--threads', '1', str(data), '--query', str(query), '--output', str(output),
               '--successor-equivalence', mode]
    if limit is not None:
        command += ['--num', str(limit)]
    result = subprocess.run(command, text=True, capture_output=True, timeout=15)
    assert result.returncode == 0, (command, result.stdout, result.stderr)
    document = json.loads(output.read_text())
    rows = {tuple(row) for row in document['matches']}
    assert len(rows) == len(document['matches']) == document['summary']['match_count']
    return rows, document['summary']


def main():
    rng = random.Random(91)
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        data, query = root / 'data.graph', root / 'query.graph'
        # Three equivalent leaves precede another leaf in the search order.
        data_labels = [1] + [0] * 8
        data_arcs = {(0, v) for v in range(1, 9)}
        query_labels = [1] + [0] * 4
        query_arcs = {(0, v) for v in range(1, 5)}
        write_graph(data, data_labels, data_arcs)
        write_graph(query, query_labels, query_arcs)
        off, plain = execute(data, query, root / 'star-off.json', 'off')
        on, compressed = execute(data, query, root / 'star-on.json', 'on')
        assert on == off and len(on) == 8 * 7 * 6 * 5
        assert compressed['equivalence_groups'] > 0
        assert compressed['equivalence_pruned_prefixes'] > 0
        assert compressed['equivalence_expanded_matches'] > 0
        assert compressed['states'] < plain['states']
        print('Star search states:', plain['states'], '->', compressed['states'])
        for limit in [1, 2, 7, 50, 1000]:
            rows, summary = execute(data, query, root / f'limited-{limit}.json', 'on', limit)
            assert rows <= off and len(rows) == limit and summary['status'] == 'count_limit_reached'
        # Several classes of directed twins; validate the Cartesian expansion.
        data_layers = [[0, 1, 2], [3, 4, 5], [6, 7, 8], [9], [10]]
        query_layers = [[0, 1], [2, 3], [4, 5], [6], [7]]
        def layered(layers):
            labels = [0] * sum(map(len, layers))
            for label, layer in enumerate(layers):
                for vertex in layer:
                    labels[vertex] = label
            arcs = {(u, v) for left, right in zip(layers, layers[1:]) for u in left for v in right}
            return labels, arcs
        write_graph(data, *layered(data_layers))
        write_graph(query, *layered(query_layers))
        off, _ = execute(data, query, root / 'layers-off.json', 'off')
        on, summary = execute(data, query, root / 'layers-on.json', 'on')
        assert off == on and len(on) == 6 ** 3
        assert summary['equivalence_groups'] >= 1
        print('Layered equivalent groups:', summary['equivalence_groups'])
        # Asymmetric directed prefixes and self-loops: a sorted permutation may
        # be invalid even though another permutation represents the same suffix.
        for index in range(60):
            n, m = rng.randint(5, 8), rng.randint(4, 6)
            m = min(m, n)
            data_labels = [rng.randrange(2) for _ in range(n)]
            data_arcs = {(u, v) for u in range(n) for v in range(n) if rng.random() < .65}
            chosen = rng.sample(range(n), m)
            query_labels = [data_labels[v] for v in chosen]
            query_arcs = {(u, v) for u in range(m) for v in range(m)
                          if (chosen[u], chosen[v]) in data_arcs and rng.random() < .45}
            # Connect weakly; these trials can also legitimately have zero matches.
            for v in range(1, m):
                query_arcs.add((v - 1, v) if rng.random() < .5 else (v, v - 1))
            write_graph(data, data_labels, data_arcs)
            write_graph(query, query_labels, query_arcs)
            off, _ = execute(data, query, root / f'off-{index}.json', 'off')
            on, _ = execute(data, query, root / f'on-{index}.json', 'on')
            brute = {mapping for mapping in itertools.permutations(range(n), m)
                     if all(query_labels[u] == data_labels[v] for u, v in enumerate(mapping))
                     and all((mapping[u], mapping[v]) in data_arcs for u, v in query_arcs)}
            assert on == off == brute, (index, on ^ brute)
        # A directed 3-cycle has no interchangeable directed successor roles.
        write_graph(data, [0] * 3, {(0, 1), (1, 2), (2, 0)})
        write_graph(query, [0] * 3, {(0, 1), (1, 2), (2, 0)})
        rows, summary = execute(data, query, root / 'cycle.json', 'on')
        assert len(rows) == 3 and summary['equivalence_groups'] == 0
    print('Passed successor equivalence, full mapping reconstruction, directed constraints and limits.')


if __name__ == '__main__':
    main()
