#!/usr/bin/env python3
"""Reproducible synthetic ablation suite; no external dataset downloads."""
import argparse
import json
from pathlib import Path
import random
import subprocess
import sys


def write_graph(path, labels, arcs):
    path.write_text(f't {len(labels)} {len(arcs)}\n' +
                    ''.join(f'v {u} {label} 0\n' for u, label in enumerate(labels)) +
                    ''.join(f'e {u} {v}\n' for u, v in sorted(arcs)))


def main():
    project = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir', required=True, type=Path)
    parser.add_argument('--repeat', type=int, default=3)
    args = parser.parse_args()
    if args.repeat < 1 or args.output_dir.exists():
        parser.error('repeat must be positive and output directory must not exist')
    args.output_dir.mkdir(parents=True)
    rng = random.Random(20261118)
    arcs = {(u, v) for u in range(48) for v in range(48) if u != v and rng.random() < .08}
    fixtures = {
        'cycle3': ([0]*48, arcs, [0]*3, {(0,1),(1,2),(2,0)}),
        'star5': ([0]+[1]*10, {(0,v) for v in range(1,11)},
                  [0]+[1]*4, {(0,v) for v in range(1,5)}),
        'clique4': ([0]*8, {(u,v) for u in range(8) for v in range(8) if u != v},
                    [0]*4, {(u,v) for u in range(4) for v in range(4) if u != v}),
        'hall_conflict': ([0,1,1,1,2], {(0,1),(0,2),(0,4)},
                          [0,1,1,1], {(0,1),(0,2),(0,3)}),
        'arc_conflict': ([0,1,2,3,3], {(0,1),(0,2),(1,3),(4,2)},
                         [0,1,2], {(0,1),(0,2),(1,2)}),
    }
    index = {'scope': 'synthetic regression/ablation, not SNAP-scale performance', 'cases': []}
    for name, (labels, arcs, qlabels, qarcs) in fixtures.items():
        data = args.output_dir / f'{name}.graph'
        query = args.output_dir / f'{name}-query.graph'
        binary = args.output_dir / f'{name}.tcsr'
        report = args.output_dir / f'{name}.json'
        write_graph(data, labels, arcs); write_graph(query, qlabels, qarcs)
        subprocess.run([str(project / 'build/graph/graph_convert'), str(data), str(binary)], check=True)
        subprocess.run([sys.executable, str(project / 'scripts/benchmark_lazy.py'), str(binary),
                        '--query', str(query), '--threads', '1', '4', '--repeat', str(args.repeat),
                        '--variants', 'baseline', 'forward', 'failure', 'hall', 'arc', 'all',
                        '--schedulers', 'shared', 'steal', '--graph-storages', 'memory', 'mmap',
                        '--output', str(report)], check=True)
        document = json.loads(report.read_text())
        assert document['complete'] and document['match_counts_agree']
        index['cases'].append({'name': name, 'report': report.name, 'runs': len(document['runs']),
                               'matches': document['runs'][0]['matches']})
    (args.output_dir / 'index.json').write_text(json.dumps(index, indent=2) + '\n')
    print(f'Suite complete: {args.output_dir / "index.json"}')


if __name__ == '__main__':
    main()
