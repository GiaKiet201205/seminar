#!/usr/bin/env python3
"""Convert text/gzip graphs once into a versioned TriFMatch binary CSR cache."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
MAGIC = b'TRIFCSR1'


def is_binary(path):
    with Path(path).open('rb') as stream:
        return stream.read(8) == MAGIC


def prepare_cache(source, output=None, force=False, converter=None):
    source = Path(source).resolve()
    target = Path(output).resolve() if output else Path(str(source) + '.tcsr')
    if source == target:
        raise ValueError('Input and output must be different files')
    source_stat = source.stat()
    signature = {'source': str(source), 'size': source_stat.st_size,
                 'mtime_ns': source_stat.st_mtime_ns, 'format_version': 1}
    metadata = Path(str(target) + '.source.json')
    previous = None
    if metadata.exists():
        try:
            previous = json.loads(metadata.read_text())
        except (ValueError, OSError):
            pass
    if not force and target.exists():
        if previous == signature and is_binary(target):
            print(f'Using binary CSR cache: {target}', flush=True)
            return target
        if previous is None or previous.get('source') != str(source):
            raise ValueError(f'Output already exists without matching provenance: {target}; use --force to replace it')
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_name(target.name + f'.converting-{os.getpid()}')
    try:
        command = list(converter) if isinstance(converter, (list, tuple)) else [str(converter or ROOT / 'build' / 'graph' / 'graph_convert')]
        subprocess.run([*command, str(source), str(temporary)], check=True)
        # Do not publish a cache if its source changed during conversion.
        current = source.stat()
        if (current.st_size, current.st_mtime_ns) != (signature['size'], signature['mtime_ns']):
            raise ValueError('Source changed during conversion; rerun conversion')
        temporary.replace(target)
        staging = metadata.with_name(metadata.name + f'.tmp-{os.getpid()}')
        staging.write_text(json.dumps(signature, indent=2) + '\n')
        staging.replace(metadata)
    finally:
        temporary.unlink(missing_ok=True)
        Path(str(temporary) + '.part').unlink(missing_ok=True)
    print(f'Binary CSR ready: {target}', flush=True)
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--force', action='store_true')
    parser.add_argument('--no-build', action='store_true', help='Use the existing graph_convert executable')
    args = parser.parse_args()
    if not args.no_build:
        subprocess.run(['cmake', '-S', str(ROOT), '-B', str(ROOT / 'build')], check=True)
        subprocess.run(['cmake', '--build', str(ROOT / 'build'), '--target', 'graph_convert', '-j', '4'], check=True)
    prepare_cache(args.source, args.output, args.force)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f'Conversion failed: {error}', file=sys.stderr)
        sys.exit(1)
