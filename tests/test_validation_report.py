"""An entire tiny validation retains one readable report and preserves evidence."""
import csv
import gzip
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from scripts import validate_cycle3 as validation

BINARY, CONVERTER, AUDITOR = map(lambda value: Path(value).resolve(), sys.argv[1:4])


def main():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        source = root / 'social,"network".txt.gz'
        source.write_bytes(gzip.compress(b'1 2\n2 3\n3 1\n'))
        cache = root / 'data.tcsr'
        subprocess.run([str(CONVERTER), str(source), str(cache)], check=True)
        subgraph = root / 'subgraph.txt'
        subgraph.write_text('1 2\n2 3\n3 1\n')
        output, scratch = root / 'reports', root / 'scratch'
        scratch.mkdir()
        independent = {'full_independent_mappings': 3, 'subgraph_independent_mappings': 3,
                       'selected_max_original_id': 3, 'raw_duplicate_edges': 0}
        report = validation.verify_engine('fixture', source, cache, subgraph,
                                          independent, output, scratch, repeats=3, auditor=AUDITOR)
        path = output / 'fixture-validation.csv'
        assert list(output.iterdir()) == [path]
        assert not list(scratch.iterdir())
        assert path.stat().st_size < 20000
        with path.open(newline='', encoding='utf-8') as stream:
            rows = list(csv.reader(stream))
        assert len(rows[0]) == 11 and all(len(row) == 11 for row in rows)
        indexed = {row[1]: row for row in rows[1:] if row[0] == 'Kết quả chạy'}
        assert indexed['Tổng số ánh xạ'][3:-1] == ['3'] * 7
        assert indexed['Số luồng'][3:-1] == ['1', '1', '4', '1', '4', '1', '4']
        assert indexed['Đã tìm hết'][3:-1] == ['true'] * 7
        assert indexed['Thời gian truy vấn'][2] == 'giây'
        assert indexed['Dữ liệu'][3] == str(source)
        assert indexed['Chế độ xuất kết quả'][3:-1] == ['summary (chỉ thống kê)'] * 7
        assert indexed['Số ánh xạ ghi ra đĩa'][3:-1] == ['0'] * 7
        assert report['full_mapping_sets_equal_independent_oracle_1_and_4_threads'] is True
        assert report['stability']['repeats'] == 3
        assert len(report['stability']['query_seconds']) == 3
        assert report['stability']['all_match_counts_equal'] is True
        assert report['stability']['match_count'] == 3
        assert report['stability']['mappings_written_to_disk'] == 0
        assert len([row for row in rows if row[0] == 'Độ ổn định 4 luồng'
                    and row[1].startswith('Lần đo ')]) == 3
        sha_rows = [row for row in rows[1:] if row[0] == 'SHA-256']
        assert len(sha_rows) == 3 and all(len(row[-1]) == 64 for row in sha_rows)
        assert any(row[1].startswith('Hai tập ánh xạ') and row[-1] == 'true' for row in rows)
        before = path.read_bytes()
        try:
            validation.write_combined_report('fixture', report, output)
        except FileExistsError:
            pass
        else:
            raise AssertionError('Existing report was overwritten')
        assert path.read_bytes() == before
        assert list(output.iterdir()) == [path]
    print('Passed one combined CSV, exact counts, configuration columns, Unicode paths, hashes and overwrite protection.')


if __name__ == '__main__':
    main()
