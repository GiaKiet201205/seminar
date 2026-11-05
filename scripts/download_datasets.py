#!/usr/bin/env python3
"""Download the two official directed SNAP edge lists without unpacking them."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import threading
import time
import gzip
import json
import os
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATASETS = {
    'pokec': {
        'name': 'soc-Pokec', 'nodes': 1632803, 'arcs': 30622564,
        'url': 'https://snap.stanford.edu/data/soc-pokec-relationships.txt.gz',
        'source': 'https://snap.stanford.edu/data/soc-Pokec.html',
    },
    'livejournal': {
        'name': 'soc-LiveJournal1', 'nodes': 4847571, 'arcs': 68993773,
        'url': 'https://snap.stanford.edu/data/soc-LiveJournal1.txt.gz',
        'source': 'https://snap.stanford.edu/data/soc-LiveJournal1.html',
    },
}


def download(info, directory, workers=4):
    target = directory / info['url'].rsplit('/', 1)[1]
    if target.exists():
        print(f'Already exists: {target}', flush=True)
        return
    partial = target.with_name(target.name + '.part')
    state = target.with_name(target.name + '.part.json')
    request = urllib.request.Request(info['url'], headers={'Range': 'bytes=0-0'})
    with urllib.request.urlopen(request, timeout=60) as response:
        content_range = response.headers.get('Content-Range', '')
        if response.status != 206 or not content_range.startswith('bytes 0-0/'):
            raise OSError('SNAP server did not accept resumable download')
        total = int(content_range.split('/')[-1])
    if state.exists():
        progress = json.loads(state.read_text())
        if progress['url'] != info['url'] or progress['total'] != total or not partial.exists():
            raise OSError(f'Invalid download state: {state}')
    else:
        prefix = partial.stat().st_size if partial.exists() else 0
        if prefix > total:
            raise OSError(f'Invalid partial file: {partial}')
        chunk_size = 8 * 1024 * 1024
        progress = {'url': info['url'], 'total': total, 'prefix': prefix,
                    'ranges': [[start, min(start + chunk_size, total) - 1]
                               for start in range(prefix, total, chunk_size)], 'done': []}
        state.write_text(json.dumps(progress))
    lock = threading.Lock()
    descriptor = os.open(partial, os.O_CREAT | os.O_RDWR, 0o644)
    try:
        os.ftruncate(descriptor, total)
        def fetch(index):
            start, end = progress['ranges'][index]
            for attempt in range(3):
                try:
                    request = urllib.request.Request(info['url'], headers={'Range': f'bytes={start}-{end}'})
                    with urllib.request.urlopen(request, timeout=60) as response:
                        if response.status != 206 or response.headers.get('Content-Range') != f'bytes {start}-{end}/{total}':
                            raise OSError('Unexpected SNAP byte range response')
                        position = start
                        while block := response.read(min(1024 * 1024, end - position + 1)):
                            view = memoryview(block)
                            while view:
                                written = os.pwrite(descriptor, view, position)
                                if written <= 0:
                                    raise OSError('Cannot write dataset chunk')
                                position += written
                                view = view[written:]
                        if position != end + 1:
                            raise OSError('Truncated SNAP byte range')
                    break
                except (OSError, urllib.error.URLError):
                    if attempt == 2:
                        raise
                    time.sleep(attempt + 1)
            os.fsync(descriptor)
            with lock:
                progress['done'].append(index)
                temporary = state.with_name(state.name + '.tmp')
                temporary.write_text(json.dumps(progress))
                temporary.replace(state)
                completed = progress['prefix'] + sum(progress['ranges'][i][1] - progress['ranges'][i][0] + 1
                                                      for i in progress['done'])
                print(f"{info['name']}: {completed / 1024**2:.0f}/{total / 1024**2:.0f} MiB", flush=True)
        pending = [i for i in range(len(progress['ranges'])) if i not in progress['done']]
        with ThreadPoolExecutor(max_workers=workers) as pool:
            list(pool.map(fetch, pending))
    finally:
        os.close(descriptor)
    # Read to EOF to verify the gzip CRC before publishing the dataset.
    with gzip.open(partial, 'rb') as stream:
        while stream.read(8 * 1024 * 1024):
            pass
    partial.replace(target)
    state.unlink(missing_ok=True)
    print(f'Downloaded and gzip verified: {target}', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dataset', choices=['all', *DATASETS], nargs='?', default='all')
    parser.add_argument('--workers', type=int, default=4, help='Parallel byte ranges per dataset (1-8)')
    parser.add_argument('--directory', type=Path, default=ROOT / 'datasets' / 'snap')
    args = parser.parse_args()
    if not 1 <= args.workers <= 8:
        parser.error('--workers must be between 1 and 8')
    args.directory.mkdir(parents=True, exist_ok=True)
    selected = DATASETS.values() if args.dataset == 'all' else [DATASETS[args.dataset]]
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda info: download(info, args.directory, args.workers), selected))


if __name__ == '__main__':
    try:
        main()
    except (OSError, EOFError, urllib.error.URLError) as error:
        print(f'Download failed: {error}', file=sys.stderr)
        sys.exit(1)
