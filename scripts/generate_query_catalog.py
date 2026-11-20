#!/usr/bin/env python3
"""Generate 30 connected, pairwise nonisomorphic directed queries (3/4/6 vertices)."""
import argparse
import html
import itertools
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def path(n):
    return [(u, u + 1) for u in range(n - 1)]


def cycle(n):
    return path(n) + [(n - 1, 0)]


def reciprocal(arcs):
    return sorted(set(arcs) | {(v, u) for u, v in arcs})


def patterns():
    # name, Vietnamese description, arcs, drawing layout
    return {
        3: [
            ('path', 'Đường đi một chiều', path(3), 'path'),
            ('star_out', 'Sao tỏa ra: một nguồn, hai đích', [(0,1),(0,2)], 'star'),
            ('star_in', 'Sao hội tụ: hai nguồn, một đích', [(1,0),(2,0)], 'star'),
            ('cycle', 'Tam giác tuần hoàn', cycle(3), 'ring'),
            ('feed_forward', 'Tam giác truyền xuôi', [(0,1),(1,2),(0,2)], 'ring'),
            ('reciprocal_path', 'Đường đi với hai cặp cạnh hai chiều', reciprocal(path(3)), 'path'),
            ('mutual_tail_out', 'Cặp hai chiều có đuôi đi ra', [(0,1),(1,0),(1,2)], 'path'),
            ('mutual_tail_in', 'Cặp hai chiều có đuôi đi vào', [(0,1),(1,0),(2,1)], 'path'),
            ('cycle_mutual', 'Tam giác tuần hoàn có một cạnh hai chiều', cycle(3)+[(1,0)], 'ring'),
            ('clique_mutual', 'Tam giác đầy đủ hai chiều', reciprocal(cycle(3)), 'ring'),
        ],
        4: [
            ('path', 'Đường đi bốn đỉnh', path(4), 'path'),
            ('star_out', 'Sao ba cánh tỏa ra', [(0,v) for v in range(1,4)], 'star'),
            ('star_in', 'Sao ba cánh hội tụ', [(v,0) for v in range(1,4)], 'star'),
            ('cycle', 'Hình vuông tuần hoàn', cycle(4), 'ring'),
            ('diamond', 'Hình thoi: hai nhánh cùng nguồn và đích', [(0,1),(0,3),(1,2),(3,2)], 'ring'),
            ('tailed_triangle', 'Tam giác có đuôi', cycle(3)+[(2,3)], 'tail'),
            ('square_diagonal', 'Hình vuông có đường chéo', cycle(4)+[(0,2)], 'ring'),
            ('clique_forward', 'Bốn đỉnh đầy đủ, các cạnh hướng từ ID nhỏ đến lớn', [(u,v) for u in range(4) for v in range(u+1,4)], 'ring'),
            ('cycle_mutual', 'Hình vuông với bốn cạnh hai chiều', reciprocal(cycle(4)), 'ring'),
            ('star_mixed', 'Sao hỗn hợp: một cạnh vào, hai cạnh ra', [(1,0),(0,2),(0,3)], 'star'),
        ],
        6: [
            ('path', 'Đường đi sáu đỉnh', path(6), 'path'),
            ('star_out', 'Sao năm cánh tỏa ra', [(0,v) for v in range(1,6)], 'star'),
            ('cycle', 'Lục giác tuần hoàn', cycle(6), 'ring'),
            ('cycle_chord', 'Lục giác có dây cung', cycle(6)+[(0,3)], 'ring'),
            ('branched_tree', 'Cây phân nhánh hai tầng', [(0,1),(0,2),(1,3),(1,4),(2,5)], 'tree'),
            ('double_star', 'Hai tâm sao nối nhau', [(0,1),(0,2),(0,3),(1,4),(1,5)], 'double_star'),
            ('triangle_tail', 'Tam giác nối với đuôi ba cạnh', cycle(3)+[(2,3),(3,4),(4,5)], 'tail'),
            ('two_triangles', 'Hai tam giác nối bằng một cạnh cầu', cycle(3)+[(3,4),(4,5),(5,3),(2,3)], 'two_triangles'),
            ('ladder', 'Hình thang hai hàng, ba bậc', [(0,1),(1,2),(3,4),(4,5),(0,3),(1,4),(2,5)], 'ladder'),
            ('bipartite', 'Hai phía K3,3: ba nguồn nối tới ba đích', [(u,v) for u in range(3) for v in range(3,6)], 'ladder'),
        ],
    }


