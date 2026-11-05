#!/usr/bin/env python3
"""Independent full cycle3 count, SNAP/TCSR audit, and exact parallel subset checks.

One combined CSV per dataset is retained. Temporary mappings and induced graphs are
removed after verification. Requires g++, zlib and the built TriFMatch binary.
"""
import argparse
import csv
import hashlib
import json
import os
import statistics
from pathlib import Path
import subprocess
import tempfile
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[1]
DATASETS = {'pokec': 'soc-pokec-relationships.txt.gz',
            'livejournal': 'soc-LiveJournal1.txt.gz'}
RUN_LABELS = {
    'snap-full-1': 'SNAP toàn bộ (1 luồng)',
    'tcsr-full-1': 'TCSR toàn bộ (1 luồng)',
    'tcsr-full-4': 'TCSR toàn bộ (4 luồng)',
    'snap-subgraph-1': 'SNAP đồ thị con (1 luồng)',
    'snap-subgraph-4': 'SNAP đồ thị con (4 luồng)',
    'tcsr-subgraph-1': 'TCSR đồ thị con (1 luồng)',
    'tcsr-subgraph-4': 'TCSR đồ thị con (4 luồng)',
}
AUDIT_LABELS = {
    'raw_edges': 'Số dòng cạnh SNAP',
    'unique_edges': 'Số cạnh SNAP duy nhất',
    'raw_duplicate_edges': 'Số cạnh trùng SNAP',
    'raw_self_loops': 'Số self-loop SNAP',
    'tcsr_self_loops': 'Số self-loop TCSR',
    'tcsr_duplicate_edges': 'Số cạnh trùng TCSR',
    'tcsr_edges_equal_snap_unique_edges': 'Tập cạnh TCSR khớp SNAP',
    'tcsr_vertices_equal_snap_vertices': 'Tập ID đỉnh TCSR khớp SNAP',
    'vertices': 'Số đỉnh toàn bộ',
    'selected_vertices': 'Số đỉnh được chọn cho đồ thị con',
    'selected_max_original_id': 'ID gốc lớn nhất được chọn',
    'subgraph_edges': 'Số cạnh đồ thị con',
    'subgraph_independent_mappings': 'Số ánh xạ độc lập trên đồ thị con',
    'full_independent_mappings': 'Số ánh xạ độc lập trên toàn bộ',
    'source_file': 'File SNAP gốc',
    'cache_file': 'File cache TCSR',
    'independent_method': 'Phương pháp kiểm chứng độc lập',
    'subgraph_every_mapping_valid_injective_and_unique_1_and_4_threads':
        'Mọi ánh xạ đồ thị con hợp lệ, injective, không trùng (1/4 luồng)',
    'subgraph_exact_mapping_sets_equal_1_and_4_threads':
        'Hai tập ánh xạ đồ thị con khớp chính xác (1/4 luồng)',
    'subgraph_complete_by_independent_cardinality':
        'Đồ thị con không thiếu ánh xạ theo số đếm độc lập',
    'full_mapping_sets_equal_independent_oracle_1_and_4_threads':
        'Tập ánh xạ toàn graph khớp chính xác oracle độc lập (TCSR, 1/4 luồng)',
    'cpu_affinity_mask': 'CPU affinity kế thừa của các tiến trình đo',
}
STABILITY_LABELS = {
    'repeats': 'Số lần đo', 'warmup_runs': 'Số lần chạy làm ấm (không tính thống kê)',
    'mean_query_seconds': 'query_seconds trung bình',
    'sample_stdev_seconds': 'Độ lệch chuẩn mẫu query_seconds',
    'coefficient_of_variation_percent': 'Hệ số biến thiên CV = stdev/mean (%)',
    'min_query_seconds': 'query_seconds nhỏ nhất', 'max_query_seconds': 'query_seconds lớn nhất',
    'all_match_counts_equal': 'Số ánh xạ giống nhau ở mọi lần đo',
    'match_count': 'Số ánh xạ mỗi lần đo', 'states': 'Số trạng thái DFS mỗi lần đo',
    'all_states_equal': 'Số trạng thái DFS giống nhau ở mọi lần đo',
    'output_mode': 'Chế độ xuất kết quả', 'mappings_written_to_disk': 'Số ánh xạ ghi ra đĩa',
    'cpu_model': 'CPU', 'logical_cpus_available': 'Số CPU logic được phép dùng',
    'ram_total_bytes': 'RAM hệ thống (byte)', 'method': 'Phương pháp đo',
    'cpu_affinity_mask': 'CPU affinity của tiến trình đo',
}


