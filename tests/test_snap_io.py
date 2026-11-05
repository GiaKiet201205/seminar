"""Exercise file-only SNAP runs, original IDs, JSON export and failure handling."""
import gzip
import itertools
import json
import subprocess
import sys
import tempfile
from pathlib import Path

BINARY = Path(sys.argv[1]).resolve()


def run(cwd, *args, success=True):
    result = subprocess.run([str(BINARY), '--output-mode', 'matches', '--threads', '1', *map(str, args)], cwd=cwd,
                            text=True, capture_output=True, timeout=15)
    assert (result.returncode == 0) == success, (args, result.stdout, result.stderr)
    return result


def expected(arcs):
    vertices = set(itertools.chain.from_iterable(arcs))
    return {mapping for mapping in itertools.permutations(vertices, 3)
            if (mapping[0], mapping[1]) in arcs and (mapping[1], mapping[2]) in arcs}


def main():
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        ids = [10, 4000000000, 9000000000000, 7]
        arcs = {(ids[0], ids[1]), (ids[1], ids[2]), (ids[2], ids[0]), (ids[2], ids[3])}
        payload = '\n# Directed graph\n# FromNodeId ToNodeId\n' + ''.join(f'{u}\t{v}\n' for u, v in sorted(arcs))
        payload += f'{ids[0]} {ids[1]}\n'  # Duplicate records must not duplicate results.
        plain, compressed = root / 'social "network".txt', root / 'network.txt.gz'
        plain.write_text(payload)
        compressed.write_bytes(gzip.compress(payload.encode()))
        for data in (plain, compressed):
            report = root / 'nested results' / 'result.json'
            run(root, data, '--output', report)
            document = json.loads(report.read_text())
            assert document['data_file'] == str(data)
            assert document['data_vertices'] == len(ids) and document['data_arcs'] == len(arcs)
            assert document['input_format'] == 'snap'
            assert document['count_limit'] is None
            assert document['time_limit_seconds'] is None
            assert {tuple(row) for row in document['matches']} == expected(arcs)
            assert len(document['matches']) == len(expected(arcs))
            assert document['summary']['status'] == 'completed'
            assert document['summary']['complete'] is True
            assert not Path(str(report) + '.part').exists()
            # A second run must never overwrite a previous report.
            original = report.read_bytes()
            run(root, data, '--output', report, success=False)
            assert report.read_bytes() == original
            report.unlink()
        query = root / 'query.txt.gz'
        query.write_bytes(gzip.compress(b'100 200\n200 300\n'))
        report = root / 'custom.json'
        run(root, '--data', compressed, '--query', query, '--output', report)
        document = json.loads(report.read_text())
        assert document['query_vertex_ids'] == [100, 200, 300]
        assert {tuple(row) for row in document['matches']} == expected(arcs)
        for option, value, status, count in [('--num', '1', 'count_limit_reached', 1),
                                            ('--num', '0', 'count_limit_reached', 0),
                                            ('--time-limit', '0', 'time_limit_reached', 0)]:
            report.unlink()
            run(root, plain, option, value, '--output', report)
            document = json.loads(report.read_text())
            assert document['summary']['status'] == status
            assert document['summary']['complete'] is False
            assert document['summary']['match_count'] == len(document['matches']) == count
        # 64-bit counts must not be truncated by atoi.
        report.unlink()
        run(root, plain, '--num', '18446744073709551615', '--output', report)
        assert json.loads(report.read_text())['count_limit'] == 18446744073709551615
        # Run beyond the old smoke-test cap, with both guards truly disabled.
        complete = root / 'complete.txt'
        complete.write_text(''.join(f'{u} {v}\n' for u in range(12) for v in range(12) if u != v))
        for index, options in enumerate([[], ['--num', '1', '--time-limit', '0',
                                               '--num', 'MAX', '--time-limit', 'MAX']]):
            unlimited_report = root / f'unlimited-{index}.json'
            result = run(root, complete, *options, '--output', unlimited_report)
            document = json.loads(unlimited_report.read_text())
            assert 'Result limit: disabled' in result.stdout and 'Time limit: disabled' in result.stdout
            assert document['count_limit'] is None and document['time_limit_seconds'] is None
            assert document['summary']['status'] == 'completed'
            assert document['summary']['complete'] is True
            assert document['summary']['match_count'] == len(document['matches']) == 12 * 11 * 10
            assert len(set(map(tuple, document['matches']))) == 12 * 11 * 10
        # No output argument: one distinct result for each invocation.
        run(root, plain)
        run(root, plain)
        generated = list((root / 'results').glob('*.json'))
        assert len(generated) == 2
        for item in generated:
            assert json.loads(item.read_text())['summary']['status'] == 'completed'
        # Explicit full export: all parallel batches end up in exactly one file.
        all_directory = root / 'all-results'
        all_report = all_directory / 'pokec.json'
        run(root, complete, '--all', '--threads', '4', '--result-buffer-rows', '1',
            '--output', all_report)
        assert list(all_directory.iterdir()) == [all_report]
        document = json.loads(all_report.read_text())
        assert {tuple(row) for row in document['matches']} == expected(
            {(u, v) for u in range(12) for v in range(12) if u != v})
        assert document['summary']['match_count'] == len(document['matches']) == 1320
        assert document['summary']['complete'] is True
        assert document['count_limit'] is None and document['time_limit_seconds'] is None
        for limit in (['--num', '1'], ['--num', '0'], ['--time-limit', '0']):
            for options in (['--all', *limit], [*limit, '--all']):
                rejected = root / 'rejected.json'
                result = run(root, plain, *options, '--output', rejected, success=False)
                assert '--all requires unlimited' in result.stderr
                assert not rejected.exists() and not Path(str(rejected) + '.part').exists()
        run(root, plain, '--all', '--num', 'MAX', '--time-limit', 'MAX',
            '--output', root / 'all-max.json')
        for bad in ['-1', '123abc', '18446744073709551616']:
            run(root, plain, '--num', bad, success=False)
        run(root, '--help')
        run(root, success=False)
        run(root, root / 'missing.txt', success=False)
        for content in [b'', b'# comments only\n', b'1\n', b'1 2 extra\n', b'-1 2\n',
                        b't 2 2\nv 0 0 0\nv 1 0 0\ne 0 1\n']:
            invalid = root / 'invalid.txt'
            invalid.write_bytes(content)
            run(root, invalid, success=False)
        invalid.write_bytes(compressed.read_bytes()[:-5])
        run(root, invalid, success=False)
        # An actual deadline inside the optimized last-depth loop must still close JSON.
        star = root / 'star.txt'
        with star.open('w') as stream:
            for vertex in range(1, 10001):
                stream.write(f'0 {vertex}\n{vertex} 0\n')
        deadline_report = root / 'deadline.json'
        run(root, star, '--time-limit', '1', '--output', deadline_report)
        with deadline_report.open('rb') as stream:
            stream.seek(max(0, deadline_report.stat().st_size - 4096))
            tail = stream.read().decode()
        summary = json.loads('{"summary":' + tail.rsplit('"summary":', 1)[1])['summary']
        assert summary['status'] == 'time_limit_reached' and summary['complete'] is False
        assert summary['match_count'] > 0
        assert not Path(str(deadline_report) + '.part').exists()

    print('Passed SNAP text/gzip, original-ID export, output isolation, limits and invalid-input checks.')


if __name__ == '__main__':
    main()
