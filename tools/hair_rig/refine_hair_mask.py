"""髪マスクの取りこぼし補正。色判定で漏れた髪の頂点(影で暗い毛先など)を足す。
 A) 背中より後ろ(y>BACK_Y)にあり、z>=Z_MIN の頂点は髪(体より外にあるのは髪だけ)
 B) メッシュ上の隣接頂点の多くが髪なら髪(最大3回繰り返す)
使い方: python refine_hair_mask.py <glb> <hair_mask.json(入力)> <出力 hair_mask.json> [確認画像.png]
"""
import sys, os, json
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

BACK_Y, Z_MIN, X_MAX, RATIO = 6.0, 66.0, 12.0, 0.6
glb, mask_in, mask_out = sys.argv[1:4]
js, b = load(glb)
prim = js['meshes'][0]['primitives'][0]
pos = np.array(read_acc(js, b, prim['attributes']['POSITION']), dtype=np.float64)
idx = np.array([v[0] for v in read_acc(js, b, prim['indices'])]).reshape(-1, 3)
orig = set(json.load(open(mask_in))['vertex_indices'])

# 位置で溶接した隣接関係
key = {}
rep = np.array([key.setdefault(tuple(np.round(v, 3)), i) for i, v in enumerate(pos)])
members = {}
for i, r in enumerate(rep):
    members.setdefault(int(r), []).append(i)
nb = {}
for t in idx:
    r = [int(rep[x]) for x in t]
    for p in range(3):
        nb.setdefault(r[p], set()).update(r[q] for q in range(3) if q != p)

region = lambda i: pos[i][2] >= Z_MIN and abs(pos[i][0]) <= X_MAX
cur = set(orig)
addA = {i for i in range(len(pos)) if i not in cur and region(i) and pos[i][1] > BACK_Y}
cur |= addA
print('rule A added', len(addA))
for it in range(3):
    inmask_rep = {r for r in members if all(m in cur for m in members[r])}
    add = set()
    for r, ns in nb.items():
        if all(m in cur for m in members[r]) or not ns:
            continue
        frac = sum(1 for n in ns if n in inmask_rep) / len(ns)
        if frac >= RATIO and all(region(m) for m in members[r]):
            add.update(members[r])
    print('rule B iter', it, 'added', len(add))
    if not add:
        break
    cur |= add
added = sorted(cur - orig)
print('total hair verts', len(cur), '(was %d, +%d)' % (len(orig), len(added)))
a = pos[added]
if len(a):
    print('added bbox x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]' % (a[:, 0].min(), a[:, 0].max(), a[:, 1].min(), a[:, 1].max(), a[:, 2].min(), a[:, 2].max()))
json.dump({'source': os.path.basename(glb), 'rule': 'color & z>=60 & |x|<=12 (v1) + refine: y>%.0f or neighbor ratio>=%.1f' % (BACK_Y, RATIO),
           'count': len(cur), 'vertex_indices': sorted(int(i) for i in cur)}, open(mask_out, 'w'))

if len(sys.argv) > 4:
    from PIL import Image, ImageDraw
    S, Z0, Z1 = 14.0, 60.0, 100.0
    w, h = int(30 * S), int((Z1 - Z0) * S) + 20
    out = Image.new('RGB', (w * 2 + 20, h), (40, 40, 40)); dr = ImageDraw.Draw(out)
    allm = set(cur)
    for ax, off in [(0, 0), (1, w + 20)]:
        for i in range(len(pos)):
            if pos[i][2] < Z0: continue
            col = (255, 80, 80) if i in added else ((120, 120, 200) if i in orig else (90, 90, 90))
            X = off + w / 2 + pos[i][ax] * S; Y = h - 10 - (pos[i][2] - Z0) * S
            dr.rectangle([X, Y, X + 1, Y + 1], fill=col)
    out.save(sys.argv[4])