def canonical(n, arcs):
    """Exact directed isomorphism certificate; n <= 6 (at most 720 permutations)."""
    return min(tuple(sorted((p[u], p[v]) for u, v in arcs))
               for p in itertools.permutations(range(n)))


def validate(catalog):
    for n, entries in catalog.items():
        seen = set()
        if len(entries) != 10:
            raise ValueError('Each size must have ten queries')
        for name, _, arcs, _ in entries:
            if len(arcs) != len(set(arcs)) or any(u == v or not (0 <= u < n and 0 <= v < n) for u,v in arcs):
                raise ValueError(f'Invalid arcs: {n}/{name}')
            reached = {0}
            while True:
                expanded = reached | {v for u,v in arcs if u in reached} | {u for u,v in arcs if v in reached}
                if expanded == reached:
                    break
                reached = expanded
            if len(reached) != n:
                raise ValueError(f'Disconnected query: {n}/{name}')
            code = canonical(n, arcs)
            if code in seen:
                raise ValueError(f'Isomorphic duplicate: {n}/{name}')
            seen.add(code)


def positions(n, layout):
    if layout == 'path':
        return [(35 + i * 210 / (n-1), 83) for i in range(n)]
    if layout == 'star':
        return [(140,83)] + [(140+78*math.cos(-math.pi/2+i*2*math.pi/(n-1)),
                              83+59*math.sin(-math.pi/2+i*2*math.pi/(n-1))) for i in range(n-1)]
    if layout == 'ladder':
        return [(45+95*(i%3), 38+88*(i//3)) for i in range(6)]
    if layout == 'tree':
        return [(140,25),(85,75),(215,75),(40,130),(115,130),(215,130)]
    if layout == 'double_star':
        return [(95,83),(185,83),(40,30),(40,135),(240,30),(240,135)]
    if layout == 'two_triangles':
        return [(30,35),(30,125),(105,80),(175,80),(250,35),(250,125)]
    if layout == 'tail':
        return [(35,35),(35,125),(110,80)] + [(110+(i-2)*135/(n-3),80) for i in range(3,n)]
    return [(140+85*math.cos(-math.pi/2+i*2*math.pi/n),83+62*math.sin(-math.pi/2+i*2*math.pi/n)) for i in range(n)]


def gallery(n, entries):
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="900" height="1120" viewBox="0 0 900 1120">',
           '<defs><marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto"><path d="M0 0L10 5L0 10Z" fill="#526582"/></marker></defs>',
           '<rect width="900" height="1120" fill="#f3f6fb"/>',
           f'<text x="24" y="32" font-family="sans-serif" font-size="21" font-weight="bold">{n} vertices · 10 directed patterns · label 0</text>']
    for index, (name, _, arcs, layout) in enumerate(entries):
        x, y = 10+(index%3)*300, 50+(index//3)*265
        svg.append(f'<g transform="translate({x},{y})"><rect width="280" height="245" rx="12" fill="white" stroke="#dce3ef"/>')
        svg.append(f'<text x="12" y="24" font-family="sans-serif" font-size="14" font-weight="bold">{index+1:02d} {html.escape(name)}</text>')
        svg.append('<g transform="translate(0,40)">')
        coords = positions(n,layout)
        for u,v in sorted(arcs):
            ax,ay = coords[u]; bx,by = coords[v]
            length = math.hypot(bx-ax,by-ay)
            dx,dy = (bx-ax)/length,(by-ay)/length
            start = (ax+13*dx,ay+13*dy); end = (bx-15*dx,by-15*dy)
            if (v,u) in arcs:
                cx,cy = (ax+bx)/2-14*dy,(ay+by)/2+14*dx
                d = f'M{start[0]},{start[1]} Q{cx},{cy} {end[0]},{end[1]}'
            else:
                d = f'M{start[0]},{start[1]} L{end[0]},{end[1]}'
            svg.append(f'<path d="{d}" fill="none" stroke="#526582" stroke-width="1.8" marker-end="url(#arrow)"/>')
        for u,(cx,cy) in enumerate(coords):
            svg.append(f'<circle cx="{cx}" cy="{cy}" r="11" fill="#2765d4"/><text x="{cx}" y="{cy+4}" text-anchor="middle" font-family="sans-serif" font-size="11" fill="white">{u}</text>')
        svg.append(f'</g><text x="12" y="227" font-family="sans-serif" font-size="12" fill="#526582">{n} vertices / {len(arcs)} arcs</text></g>')
    svg.append('</svg>')
    return '\n'.join(svg)+'\n'


def generate(destination):
    catalog = patterns()
    validate(catalog)
    destination.mkdir(parents=True,exist_ok=True)
    manifest = {'directed': True, 'induced': False, 'vertex_label': 0, 'patterns': []}
    readme = ['# Bộ 30 mẫu query: 3, 4 và 6 đỉnh', '',
              'Mỗi cỡ có 10 mẫu liên thông yếu, không trùng nhau khi đổi tên đỉnh và giữ hướng cạnh.',
              'Tất cả đỉnh có nhãn 0 để dùng với dữ liệu SNAP hiện tại; không có self-loop.', '',
              '**Riêng 3 đỉnh chỉ có 2 hình liên thông vô hướng** (đường đi/sao hai cánh và tam giác).',
              'Mười mẫu cỡ 3 khác nhau về hướng cạnh hoặc số cặp hai chiều, không phải mười hình vô hướng.', '',
              'Matcher tìm ánh xạ injective, **non-induced**: dữ liệu được phép có thêm cạnh.',
              'Vì vậy một vị trí trong đồ thị lớn có thể khớp nhiều mẫu; số ánh xạ cũng có thể đếm',
              'cùng một tập đỉnh nhiều lần do đối xứng. Chu trình là các đỉnh rời nối thành vòng;',
              'không có khái niệm đường tròn hình học riêng trong dữ liệu graph.', '']
    for n, entries in catalog.items():
        folder = destination / str(n)
        folder.mkdir(exist_ok=True)
        readme += [f'## {n} đỉnh', '', f'![10 mẫu {n} đỉnh]({n}/gallery.svg)', '',
                   '| Tệp query | Dạng | Cạnh có hướng |', '|---|---|---:|']
        for name, description, arcs, _ in entries:
            filename = f'{n}/{name}.graph'
            degree = [len({b for a,b in arcs if a == u} | {a for a,b in arcs if b == u}) for u in range(n)]
            payload = f't {n} {len(arcs)}\n' + ''.join(f'v {u} 0 {degree[u]}\n' for u in range(n)) + ''.join(f'e {u} {v}\n' for u,v in sorted(arcs))
            (destination / filename).write_text(payload,encoding='utf-8')
            readme.append(f'| [{name}]({filename}) | {description} | {len(arcs)} |')
            manifest['patterns'].append({'id': f'{n}/{name}', 'vertices': n, 'arcs': len(arcs), 'file': filename, 'description': description})
        (folder/'gallery.svg').write_text(gallery(n,entries),encoding='utf-8')
        readme.append('')
    readme += [
        '## Chạy một mẫu trên đồ thị lớn', '',
        'Từ thư mục gốc repo, ví dụ chạy lục giác đến khi tìm hết:', '',
        '```sh',
        'python3 run.py datasets/snap/soc-pokec-relationships.txt.gz.tcsr \\',
        '  --query datasets/queries/motifs/6/cycle.graph --all --heap-limit-mb 0',
        '```', '',
        'Chạy xong một mẫu rồi đổi đường dẫn `--query` để chạy mẫu tiếp theo.',
        'Mỗi lượt tạo CSV riêng trong `results/`; `completed` xác nhận đã tìm hết.',
        'Lệnh trên không giới hạn thời gian hoặc số ánh xạ và không đặt thêm giới hạn heap.',
        'Có thể thay data bằng LiveJournal1. Thêm `--output-mode matches` để xuất JSON ánh xạ.', '',
        'Tái tạo catalogue bằng:', '',
        '```sh', 'python3 scripts/generate_query_catalog.py', '```',
    ]
    (destination/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    (destination/'README.md').write_text('\n'.join(readme)+'\n',encoding='utf-8')
    print(f'Generated and validated 30 queries: {destination}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output-dir',type=Path,default=ROOT/'datasets/queries/motifs')
    args = parser.parse_args()
    generate(args.output_dir)


if __name__ == '__main__':
    main()