def combined_rows(report):
    runs = report['engine_runs']
    header = ['Nhóm', 'Thông số', 'Đơn vị', *[RUN_LABELS.get(k, k) for k in runs],
              'Kiểm chứng / thông tin chung']
    rows = [header]
    units = {'Số đỉnh dữ liệu': 'đỉnh', 'Số cạnh có hướng dữ liệu': 'cạnh',
             'Số đỉnh truy vấn': 'đỉnh', 'Số cạnh truy vấn': 'cạnh', 'Số luồng': 'luồng',
             'Giới hạn kết quả': 'ánh xạ', 'Giới hạn thời gian': 'giây',
             'Tổng số ánh xạ': 'ánh xạ', 'Số trạng thái DFS (states)': 'trạng thái',
             'Thời gian nạp dữ liệu': 'giây', 'Thời gian truy vấn': 'giây',
             'Tổng thời gian chạy': 'giây', 'RAM cao nhất': 'byte',
             'Số ánh xạ ghi ra đĩa': 'ánh xạ'}
    units['Thời gian trước khi hoàn tất file'] = 'giây'
    metrics = dict.fromkeys(key for run in runs.values() for key in run)
    for metric in metrics:
        rows.append(['Kết quả chạy', metric, units.get(metric, ''),
                     *[str(run.get(metric, '')) for run in runs.values()], ''])
    for key, value in report.items():
        if key == 'engine_runs':
            continue
        if key == 'measurement_notes':
            for label, note in value.items():
                rows.append(['Ghi chú phép đo', label, '', *[''] * len(runs), str(note)])
        elif key == 'stability':
            for metric, item in value.items():
                if metric == 'query_seconds':
                    for index, seconds in enumerate(item, 1):
                        rows.append(['Độ ổn định 4 luồng', f'Lần đo {index}: query_seconds', 'giây',
                                     *[''] * len(runs), str(seconds)])
                else:
                    text = json.dumps(item, ensure_ascii=False) if not isinstance(item, str) else item
                    unit = 'giây' if metric.endswith('_seconds') else ''
                    rows.append(['Độ ổn định 4 luồng', STABILITY_LABELS.get(metric, metric), unit,
                                 *[''] * len(runs), text])
        elif key == 'input_sha256':
            for path, digest in value.items():
                rows.append(['SHA-256', path, '', *[''] * len(runs), digest])
        else:
            text = json.dumps(value, ensure_ascii=False) if not isinstance(value, str) else value
            rows.append(['Kiểm chứng độc lập', AUDIT_LABELS.get(key, key), '',
                         *[''] * len(runs), text])
    return rows


def write_combined_report(name, report, output):
    path = Path(output) / f'{name}-validation.csv'
    temporary = path.with_name(path.name + '.tmp')
    created = False
    try:
        with temporary.open('x', newline='', encoding='utf-8') as stream:
            created = True
            csv.writer(stream).writerows(combined_rows(report))
        with temporary.open(newline='', encoding='utf-8') as stream:
            assert list(csv.reader(stream)) == combined_rows(report), 'Merged CSV lost information'
        os.link(temporary, path)  # Publish without overwriting an existing report.
    finally:
        if created:
            temporary.unlink(missing_ok=True)
    return path


def execute(command):
    subprocess.run(list(map(str, command)), check=True)


def summary(path):
    with path.open(newline='', encoding='utf-8') as stream:
        return {r['Thông số']: r['Giá trị'] for r in csv.DictReader(stream)}


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def mapping_set(path, adjacency, base, expected):
    """Validate all rows, encode triples injectively (not a probabilistic hash)."""
    seen = set()
    reading = False
    count = 0
    with path.open() as stream:
        for line in stream:
            if not reading:
                if line.strip() == '"matches": [':
                    reading = True
                continue
            if line.strip() == '],':
                break
            text = line.strip().rstrip(',')
            if not text:
                continue
            a, b, c = map(int, text[1:-1].split(','))
            assert len({a, b, c}) == 3, ('Not injective', a, b, c)
            assert b in adjacency.get(a, ()) and c in adjacency.get(b, ()) and a in adjacency.get(c, ()), (
                'Invalid directed cycle', a, b, c)
            encoded = (a * base + b) * base + c
            assert encoded not in seen, ('Duplicate mapping', a, b, c)
            seen.add(encoded)
            count += 1
    assert reading and count == expected == len(seen), (count, expected, len(seen))
    # Valid + unique + exact independent cardinality implies no missing mappings.
    return seen


