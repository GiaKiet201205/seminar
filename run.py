#!/usr/bin/env python3
"""Build TriFMatch, reuse a binary CSR cache, then run the supplied graph."""
import argparse
import subprocess
import sys
from pathlib import Path
from scripts.convert_graph import is_binary, prepare_cache

root = Path(__file__).resolve().parent


def data_argument(arguments):
    value_options = {'--query', '-q', '--output', '-o', '--output-mode', '--num', '-n',
                     '--time-limit', '-t', '--successor-equivalence', '--forward-check', '--hall-check',
                     '--arc-check', '--failure-cache', '--failure-policy', '--filter-budget', '--scheduler', '--graph-storage',
                     '--incoming-mode', '--workspace-mb', '--heap-limit-mb',
                     '--csr-buffer-mb', '--arc-max-depth', '--containment-check',
                     '--candidate-mode', '--star-count', '--clique-count', '--intersection-order', '--threads', '--split-threshold', '--result-buffer-rows'}
    index = 0
    while index < len(arguments):
        token = arguments[index]
        if token in ('--data', '-d'):
            return index + 1, ''
        if token.startswith('--data='):
            return index, '--data='
        if token in value_options:
            index += 2
            continue
        if not token.startswith('-'):
            return index, ''
        index += 1
    return None, ''


def main():
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    parser.add_argument('--no-binary-cache', action='store_true')
    parser.add_argument('--profile', choices=['8gb-4core', 'low-memory'])
    parser.add_argument('--build-jobs', type=int, default=1)
    options, arguments = parser.parse_known_args()
    if not arguments:
        print('Usage: python3 run.py DATA_FILE [--query QUERY_FILE] [--output RESULT.csv] [--output-mode summary|matches] [--no-binary-cache]')
        return 1
    if options.build_jobs < 1:
        raise ValueError('--build-jobs must be positive')
    if options.profile == 'low-memory':
        from scripts.resource_profile import low_memory_arguments
        if options.no_binary_cache:
            raise ValueError('low-memory requires binary caching')
        arguments = low_memory_arguments(arguments)
        print('Profile low-memory: one worker, mapped CSR, incoming scan, bounded workspace', flush=True)
    if options.profile == '8gb-4core':
        from scripts.resource_profile import profile_arguments, restrict_cpus
        if options.no_binary_cache:
            raise ValueError('8gb-4core requires binary caching; remove --no-binary-cache')
        arguments = profile_arguments(arguments)
        cpus = restrict_cpus()
        print(f'Profile 8gb-4core: physical-core CPU mask {cpus}; lazy CSR; '
              'up to 4 workers; conversion/matcher address-space cap 6 GiB', flush=True)
    subprocess.run(['cmake', '-S', str(root), '-B', str(root / 'build')], check=True)
    subprocess.run(['cmake', '--build', str(root / 'build'), '-j',
                    str(options.build_jobs)], check=True)
    if options.profile == '8gb-4core':
        from scripts.resource_profile import restrict_memory
        budget = restrict_memory()
        print(f'Effective address-space cap: {budget} bytes per process', flush=True)
    index, prefix = data_argument(arguments)
    if not options.no_binary_cache and index is not None and index < len(arguments):
        source = Path(arguments[index][len(prefix):])
        if source.is_file() and not is_binary(source):
            converter = None
            if options.profile == 'low-memory' and source.suffix == '.graph':
                raise ValueError('low-memory: labeled .graph data must be converted to .tcsr first; disk conversion currently supports SNAP')
            if options.profile == 'low-memory' and source.suffix != '.graph':
                limit_parser = argparse.ArgumentParser(add_help=False)
                limit_parser.add_argument('--heap-limit-mb', type=int)
                limits, _ = limit_parser.parse_known_args(arguments)
                converter = [sys.executable, str(root / 'scripts/convert_graph_disk.py'),
                             '--heap-limit-mb', str(limits.heap_limit_mb)]
            arguments[index] = prefix + str(prepare_cache(source, converter=converter))
    return subprocess.run([str(root / 'build' / 'src' / 'main.o'), *arguments]).returncode


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f'Cannot build or run TriFMatch: {error}', file=sys.stderr)
        sys.exit(1)
