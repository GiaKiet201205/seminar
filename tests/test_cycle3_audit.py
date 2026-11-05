"""Cross-check the independent auditor against brute-force ordered triples."""
import gzip
import itertools
import json
from pathlib import Path
import subprocess
import sys
import tempfile

AUDITOR, CONVERTER = map(lambda arg: Path(arg).resolve(), sys.argv[1:3])


def main():
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        cases = [
            [(1, 2), (2, 3), (3, 1)],
            [(u, v) for u in range(6) for v in range(6)] + [(1, 2), (1, 2), (0, 0)],
            [(1, 1), (1, 2), (2, 2), (3, 4), (4, 5)],
            [(10, 20), (20, 30), (30, 10), (10, 30), (30, 20), (20, 10)],
        ]
        for index, arcs in enumerate(cases):
            source = root / f'input-{index}.txt.gz'
            source.write_bytes(gzip.compress(('\n# SNAP\n' + ''.join(f'{a} {b}\n' for a, b in arcs)).encode()))
            cache = root / f'input-{index}.tcsr'
            subprocess.run([str(CONVERTER), str(source), str(cache)], check=True, capture_output=True)
            for size in (3, 100000):
                sub, report = root / 'sub.txt', root / 'audit.json'
                subprocess.run([str(AUDITOR), str(source), str(cache), str(sub), str(report), str(size)],
                               check=True, capture_output=True)
                actual = json.loads(report.read_text())
                unique = set(arcs)
                vertices = sorted(set(itertools.chain.from_iterable(arcs)))
                selected = vertices[:size]
                def brute(vs):
                    return sum((a, b) in unique and (b, c) in unique and (c, a) in unique
                               for a, b, c in itertools.permutations(vs, 3))
                assert actual['full_independent_mappings'] == brute(vertices)
                assert actual['subgraph_independent_mappings'] == brute(selected)
                assert actual['raw_duplicate_edges'] == len(arcs) - len(unique)
                assert actual['raw_self_loops'] == sum(a == b for a, b in arcs)
                assert actual['tcsr_self_loops'] == sum(a == b for a, b in unique)
                assert actual['tcsr_duplicate_edges'] == 0
                assert actual['tcsr_edges_equal_snap_unique_edges'] is True
                assert {tuple(map(int, line.split())) for line in sub.read_text().splitlines()} == {
                    (a, b) for a, b in unique if a in selected and b in selected}
        # A structurally valid cache for a different input must fail exact comparison.
        wrong = subprocess.run([str(AUDITOR), str(root/'input-0.txt.gz'), str(root/'input-1.tcsr'),
                                str(root/'bad-sub.txt'), str(root/'bad.json'), '3'], capture_output=True)
        assert wrong.returncode != 0
        # Same count can hide both duplicates and omissions. The exact audit must reject it.
        valid, duplicate = root/'valid.json', root/'duplicate.json'
        def mapping_json(rows):
            return '{\n"query_vertex_ids": [0,1,2],\n"matches": [\n' + ',\n'.join(
                ' [' + ','.join(map(str, row)) + ']' for row in rows) + '\n],\n"summary": {}\n}\n'
        valid.write_text(mapping_json([(1,2,3), (2,3,1), (3,1,2)]))
        duplicate.write_text(mapping_json([(1,2,3)] * 3))
        command = [str(AUDITOR), str(root/'input-0.txt.gz'), str(root/'input-0.tcsr'),
                   str(root/'full-sub.txt'), str(root/'full.json'), '3']
        subprocess.run([*command, str(valid), str(valid)], check=True, capture_output=True)
        assert json.loads((root/'full.json').read_text())[
            'full_mapping_sets_equal_independent_oracle_1_and_4_threads'] is True
        assert subprocess.run([*command, str(duplicate), str(valid)], capture_output=True).returncode != 0
    print('Passed independent audit vs brute force, rotations, two orientations, loops, duplicate arcs and mismatched cache.')


if __name__ == '__main__':
    main()
