"""Exact full-set comparison across workers, donated prefixes and output batch sizes."""
import gzip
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


def run(data, query, output, threads, buffer=7, compression='on', extra=()):
    command = [str(BINARY), '--output-mode', 'matches', str(data), '--query', str(query), '--output', str(output),
               '--threads', str(threads), '--split-threshold', '2', '--result-buffer-rows', str(buffer),
               '--successor-equivalence', compression, *map(str, extra)]
    result = subprocess.run(command, text=True, capture_output=True, timeout=20)
    assert result.returncode == 0, (command, result.stdout, result.stderr)
    document = json.loads(output.read_text())
    rows = set(map(tuple, document['matches']))
    summary = document['summary']
    assert len(rows) == len(document['matches']) == summary['match_count']
    assert summary['equivalence_expanded_matches'] <= len(rows)
    assert not Path(str(output) + '.part').exists()
    if summary['complete']:
        assert summary['tasks_created'] == summary['tasks_completed'] == summary['tasks_processed']
    assert summary['peak_queued_tasks'] <= max(8, summary['worker_threads'] * 8)
    return rows, document


def main():
    rng = random.Random(404)
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        data, query = root/'data.graph', root/'query.graph'
        # Exactly one root is eligible. Donation must spread its DFS among workers.
        write_graph(data, [1] + [0] * 24, {(0, v) for v in range(1, 25)})
        write_graph(query, [1,0,0,0], {(0,1),(0,2),(0,3)})
        reference, _ = run(data, query, root/'reference.json', 1)
        assert len(reference) == 24 * 23 * 22
        for workers, buffer in [(2,1),(4,7),(8,64),(4,4096)]:
            rows, document = run(data, query, root/f'hub-{workers}-{buffer}.json', workers, buffer)
            assert rows == reference
            assert document['summary']['tasks_split'] > 0
            assert document['summary']['active_workers'] > 1
        for cap in [0,1,13,1000]:
            rows, document = run(data, query, root/f'cap-{cap}.json', 4, 4096, extra=['--num',cap])
            assert len(rows) == cap and rows <= reference
            assert document['summary']['status'] == 'count_limit_reached'
        # Cross-root compression can reconstruct a row whose root is in another task.
        cases = [
            ([0]*6, {(u,v) for u in range(6) for v in range(6) if u!=v}, [0]*4,
             {(0,1),(1,0),(1,2),(2,1),(2,3),(3,2),(3,0),(0,3)}),
            ([0]*6, {(u,v) for u in range(6) for v in range(6) if u!=v}, [0]*4, {(0,2),(1,2),(2,3)}),
            ([0]*5, set(), [0]*3, set()),
            ([0]*5, {(0,1),(1,0),(1,1),(3,4)}, [0]*3, {(0,1),(1,0),(2,2)}),
            ([], set(), [], set()),
        ]
        for _ in range(30):
            n, m = rng.randint(3,7), rng.randint(1,5)
            labels = [rng.randrange(2) for _ in range(n)]
            query_labels = [rng.randrange(2) for _ in range(m)]
            arcs = {(u,v) for u in range(n) for v in range(n) if rng.random() < .5}
            query_arcs = {(u,v) for u in range(m) for v in range(m) if rng.random() < .3}
            cases.append((labels,arcs,query_labels,query_arcs))
        for index, (labels, arcs, query_labels, query_arcs) in enumerate(cases):
            write_graph(data, labels, arcs)
            write_graph(query, query_labels, query_arcs)
            expected = {mapping for mapping in itertools.permutations(range(len(labels)),len(query_labels))
                        if all(query_labels[u] == labels[v] for u,v in enumerate(mapping))
                        and all((mapping[u],mapping[v]) in arcs for u,v in query_arcs)}
            for workers, compression in [(1,'on'),(2,'on'),(4,'off')]:
                rows, document = run(data,query,root/f'random-{index}-{workers}.json',workers,3,compression)
                if index == 0 and compression == 'on':
                    assert document['summary']['equivalence_groups'] > 0
                    assert document['summary']['equivalence_expanded_matches'] > 0
                assert rows == expected, (index, workers, rows ^ expected)
        snap = root/'ids.txt.gz'
        ids = [10,9000000000000,7,55]
        arcs = {(ids[0],ids[1]),(ids[1],ids[2]),(ids[2],ids[0]),(ids[0],ids[3])}
        snap.write_bytes(gzip.compress(''.join(f'{u} {v}\n' for u,v in sorted(arcs)).encode()))
        write_graph(query, [0]*3, {(0,1),(1,2),(2,0)})
        rows, _ = run(snap,query,root/'ids.json',4,1)
        assert rows == {(ids[0],ids[1],ids[2]),(ids[1],ids[2],ids[0]),(ids[2],ids[0],ids[1])}
        rows, document = run(snap,query,root/'zero-time.json',4,1,extra=['--time-limit','0'])
        assert not rows and document['summary']['status'] == 'time_limit_reached'
        invalid = subprocess.run([str(BINARY), '--output-mode', 'matches',str(snap),'--candidate-mode','eager','--threads','4'],
                                 text=True,capture_output=True)
        assert invalid.returncode != 0
        for flag,value in [('--threads','0'),('--threads','no'),('--result-buffer-rows','0'),('--split-threshold','1')]:
            result = subprocess.run([str(BINARY), '--output-mode', 'matches',str(snap),flag,value],text=True,capture_output=True)
            assert result.returncode != 0
    print('Passed 1/2/4/8 workers, single-hub donation, cross-root equivalence, batches, caps, IDs and brute force.')


if __name__ == '__main__':
    main()
