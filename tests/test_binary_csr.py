"""Check binary round trips, original IDs, cache freshness and corrupt-file rejection."""
import gzip
import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

BINARY = Path(sys.argv[1]).resolve()
CONVERTER = Path(sys.argv[2]).resolve()
ROOT = Path(__file__).resolve().parents[1]


def run(command, success=True):
    result = subprocess.run(list(map(str, command)), text=True, capture_output=True, timeout=15)
    assert (result.returncode == 0) == success, (command, result.stdout, result.stderr)
    return result


def match(data, query, output, storage='memory'):
    run([BINARY, '--output-mode', 'matches', '--threads', '1', data, '--query', query, '--output', output,
         '--graph-storage', storage])
    return json.loads(output.read_text())


def main():
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        query = root / 'query.graph'
        query.write_text('t 3 2\nv 0 0 0\nv 1 0 0\nv 2 0 0\ne 0 1\ne 1 2\n')
        payloads = [
            b'# SNAP\n10 9000000000000\n9000000000000 5\n5 10\n5 7\n10 9000000000000\n5 5\n',
            b't 4 4\nv 0 0 0\nv 1 0 0\nv 2 0 0\nv 3 2 0\ne 0 1\ne 1 2\ne 2 0\ne 3 0\n',
            b't 0 0\n',
            b't 2 0\nv 0 0 0\nv 1 1 0\n',
        ]
        for index, payload in enumerate(payloads):
            source = root / f'input-{index}.txt.gz'
            source.write_bytes(gzip.compress(payload))
            cache = root / f'input-{index}.tcsr'
            run([CONVERTER, source, cache])
            assert cache.read_bytes()[:8] == b'TRIFCSR1'
            text = match(source, query, root / f'text-{index}.json')
            binary = match(cache, query, root / f'binary-{index}.json')
            assert sorted(text['matches']) == sorted(binary['matches'])
            for key in ('data_vertices', 'data_arcs', 'query_vertex_ids'):
                assert text[key] == binary[key]
            assert binary['input_format'] == 'binary_csr'
            mapped = match(cache, query, root / f'mapped-{index}.json', 'mmap')
            assert sorted(mapped['matches']) == sorted(binary['matches'])
            assert mapped['graph_storage'] == 'mmap'
            # Refuse clobbering an existing output, including the input itself.
            before = cache.read_bytes()
            run([CONVERTER, source, cache], success=False)
            assert cache.read_bytes() == before
            run([CONVERTER, source, source], success=False)
        good = (root / 'input-0.tcsr').read_bytes()
        corruptions = [good[:-1], good + b'extra', good[:8] + struct.pack('<I', 99) + good[12:]]
        flipped = bytearray(good)
        flipped[-8] ^= 1
        corruptions.append(flipped)
        huge = bytearray(good)
        struct.pack_into('<Q', huge, 16, 2**63)
        corruptions.append(huge)
        for index, payload in enumerate(corruptions):
            path = root / f'corrupt-{index}.tcsr'
            path.write_bytes(payload)
            output = root / f'bad-{index}.json'
            run([BINARY, '--output-mode', 'matches', path, '--query', query, '--output', output], success=False)
            assert not output.exists() and not Path(str(output) + '.part').exists()
            run([BINARY, path, '--query', query, '--output', output, '--graph-storage', 'mmap'], success=False)
            assert not output.exists()
        # Script reuses a fresh cache and regenerates it when the source changes.
        spec = importlib.util.spec_from_file_location('convert_graph', ROOT / 'scripts/convert_graph.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        source = root / 'freshness.txt'
        source.write_text('1 2\n2 3\n')
        target = module.prepare_cache(source, converter=CONVERTER)
        before = target.stat().st_mtime_ns
        assert module.prepare_cache(source, converter=CONVERTER).stat().st_mtime_ns == before
        source.write_text('1 2\n2 3\n3 1\n')
        module.prepare_cache(source, converter=CONVERTER)
        document = match(target, query, root / 'fresh.json')
        assert document['data_arcs'] == 3 and len(document['matches']) == 3
        # Exercise the public wrapper: auto cache, reuse, and explicit text fallback.
        for index, flags in enumerate([[], [], ['--no-binary-cache'], ['--graph-storage', 'mmap']]):
            output = root / f'wrapper-{index}.json'
            run([sys.executable, ROOT / 'run.py', '--output-mode', 'matches', source, '--query', query,
                 '--output', output, *flags])
            document = json.loads(output.read_text())
            assert document['input_format'] == ('snap' if '--no-binary-cache' in flags else 'binary_csr')
            assert document['summary']['complete'] is True
            assert len(document['matches']) == 3

    print('Passed binary CSR round trips, original IDs, corruption and cache freshness checks.')


if __name__ == '__main__':
    main()
