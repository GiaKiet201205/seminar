"""Compare compact CSV counts with full JSON matches, including partial runs."""
import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile

BINARY = Path(sys.argv[1]).resolve()


def run(root, data, *options, success=True):
    result = subprocess.run([str(BINARY), str(data), *map(str, options)], cwd=root,
                            text=True, capture_output=True, timeout=15)
    assert (result.returncode == 0) == success, (result.stdout, result.stderr)
    return result


def read_summary(path):
    assert path.stat().st_size < 8192
    with path.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) >= 34
    assert all(set(row) == {'Thông số', 'Giá trị', 'Đơn vị'} for row in rows)
    assert len({row['Thông số'] for row in rows}) == len(rows)
    assert next(row['Đơn vị'] for row in rows if row['Thông số'] == 'Tổng thời gian chạy') == 'giây'
    assert not Path(str(path) + '.part').exists()
    return {row['Thông số']: row['Giá trị'] for row in rows}


def main():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        data = root / 'social,"network".txt'
        data.write_text(''.join(f'{u} {v}\n' for u in range(12) for v in range(12) if u != v))
        # No export flags: exactly one small CSV, no mapping JSON or leftover temp file.
        run(root, data, '--threads', '4', '--all')
        files = list((root / 'results').iterdir())
        assert len(files) == 1 and files[0].suffix == '.csv'
        row = read_summary(files[0])
        assert row['Dữ liệu'] == str(data)
        assert row['Mẫu truy vấn'] == 'builtin:path3'
        assert row['Tổng số ánh xạ'] == '1320' and row['Đã tìm hết'] == 'true'
        assert row['Trạng thái'] == 'completed'
        assert row['Chế độ xuất kết quả'] == 'summary (chỉ thống kê)'
        assert row['Số ánh xạ ghi ra đĩa'] == '0'
        assert float(row['Tổng thời gian chạy']) >= float(row['Thời gian trước khi hoàn tất file'])
        assert row['Giới hạn kết quả'] == row['Giới hạn thời gian'] == 'Không giới hạn'
        for mode, workers in [('lazy', 1), ('lazy', 4), ('eager', 1)]:
            for limits in ([], ['--num', '13'], ['--num', '0'], ['--time-limit', '0']):
                output = root / 'summary.csv'
                reference = root / 'matches.json'
                flags = ['--candidate-mode', mode, '--threads', str(workers), *limits]
                run(root, data, *flags, '--output', output)
                run(root, data, *flags, '--output-mode', 'matches', '--output', reference)
                row = read_summary(output)
                document = json.loads(reference.read_text())
                assert document['summary']['wall_seconds'] >= document['summary']['wall_before_finish_seconds']
                assert int(row['Tổng số ánh xạ']) == len(document['matches'])
                assert row['Trạng thái'] == document['summary']['status']
                assert (row['Đã tìm hết'] == 'true') == document['summary']['complete']
                # Finite parallel runs can visit different prefixes before reaching a cap.
                if not limits:
                    assert int(row['Số trạng thái DFS (states)']) == document['summary']['states']
                count = int(row['Tổng số ánh xạ'])
                ratio = int(row['Số trạng thái DFS (states)']) / count if count else 0
                assert abs(float(row['Tỷ lệ states/matches']) - ratio) < 1e-6
                before = output.read_bytes()
                run(root, data, '--output', output, success=False)
                assert output.read_bytes() == before
                output.unlink()
                reference.unlink()
        query = root / 'no-matches.graph'
        query.write_text('t 1 0\nv 0 5 0\n')
        empty = root / 'empty.csv'
        run(root, data, '--query', query, '--output-mode', 'summary', '--output', empty)
        row = read_summary(empty)
        assert row['Tổng số ánh xạ'] == '0' and row['Đã tìm hết'] == 'true'
        run(root, data, '--output-mode', 'invalid', success=False)
    print('Passed compact CSV defaults, parallel/eager counts, limits, empty results, quoting and overwrite protection.')


if __name__ == '__main__':
    main()
