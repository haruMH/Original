"""glbのノード情報を、エンジンの読み込み(Z反転)と同じ変換で書き出す(hair_sway_test の実データ確認用)。
使い方: python dump_nodes.py <glb> <出力.txt>
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
js, b = load(sys.argv[1])
nodes = js['nodes']
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
mesh_node = next(i for i, n in enumerate(nodes) if 'skin' in n and 'mesh' in n)
# 親が先の並び
order, done = [], set()
while len(order) < len(nodes):
    for i in range(len(nodes)):
        if i not in done and (i not in parent or parent[i] in done):
            done.add(i); order.append(i)
with open(sys.argv[2], 'w') as f:
    f.write('%d %d\n' % (len(nodes), mesh_node))
    f.write(' '.join(map(str, order)) + '\n')
    for i, n in enumerate(nodes):
        t = n.get('translation', [0, 0, 0]); r = n.get('rotation', [0, 0, 0, 1]); s = n.get('scale', [1, 1, 1])
        f.write('%s %d %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n' % (
            n.get('name', 'node%d' % i).replace(' ', '_'), parent.get(i, -1), t[0], t[1], -t[2], -r[0], -r[1], r[2], r[3], s[0], s[1], s[2]))
print('nodes', len(nodes), 'mesh node', mesh_node)