def measure_stability(binary, cache, query, temporary, repeats=5, expected=None):
    """Serial fresh processes, one full warmup, sample standard deviation."""
    if repeats < 2:
        raise ValueError('At least two repeats are required')
    times, counts, states = [], [], []
    for index in range(repeats + 1):
        target = Path(temporary) / f'stability-{index}.csv'
        subprocess.run(list(map(str, [binary, cache, '--query', query, '--all', '--threads', 4,
                                     '--output-mode', 'summary', '--output', target])),
                       check=True, capture_output=True, text=True)
        row = summary(target)
        assert row['Đã tìm hết'] == 'true' and row['Số ánh xạ ghi ra đĩa'] == '0'
        count = int(row['Tổng số ánh xạ'])
        assert expected is None or count == expected
        target.unlink()
        if index == 0:
            continue
        seconds = float(row['Thời gian truy vấn'])
        times.append(seconds)
        counts.append(count)
        states.append(int(row['Số trạng thái DFS (states)']))
        print(f'Stability {index}/{repeats}: query_seconds={seconds:.6f}, matches={count}', flush=True)
    mean = statistics.mean(times)
    deviation = statistics.stdev(times)
    model = next((line.split(':', 1)[1].strip() for line in Path('/proc/cpuinfo').read_text().splitlines()
                  if line.startswith('model name')), 'unknown')
    return {'repeats': repeats, 'warmup_runs': 1, 'query_seconds': times,
            'mean_query_seconds': mean, 'sample_stdev_seconds': deviation,
            'coefficient_of_variation_percent': 100 * deviation / mean if mean else 0,
            'min_query_seconds': min(times), 'max_query_seconds': max(times),
            'all_match_counts_equal': len(set(counts)) == 1, 'match_count': counts[0],
            'states': states[0] if len(set(states)) == 1 else states,
            'all_states_equal': len(set(states)) == 1,
            'output_mode': 'summary', 'mappings_written_to_disk': 0,
            'cpu_model': model, 'logical_cpus_available': len(os.sched_getaffinity(0)),
            'cpu_affinity_mask': sorted(os.sched_getaffinity(0)),
            'ram_total_bytes': os.sysconf('SC_PHYS_PAGES') * os.sysconf('SC_PAGE_SIZE'),
            'method': '1 full warmup + sequential fresh processes; warm OS cache; inherited process affinity mask; no per-worker pinning or background-load control'}


def verify_full_mapping_sets(binary, auditor, source, cache, query, temporary):
    temporary = Path(temporary)
    paths = []
    for threads in (1, 4):
        path = temporary / f'full-mappings-{threads}.json'
        execute([binary, cache, '--query', query, '--all', '--threads', threads,
                 '--output-mode', 'matches', '--output', path])
        paths.append(path)
    audit = temporary / 'full-set-audit.json'
    graph = temporary / 'full-set-subgraph.txt'
    execute([auditor, source, cache, graph, audit, 100000, *paths])
    result = json.loads(audit.read_text())
    assert result['full_mapping_sets_equal_independent_oracle_1_and_4_threads'] is True
    for path in [*paths, graph, audit]:
        path.unlink()
    return result


def verify_engine(name, source, cache, subgraph, independent, output, temporary, repeats=0, auditor=None):
    output = Path(output)
    temporary = Path(temporary)
    output.mkdir(parents=True, exist_ok=True)
    binary = ROOT / 'build/src/main.o'
    query = ROOT / 'datasets/queries/cycle3.graph'
    report = dict(independent)
    report['source_file'] = str(source.resolve())
    report['cache_file'] = str(cache.resolve())
    report['input_sha256'] = {str(path.resolve()): sha256(path) for path in (source, cache, query)}
    report['independent_method'] = 'SNAP-only sorted adjacency intersections; minimum vertex + 3 rotations'
    report['engine_runs'] = {}
    report['cpu_affinity_mask'] = sorted(os.sched_getaffinity(0))
    subcache = temporary / f'{name}-subgraph.tcsr'
    execute([ROOT / 'build/graph/graph_convert', subgraph, subcache])
    for label, data, threads in [('snap-full-1', source, 1), ('tcsr-full-1', cache, 1),
                                  ('tcsr-full-4', cache, 4), ('snap-subgraph-1', subgraph, 1),
                                  ('snap-subgraph-4', subgraph, 4),
                                  ('tcsr-subgraph-1', subcache, 1), ('tcsr-subgraph-4', subcache, 4)]:
        target = temporary / f'{name}-{label}.csv'
        execute([binary, data, '--query', query, '--all', '--threads', threads, '--output', target])
        row = summary(target)
        expected = independent['subgraph_independent_mappings' if 'subgraph' in label
                               else 'full_independent_mappings']
        assert row['Đã tìm hết'] == 'true' and int(row['Tổng số ánh xạ']) == expected
        report['engine_runs'][label] = row
        target.unlink()

    adjacency = {}
    with subgraph.open() as stream:
        for line in stream:
            a, b = map(int, line.split())
            adjacency.setdefault(a, set()).add(b)
    base = independent['selected_max_original_id'] + 1
    reference = None
    for label, data, threads in [('snap', subgraph, 1), ('snap', subgraph, 4),
                                  ('tcsr', subcache, 1), ('tcsr', subcache, 4)]:
        target = temporary / f'{name}-mappings-{label}-{threads}.json'
        execute([binary, data, '--query', query, '--all', '--threads', threads,
                 '--output-mode', 'matches', '--output', target])
        current = mapping_set(target, adjacency, base, independent['subgraph_independent_mappings'])
        if reference is not None:
            assert reference == current, 'Parallel mapping sets differ'
        else:
            reference = current
        target.unlink()
    report['subgraph_every_mapping_valid_injective_and_unique_1_and_4_threads'] = True
    report['subgraph_exact_mapping_sets_equal_1_and_4_threads'] = True
    report['subgraph_complete_by_independent_cardinality'] = True
    del reference, current, adjacency
    subcache.unlink()
    if auditor:
        full = verify_full_mapping_sets(binary, auditor, source, cache, query, temporary)
        assert full['full_independent_mappings'] == independent['full_independent_mappings']
        report['full_mapping_sets_equal_independent_oracle_1_and_4_threads'] = True
    report['measurement_notes'] = measurement_notes(report['engine_runs'])
    if repeats:
        report['stability'] = measure_stability(binary, cache, query, temporary, repeats,
                                                 independent['full_independent_mappings'])
    path = write_combined_report(name, report, output)
    print(f'VALIDATED {name}: {independent["full_independent_mappings"]:,} full mappings; report {path}', flush=True)
    return report


