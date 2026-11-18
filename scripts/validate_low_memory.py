#!/usr/bin/env python3
"""Validate full cycle counts and measure resources with one CPU and allocation caps."""
import argparse
import csv
import json
import os
from pathlib import Path
import resource
import sys
import time


def measured(command, log, heap_mb):
    start = time.monotonic()
    with log.open('w') as stream:
        pid = os.fork()
        if pid == 0:
            try:
                os.dup2(stream.fileno(), 1); os.dup2(stream.fileno(), 2)
                if hasattr(os, 'sched_getaffinity'):
                    os.sched_setaffinity(0, {min(os.sched_getaffinity(0))})
                soft, hard = resource.getrlimit(resource.RLIMIT_DATA)
                limits = [heap_mb * 1024**2]
                limits += [v for v in (soft, hard) if v != resource.RLIM_INFINITY]
                resource.setrlimit(resource.RLIMIT_DATA, (min(limits), hard))
                os.execv(command[0], command)
            except BaseException:
                os._exit(127)
        _, status, usage = os.wait4(pid, 0)
    return {'command': command, 'returncode': os.WEXITSTATUS(status) if os.WIFEXITED(status) else -os.WTERMSIG(status),
            'wall_seconds': time.monotonic() - start, 'peak_rss_bytes': usage.ru_maxrss * 1024,
            'heap_limit_mb': heap_mb, 'single_cpu_affinity': True, 'log': log.name}


def main():
    project = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', required=True, type=Path)
    parser.add_argument('--vertices', type=int, default=100000)
    parser.add_argument('--radius', type=int, default=6)
    parser.add_argument('--low-heap-mb', type=int, default=16)
    parser.add_argument('--baseline-heap-mb', type=int, default=64)
    parser.add_argument('--conversion-heap-mb', type=int, default=64)
    args = parser.parse_args()
    if (args.radius < 2 or args.vertices <= 3 * args.radius or args.output_dir.exists() or
            min(args.low_heap_mb, args.baseline_heap_mb, args.conversion_heap_mb) < 1):
        parser.error('need radius >=2, vertices >3*radius, and a new output directory')
    root = args.output_dir.resolve()
    root.mkdir(parents=True)
    source, cache, query = root/'data.txt', root/'data.tcsr', root/'cycle3.graph'
    steps = [delta for delta in range(-args.radius, args.radius+1) if delta]
    with source.open('w') as stream:
        for u in range(args.vertices):
            for delta in steps:
                stream.write(f'{u} {(u+delta)%args.vertices}\n')
    query.write_text('t 3 3\nv 0 0 0\nv 1 0 0\nv 2 0 0\ne 0 1\ne 1 2\ne 2 0\n')
    expected = args.vertices * sum(-a-b in steps for a in steps for b in steps)
    conversion = measured([sys.executable, str(project/'scripts/convert_graph_disk.py'),
                           str(source), str(cache), '--heap-limit-mb', str(args.conversion_heap_mb)],
                          root/'conversion.log', args.conversion_heap_mb)
    if conversion['returncode']:
        raise RuntimeError(f'Disk conversion failed; inspect {root / "conversion.log"}')
    results = []
    variants = [('memory_incoming', 'memory', 'memory', '32', args.baseline_heap_mb),
                ('mapped_scan', 'mmap', 'scan', '16', args.low_heap_mb),
                ('mapped_zero_workspace', 'mmap', 'scan', '0', args.low_heap_mb),
                ('memory_tight_limit', 'memory', 'memory', '32', args.low_heap_mb)]
    for name, storage, incoming, workspace, heap in variants:
        output = root/f'{name}.csv'
        command = [str(project/'build/src/main.o'), str(cache), '--query', str(query), '--all',
                   '--output', str(output), '--threads', '1', '--graph-storage', storage,
                   '--incoming-mode', incoming, '--workspace-mb', workspace, '--heap-limit-mb', str(heap)]
        result = measured(command, root/f'{name}.log', heap)
        result['variant'] = name
        if result['returncode'] == 0:
            with output.open(newline='') as stream:
                values = {row['Thông số']: row['Giá trị'] for row in csv.DictReader(stream)}
            result.update({'complete': values['Đã tìm hết'] == 'true', 'matches': int(values['Tổng số ánh xạ']),
                           'query_seconds': float(values['Thời gian truy vấn']),
                           'graph_owned_array_bytes': int(values['Ước lượng mảng graph trong RAM']),
                           'incoming_index_bytes': int(values['Dung lượng incoming CSR']),
                           'candidate_buffer_bytes': int(values['Bộ đệm ứng viên cao nhất']),
                           'scan_fallbacks': int(values['Số lần chuyển sang scan ứng viên'])})
            if not result['complete'] or result['matches'] != expected:
                raise RuntimeError(f'Incorrect full cycle count for {name}: {result}')
        else:
            result['complete'] = False
        results.append(result)
        print(name, result, flush=True)
    document = {'scope': 'synthetic reciprocal ring, full enumeration, no SNAP-scale claim',
                'vertices': args.vertices, 'arcs': args.vertices * len(steps),
                'expected_ordered_cycle3_mappings': expected,
                'oracle': 'N times count of nonzero steps a,b,c in [-radius,radius] with a+b+c=0; N>3*radius',
                'limit_scope': 'RLIMIT_DATA limits heap/anonymous allocations, not file-backed resident pages or total RSS',
                'conversion': conversion, 'runs': results}
    (root/'report.json').write_text(json.dumps(document, indent=2)+'\n')
    low = next(run for run in results if run['variant'] == 'mapped_scan')
    if not low['complete']:
        raise RuntimeError(f'Low-memory run did not complete; inspect {root}')
    print('Validated:', root/'report.json')


if __name__ == '__main__':
    main()
