#!/usr/bin/env python3
"""Interleaved lazy forward-check ablation; keep raw counters and median timings."""
import argparse
import csv
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import tempfile


FIELDS = {
    'status': 'Trạng thái', 'complete': 'Đã tìm hết',
    'matches': 'Tổng số ánh xạ', 'states': 'Số trạng thái DFS (states)',
    'intersections': 'Số phép giao ứng viên', 'cache_hits': 'Số lần tái sử dụng ứng viên',
    'candidate_buffer_bytes': 'Bộ đệm ứng viên cao nhất',
    'forward_checks': 'Số kiểm tra forward', 'forward_pruned': 'Số prefix bị forward loại',
    'forward_candidate_visits': 'Số ứng viên xét khi forward',
    'forward_intersections': 'Số phép giao forward', 'forward_cache_hits': 'Số cache hit forward',
    'failure_cache_hits': 'Số failure cache hit', 'failure_cache_inserts': 'Số mục failure đã lưu',
    'hall_checks': 'Số kiểm tra Hall', 'hall_pruned': 'Số prefix bị Hall loại',
    'arc_checks': 'Số kiểm tra arc', 'arc_pruned': 'Số prefix bị arc loại',
    'filter_budget_skips': 'Số lần hết ngân sách filter',
    'stolen_tasks': 'Số task lấy từ worker khác', 'queue_wait_ns': 'Thời gian chờ hàng đợi cộng dồn',
    'query_seconds': 'Thời gian truy vấn', 'enumeration_seconds': 'Thời gian liệt kê',
    'loading_seconds': 'Thời gian nạp dữ liệu', 'wall_seconds': 'Tổng thời gian chạy',
    'peak_rss_bytes': 'RAM cao nhất',
}