def measurement_notes(runs):
    baseline = float(runs['tcsr-full-1']['Thời gian truy vấn'])
    parallel = float(runs['tcsr-full-4']['Thời gian truy vấn'])
    return {
        'Ghi ánh xạ trên toàn graph': 'Chỉ đếm; 0 ánh xạ ghi ra đĩa; CSV chỉ lưu thống kê',
        'Phạm vi query_seconds': 'Gồm chuẩn bị query, DFS, đếm và đồng bộ; không gồm nạp graph hoặc ghi CSV cuối',
        'Phạm vi wall_seconds': 'Số đo mới gồm đóng/công bố file trong finish; không gồm cập nhật ô thời gian, fsync hoặc hủy graph',
        'Kiểm chứng xuất ánh xạ': 'Đồ thị con xuất JSON tạm; --full-set còn xuất toàn graph để so sánh chính xác với oracle; sau đó xóa',
        'Tăng tốc query TCSR (một cặp phép đo)': f'{baseline / parallel:.6f}x' if parallel else 'Không xác định',
        'Diễn giải tăng tốc': 'Mức tăng quan sát trên máy thử nghiệm; chưa đo băng thông/cache miss để kết luận memory-bound hoặc false sharing',
        'Diễn giải CV': 'Chỉ mô tả độ ổn định thời gian trong nhóm đo; không chứng minh có hoặc không có race condition',
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dataset', choices=[*DATASETS, 'all'], default='pokec')
    parser.add_argument('--vertices', type=int, default=100000)
    parser.add_argument('--repeats', type=int, default=5, help='Stability repeats (at least 2; 0 disables)')
    parser.add_argument('--cpus', help='Fixed inherited CPU mask, e.g. 0,2,4,6; no per-worker pinning')
    parser.add_argument('--full-set', action='store_true', help='Exact full mapping multiset check using temporary large JSON files')
    parser.add_argument('--output', type=Path, default=ROOT / 'results/validation-cycle3' /
                        datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'))
    args = parser.parse_args()
    if args.vertices < 1:
        parser.error('--vertices must be positive')
    if args.repeats < 0 or args.repeats == 1:
        parser.error('--repeats must be 0 or at least 2')
    if args.cpus:
        try:
            cpus = {int(value) for value in args.cpus.split(',')}
            if not cpus or not cpus <= os.sched_getaffinity(0):
                raise ValueError('CPU mask must be nonempty and within the allowed CPUs')
            os.sched_setaffinity(0, cpus)
        except (ValueError, OSError) as error:
            parser.error(str(error))
    args.output.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(prefix='trifmatch-cycle3-') as directory:
        temporary = Path(directory)
        auditor = temporary / 'audit'
        execute(['g++', '-O3', '-std=c++17', ROOT / 'scripts/audit_cycle3.cpp', '-lz', '-o', auditor])
        for name in DATASETS if args.dataset == 'all' else [args.dataset]:
            source = ROOT / 'datasets/snap' / DATASETS[name]
            cache = Path(str(source) + '.tcsr')
            subgraph = temporary / f'{name}-subgraph.txt'
            independent_path = temporary / f'{name}-independent.json'
            execute([auditor, source, cache, subgraph, independent_path, args.vertices])
            independent = json.loads(independent_path.read_text())
            verify_engine(name, source, cache, subgraph, independent, args.output, temporary,
                          args.repeats, auditor if args.full_set else None)


if __name__ == '__main__':
    main()
