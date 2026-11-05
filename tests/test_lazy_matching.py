"""Compare lazy/eager full results, operand orders and predecessor-key reuse."""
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


def execute(data, query, output, mode, order='size', compression='on'):
    result = subprocess.run([str(BINARY), '--output-mode', 'matches', '--threads', '1', str(data), '--query', str(query), '--output', str(output),
                             '--candidate-mode', mode, '--intersection-order', order,
                             '--successor-equivalence', compression],
                            text=True, capture_output=True, timeout=15)
    assert result.returncode == 0, (result.stdout, result.stderr)
    document = json.loads(output.read_text())
    rows = set(map(tuple, document['matches']))
    assert document['candidate_mode'] == mode
    assert document['edge_index_in_memory'] == (mode == 'eager')
    assert len(rows) == len(document['matches']) == document['summary']['match_count']
    assert document['summary']['complete'] is True
    assert document['count_limit'] is None and document['time_limit_seconds'] is None
    return rows, document['summary']


def main():
    rng = random.Random(112)
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        data, query = root / 'data.graph', root / 'query.graph'
        cases = [
            ([0]*7, {(0,v) for v in range(1,7)}, [0]*4, {(0,1),(0,2),(0,3)}),
            ([0]*5, {(u,v) for u in range(5) for v in range(5)}, [0]*4, {(0,2),(1,2),(0,3),(1,3)}),
            ([0]*5, {(0,1),(1,2),(3,4),(1,1)}, [0]*4, {(0,1),(2,3),(1,1)}),
            ([0,1,0], {(0,1),(1,2)}, [2], set()),
            ([], set(), [], set()),
        ]
        for _ in range(50):
            n, m = rng.randint(3,7), rng.randint(1,5)
            data_labels = [rng.randrange(2) for _ in range(n)]
            query_labels = [rng.randrange(2) for _ in range(m)]
            data_arcs = {(u,v) for u in range(n) for v in range(n) if rng.random() < .5}
            query_arcs = {(u,v) for u in range(m) for v in range(m) if rng.random() < .3}
            cases.append((data_labels,data_arcs,query_labels,query_arcs))
        for index, (labels, arcs, query_labels, query_arcs) in enumerate(cases):
            write_graph(data, labels, arcs)
            write_graph(query, query_labels, query_arcs)
            brute = {mapping for mapping in itertools.permutations(range(len(labels)), len(query_labels))
                     if all(query_labels[u] == labels[v] for u,v in enumerate(mapping))
                     and all((mapping[u],mapping[v]) in arcs for u,v in query_arcs)}
            for mode, order, compression in [('eager','size','on'), ('lazy','size','on'),
                                               ('lazy','query','on'), ('lazy','size','off')]:
                rows, summary = execute(data, query, root/f'{index}-{mode}-{order}-{compression}.json', mode, order, compression)
                assert rows == brute, (index, mode, order, rows ^ brute)
                if index == 0 and mode == 'lazy' and compression == 'off':
                    assert summary['candidate_cache_hits'] > 0
                    assert summary['peak_candidate_buffer_bytes'] == 0 # borrowed CSR views
    print('Passed lazy/eager/brute-force equivalence, intersections, reuse and full export checks.')


if __name__ == '__main__':
    main()
