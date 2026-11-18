"""Disk conversion, conservative defaults, zero workspace and allocation failure."""
import csv
import gzip
import json
from pathlib import Path
import subprocess
import sys
import tempfile

BINARY = Path(sys.argv[1]).resolve()
ROOT = Path(__file__).resolve().parents[1]


def run(command, success=True):
    result = subprocess.run(list(map(str, command)), capture_output=True, text=True, timeout=30)
    assert (result.returncode == 0) == success, (command, result.stdout, result.stderr)
    return result


def main():
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        query = root / 'query.graph'
        query.write_text('t 3 3\nv 0 0 0\nv 1 0 0\nv 2 0 0\ne 0 1\ne 1 2\ne 2 0\n')
        for index, payload in enumerate([
            b'# ids\n10 9000000000000\n9000000000000 5\n5 10\n5 5\n10 9000000000000\n',
            b'', b'5 5\n', b'0 1\n1 2\n2 0\n2 1\n']):
            source, cache = root / f'{index}.txt.gz', root / f'{index}.tcsr'
            source.write_bytes(gzip.compress(payload))
            run([sys.executable, ROOT/'scripts/convert_graph_disk.py', source, cache, '--heap-limit-mb', '64'])
            documents = []
            for storage, incoming, workspace in [('memory','memory','32'), ('auto','scan','0')]:
                output = root / f'{index}-{storage}.json'
                run([BINARY, cache, '--query', query, '--output', output, '--output-mode', 'matches',
                     '--graph-storage', storage, '--incoming-mode', incoming, '--workspace-mb', workspace,
                     '--heap-limit-mb', '32', '--all'])
                documents.append(json.loads(output.read_text()))
            assert sorted(documents[0]['matches']) == sorted(documents[1]['matches'])
            low = documents[1]
            assert low['graph_storage'] == 'mmap' and low['configured_threads'] == 1
            assert low['incoming_mode'] == 'scan' and low['workspace_bytes'] == 0
            assert low['result_buffer_rows'] == 256
            assert low['summary']['incoming_index_bytes'] == low['summary']['peak_candidate_buffer_bytes'] == 0
            assert low['heap_limit_bytes'] <= 32 * 1024**2
            if payload:
                reference = root / f'text-{index}.json'
                run([BINARY, source, '--query', query, '--output', reference, '--output-mode', 'matches'])
                assert sorted(json.loads(reference.read_text())['matches']) == sorted(low['matches'])
            else:
                assert low['matches'] == []
            before = cache.read_bytes()
            run([sys.executable, ROOT/'scripts/convert_graph_disk.py', source, cache], success=False)
            assert cache.read_bytes() == before
        # Public profile: disk conversion first, single-worker mapped matching.
        source = root / 'profile.txt'
        source.write_text('0 1\n1 2\n2 0\n')
        output = root / 'profile.csv'
        run([sys.executable, ROOT/'run.py', '--profile', 'low-memory', source, '--query', query,
             '--workspace-mb', '0', '--heap-limit-mb', '64', '--all', '--output', output])
        with output.open(newline='') as stream:
            values = {row['Thông số']: row['Giá trị'] for row in csv.DictReader(stream)}
        assert values['Số luồng'] == '1' and values['Lưu trữ graph'] == 'mmap'
        assert values['Dung lượng incoming CSR'] == '0' and values['Tổng số ánh xạ'] == '3'
        # Allocation limits must fail instead of publishing a truncated result.
        source = root / 'large.txt'
        source.write_text(''.join(f'{u} {(u+1)%20000}\n' for u in range(20000)))
        cache = root / 'large.tcsr'
        run([sys.executable, ROOT/'scripts/convert_graph_disk.py', source, cache, '--heap-limit-mb', '64'])
        failed = root / 'failed.csv'
        result = run([BINARY, cache, '--heap-limit-mb', '1', '--output', failed], success=False)
        assert 'heap' in result.stderr
        assert not failed.exists() and not Path(str(failed)+'.part').exists()
        bad = root / 'bad.txt'
        for content in ['-1 2\n', '0 9223372036854775808\n', 't 1 0\n']:
            bad.write_text(content)
            target = root / 'bad.tcsr'
            run([sys.executable, ROOT/'scripts/convert_graph_disk.py', bad, target], success=False)
            assert not target.exists() and not Path(str(target)+'.part').exists()
    print('Passed low-memory defaults, disk conversion, zero workspace, limits and profile.')


if __name__ == '__main__':
    main()
