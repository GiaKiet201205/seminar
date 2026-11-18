"""Compare complete mappings to brute force, including donated DFS prefixes."""
import itertools
import json
from pathlib import Path
import random
import subprocess
import sys
import tempfile

from test_lazy_matching import write_graph

BINARY = Path(sys.argv[1]).resolve()


def main():
    rng = random.Random(8126)
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        data, query = root / 'data.graph', root / 'query.graph'
        cases = [
            ([0]*7, {(0, v) for v in range(1, 7)}, [0]*4, {(0, 1), (0, 2), (0, 3)}),
            ([0]*5, {(u, v) for u in range(5) for v in range(5)}, [0]*4,
             {(0, 2), (1, 2), (0, 3), (1, 3)}),
            ([0, 0, 1, 1], {(0, 1), (1, 0), (2, 2)}, [0, 0, 1], {(0, 1), (1, 0), (2, 2)}),
            ([0]*4, {(0, 1), (1, 2), (2, 0), (3, 3)}, [0]*3, {(0, 1), (1, 2), (2, 0)}),
            ([0, 1], {(0, 1)}, [2], set()),
            ([], set(), [], set()),
        ]
        for _ in range(60):
            n, m = rng.randint(2, 7), rng.randint(1, 5)
            labels = [rng.randrange(2) for _ in range(n)]
            qlabels = [rng.randrange(2) for _ in range(m)]
            arcs = {(u, v) for u in range(n) for v in range(n) if rng.random() < .45}
            qarcs = {(u, v) for u in range(m) for v in range(m) if rng.random() < .3}
            cases.append((labels, arcs, qlabels, qarcs))
        # The last query role has no self-loop support: lookahead should avoid
        # exploring every combination of the two branches.
        cases.append(([0]+[1]*20+[2]*21, {(0, v) for v in range(1, 42)},
                      [0, 1, 2], {(0, 1), (0, 2), (2, 2)}))
        for index, (labels, arcs, qlabels, qarcs) in enumerate(cases):
            write_graph(data, labels, arcs)
            write_graph(query, qlabels, qarcs)
            cache = root / f'data-{index}.tcsr'
            converted = subprocess.run([str(BINARY.parent.parent / 'graph/graph_convert'), str(data), str(cache)],
                                       capture_output=True, text=True, timeout=15)
            assert converted.returncode == 0, converted.stderr
            expected = {row for row in itertools.permutations(range(len(labels)), len(qlabels))
                        if all(labels[v] == qlabels[u] for u, v in enumerate(row))
                        and all((row[u], row[v]) in arcs for u, v in qarcs)}
            summaries = {}
            configurations = [
                ('off', 1, 'off', 'size', []), ('on', 1, 'off', 'size', []),
                ('on', 1, 'on', 'size', []), ('on', 4, 'on', 'size', []),
                ('on', 4, 'off', 'query', []),
                ('on', 1, 'off', 'size', ['--failure-cache','2']),
                ('off', 1, 'off', 'size', ['--hall-check','on']),
                ('off', 1, 'off', 'size', ['--arc-check','on']),
                ('on', 4, 'on', 'size', ['--hall-check','on','--arc-check','on','--failure-cache','8','--scheduler','steal']),
                ('on', 4, 'off', 'query', ['--hall-check','on','--arc-check','on','--filter-budget','1','--scheduler','steal']),
                ('on', 4, 'on', 'size', ['--hall-check','on','--arc-check','on','--failure-cache','2',
                                         '--scheduler','steal','--graph-storage','mmap']),
                ('on', 4, 'on', 'query', ['--hall-check','on','--arc-check','on','--failure-cache','2',
                                          '--scheduler','steal','--workspace-mb','0']),
                ('off', 4, 'off', 'query', ['--workspace-mb','0','--incoming-mode','memory']),
            ]
            for variant, (mode, threads, compression, order, extra) in enumerate(configurations):
                output = root / f'{index}-{variant}.json'
                source = cache if '--graph-storage' in extra else data
                args = [str(BINARY), str(source), '--query', str(query), '--output', str(output),
                        '--output-mode', 'matches', '--all', '--forward-check', mode,
                        '--threads', str(threads), '--split-threshold', '2',
                        '--result-buffer-rows', '7', '--successor-equivalence', compression,
                        '--intersection-order', order, *extra]
                result = subprocess.run(args, capture_output=True, text=True, timeout=15)
                assert result.returncode == 0, (result.stdout, result.stderr)
                document = json.loads(output.read_text())
                rows = list(map(tuple, document['matches']))
                summary = document['summary']
                assert set(rows) == expected, (index, mode, threads, set(rows) ^ expected)
                assert len(rows) == len(expected) == summary['match_count']
                assert summary['complete'] and document['forward_check_enabled'] == (mode == 'on')
                if mode == 'off' and not extra:
                    assert summary['forward_checks'] == summary['forward_intersections'] == 0
                if threads == 1 and compression == 'off' and not extra:
                    summaries[mode] = summary
            if index == len(cases) - 1:
                assert summaries['on']['forward_pruned_prefixes'] > 0
                assert summaries['on']['states'] < summaries['off']['states']
                print('Unsupported branch states:', summaries['off']['states'], '->', summaries['on']['states'])
        # Limits still apply with lookahead enabled, including exact row caps.
        write_graph(data, [0]*7, {(u, v) for u in range(7) for v in range(7)})
        write_graph(query, [0]*4, {(0, 1), (1, 2), (2, 3)})
        for option, value in [('--num', '5'), ('--num', '0'), ('--time-limit', '0')]:
            output = root / f'limit-{option}-{value}.json'
            result = subprocess.run([str(BINARY), str(data), '--query', str(query),
                                     '--output', str(output), '--output-mode', 'matches',
                                     '--forward-check', 'on', '--threads', '4', option, value],
                                    capture_output=True, text=True, timeout=15)
            assert result.returncode == 0, result.stderr
            summary = json.loads(output.read_text())['summary']
            assert not summary['complete']
            assert summary['match_count'] == (5 if value == '5' else 0)
        for extra in [('--forward-check', 'invalid'),
                      ('--candidate-mode', 'eager', '--forward-check', 'on')]:
            result = subprocess.run([str(BINARY), str(data), *extra], capture_output=True, text=True)
            assert result.returncode != 0
        benchmark = Path(__file__).resolve().parents[1] / 'scripts/benchmark_lazy.py'
        for limited in (False, True):
            report = root / f'benchmark-{limited}.json'
            command = [sys.executable, str(benchmark), str(data), '--query', str(query),
                       '--binary', str(BINARY), '--threads', '1', '2', '--repeat', '1',
                       '--output', str(report)]
            if limited:
                command += ['--num', '5']
            else:
                command += ['--include-eager']
            result = subprocess.run(command, capture_output=True, text=True, timeout=20)
            assert result.returncode == 0, (result.stdout, result.stderr)
            document = json.loads(report.read_text())
            assert document['complete'] == (not limited)
            assert document['match_counts_agree']
            assert len(document['runs']) == len(document['summaries']) == (4 if limited else 5)
            for summary in document['summaries']:
                speedup = summary['speedup_vs_lazy_off_same_threads']
                assert (speedup is None) if limited else (speedup > 0)
            assert any(run['forward_checks'] for run in document['runs'])
    print('Passed forward checking: brute force, equivalence, directed arcs, loops, disconnected queries and limits.')


if __name__ == '__main__':
    main()
