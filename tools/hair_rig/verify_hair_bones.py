"""出力glbの検証: 全ジョイントでバインド時のスキニング行列が単位行列になるか、ボーン位置がメッシュ空間で意図通りか。
使い方: python verify_hair_bones.py <hair_bones.glb> <hair_bones.json> [画像出力先.png]
"""
import sys, os, json
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

js, b = load(sys.argv[1])
meta = json.load(open(sys.argv[2]))
nodes = js['nodes']
skin = js['skins'][0]
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}

def local(n):
    m = np.eye(4)
    if 'matrix' in n:
        return np.array(n['matrix']).reshape(4, 4).T
    q = n.get('rotation', [0, 0, 0, 1]); x, y, z, w = q
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    s = np.array(n.get('scale', [1, 1, 1]))
    m[:3, :3] = r * s
    m[:3, 3] = n.get('translation', [0, 0, 0])
    return m

cache = {}
def world(i):
    if i not in cache:
        cache[i] = (world(parent[i]) if i in parent else np.eye(4)) @ local(nodes[i])
    return cache[i]

mesh_node = next(i for i, n in enumerate(nodes) if 'mesh' in n)
Wm_inv = np.linalg.inv(world(mesh_node))
ibm = np.array(read_acc(js, b, skin['inverseBindMatrices']), dtype=np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
joints = skin['joints']
print('joints', len(joints), 'ibm', len(ibm))
# このglbはバインド時のスキニング行列が単位行列ではなく全ジョイント共通の回転(Armatureの90度)になる流儀。
# 元のジョイント(65個)と同じ行列になっていれば、元と同じ扱いで正しく動く。
head_k = next(k for k, j in enumerate(joints) if nodes[j].get('name') == 'mixamorig:Head')
E = lambda k: Wm_inv @ world(joints[k]) @ ibm[k]
E_ref = E(head_k)
err_old = max(np.abs(E(k) - E_ref).max() for k in range(65))
err_new = max(np.abs(E(k) - E_ref).max() for k in range(65, len(joints)))
print('bind skin-matrix deviation from Head: original %.2e, hair %.2e' % (err_old, err_new))

# ボーンのメッシュ空間位置 = inverse(IBM)の平行移動 が意図位置と一致するか
dev = 0.0
for bn in meta['bones']:
    k = bn['joint']
    Pm = np.linalg.inv(ibm[k])[:3, 3]
    dev = max(dev, np.abs(Pm - np.array(bn['mesh_pos'])).max())
print('bone position deviation (mesh space): %.2e' % dev)

# 親子関係チェック: 根元の親はHead、2本目以降の親は同じ束の1つ前
by_node = {bn['node']: bn for bn in meta['bones']}
ok = True
for bn in meta['bones']:
    p = parent[bn['node']]
    if bn['level'] == 0:
        ok &= nodes[p].get('name') == 'mixamorig:Head'
    else:
        ok &= (p in by_node and by_node[p]['sector'] == bn['sector'] and by_node[p]['level'] == bn['level'] - 1)
print('hierarchy ok:', ok, '/ chains', len({bn['sector'] for bn in meta['bones']}))

if len(sys.argv) > 3:
    from PIL import Image, ImageDraw
    mask = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'hair_mask.json')))['vertex_indices']
    pos = np.array(read_acc(js, b, js['meshes'][0]['primitives'][0]['attributes']['POSITION']))
    S, Z0, Z1 = 14.0, 60.0, 100.0
    w, h = int(30 * S) * 1, int((Z1 - Z0) * S) + 20
    out = Image.new('RGB', (w * 2 + int(10 * S) * 2, h), (40, 40, 40))
    dr = ImageDraw.Draw(out)
    for panel, (ax, off) in enumerate([(0, 0), (1, w + int(10 * S))]):
        for i in mask:
            a, z = pos[i][ax], pos[i][2]
            dr.rectangle([off + w / 2 + a * S, h - 10 - (z - Z0) * S, off + w / 2 + a * S + 1, h - 10 - (z - Z0) * S + 1], fill=(120, 120, 160))
        for bn in meta['bones']:
            a, z = bn['mesh_pos'][ax], bn['mesh_pos'][2]
            dr.ellipse([off + w / 2 + a * S - 3, h - 10 - (z - Z0) * S - 3, off + w / 2 + a * S + 3, h - 10 - (z - Z0) * S + 3], fill=(255, 80, 80) if bn['level'] else (80, 255, 80))
        # 束ごとの線
    for sct in {bn['sector'] for bn in meta['bones']}:
        ch = sorted([bn for bn in meta['bones'] if bn['sector'] == sct], key=lambda x: x['level'])
        for panel, (ax, off) in enumerate([(0, 0), (1, w + int(10 * S))]):
            pts = [(off + w / 2 + c['mesh_pos'][ax] * S, h - 10 - (c['mesh_pos'][2] - Z0) * S) for c in ch]
            dr.line(pts, fill=(255, 200, 0), width=1)
    out.save(sys.argv[3])
    print('saved', sys.argv[3])