def positive(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError('must be positive')
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('data', type=Path)
    parser.add_argument('--query', required=True, type=Path)
    parser.add_argument('--binary', type=Path, default=Path(__file__).resolve().parents[1] / 'build/src/main.o')
    parser.add_argument('--threads', type=positive, nargs='+', default=[1, 4])
    parser.add_argument('--variants', nargs='+', choices=['baseline', 'forward', 'failure', 'hall', 'arc', 'all'],
                        default=['baseline', 'forward'])
    parser.add_argument('--schedulers', nargs='+', choices=['shared', 'steal'], default=['shared'])
    parser.add_argument('--graph-storages', nargs='+', choices=['memory', 'mmap'], default=['memory'])
    parser.add_argument('--failure-cache', type=positive, default=4096)
    parser.add_argument('--filter-budget', type=positive, default=8192)
    parser.add_argument('--repeat', type=positive, default=3)
    parser.add_argument('--successor-equivalence', choices=['on', 'off'], default='on')
    parser.add_argument('--include-eager', action='store_true', help='also run sequential eager')
    parser.add_argument('--num', type=positive, help='optional result limit; disables speedup claims')
    parser.add_argument('--time-limit', type=positive, help='optional enumeration limit in seconds')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    if args.output.exists():
        parser.error('output already exists; choose a new path')
    for path in (args.data, args.query, args.binary):
        if not path.is_file():
            parser.error(f'file does not exist: {path}')
    variants = [('lazy', 'off' if variant == 'baseline' else 'on', threads, variant, scheduler, storage)
                for storage in dict.fromkeys(args.graph_storages)
                for scheduler in dict.fromkeys(args.schedulers)
                for threads in dict.fromkeys(args.threads)
                for variant in dict.fromkeys(args.variants)]
    if args.include_eager:
        variants.append(('eager', 'off', 1, 'eager', 'shared', 'memory'))
    runs = []
    with tempfile.TemporaryDirectory(prefix='trifmatch-ablation-') as temporary:
        for repeat in range(args.repeat):
            # Alternate execution order to reduce systematic cache-order bias.
            for mode, check, threads, variant, scheduler, storage in (variants if repeat % 2 == 0 else list(reversed(variants))):
                output = Path(temporary) / f'{len(runs)}.csv'
                command = [str(args.binary.resolve()), str(args.data.resolve()),
                           '--query', str(args.query.resolve()), '--output', str(output),
                           '--output-mode', 'summary', '--candidate-mode', mode,
                           '--forward-check', check, '--threads', str(threads),
                           '--successor-equivalence', args.successor_equivalence,
                           '--hall-check', 'on' if variant in ('hall', 'all') else 'off',
                           '--arc-check', 'on' if variant in ('arc', 'all') else 'off',
                           '--failure-cache', str(args.failure_cache if variant in ('failure', 'all') else 0),
                           '--filter-budget', str(args.filter_budget),
                           '--scheduler', scheduler, '--graph-storage', storage]
                if args.num:
                    command += ['--num', str(args.num)]
                if args.time_limit:
                    command += ['--time-limit', str(args.time_limit)]
                if not args.num and not args.time_limit:
                    command.append('--all')
                result = subprocess.run(command, capture_output=True, text=True)
                if result.returncode:
                    raise RuntimeError(f'benchmark failed: {command}\n{result.stdout}\n{result.stderr}')
                with output.open(newline='') as stream:
                    values = {row[0]: row[1] for row in list(csv.reader(stream))[1:]}
                run = {'mode': mode, 'forward_check': check, 'threads': threads, 'repeat': repeat,
                       'command': command, 'variant': variant, 'scheduler': scheduler, 'graph_storage': storage}
                for field, label in FIELDS.items():
                    value = values[label]
                    if field == 'complete':
                        value = value == 'true'
                    elif field != 'status':
                        value = float(value) if field.endswith('_seconds') else int(value)
                    run[field] = value
                runs.append(run)
                print(f'{variant}/{scheduler}/{storage} forward={check} threads={threads} repeat={repeat + 1}: '
                      f'{run["query_seconds"]:.6f}s, {run["states"]} states, '
                      f'{run["matches"]} matches, {run["status"]}', flush=True)
    complete = all(run['complete'] for run in runs)
    counts_agree = len({run['matches'] for run in runs}) == 1
    if complete and not counts_agree:
        raise RuntimeError('complete runs disagree on match count')
    summaries = []
    for mode, check, threads, variant, scheduler, storage in variants:
        group = [run for run in runs if (run['mode'], run['variant'], run['threads'], run['scheduler'], run['graph_storage']) == (mode, variant, threads, scheduler, storage)]
        summary = {'mode': mode, 'forward_check': check, 'threads': threads, 'variant': variant,
                   'scheduler': scheduler, 'graph_storage': storage}
        for field in FIELDS:
            if field not in ('status', 'complete'):
                summary['median_' + field] = statistics.median(run[field] for run in group)
        baseline = [run['query_seconds'] for run in runs
                    if run['mode'] == 'lazy' and run['variant'] == 'baseline' and run['threads'] == threads
                    and run['scheduler'] == scheduler and run['graph_storage'] == storage]
        seconds = summary['median_query_seconds']
        summary['speedup_vs_lazy_off_same_threads'] = (
            statistics.median(baseline) / seconds
            if baseline and seconds > 0 and complete and not args.num and not args.time_limit else None)
        summaries.append(summary)
    report = {
        'schema_version': 1,
        'data': str(args.data.resolve()), 'query': str(args.query.resolve()),
        'data_size_bytes': args.data.stat().st_size, 'data_mtime_ns': args.data.stat().st_mtime_ns,
        'platform': platform.platform(),
        'cpu_affinity': sorted(os.sched_getaffinity(0)) if hasattr(os, 'sched_getaffinity') else None,
        'successor_equivalence': args.successor_equivalence,
        'complete': complete, 'match_counts_agree': counts_agree,
        'validation_scope': 'count agreement only; full mapping equality is covered by regression tests',
        'time_scope': 'query includes preparation and enumeration; summary output does not write mappings',
        'summaries': summaries, 'runs': runs,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open('x') as stream:
        json.dump(report, stream, indent=2)
        stream.write('\n')
    print(f'Report: {args.output}')


if __name__ == '__main__':
    main()
