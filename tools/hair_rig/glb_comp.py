import sys, os, collections
d0 = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, d0)
from glb_info import load
from glb_verts import read_acc

path, outdir = sys.argv[1], sys.argv[2]
js, b = load(path)
prim = js['meshes'][0]['primitives'][0]
p = prim['attributes']
pos = read_acc(js, b, p['POSITION'])
uv = read_acc(js, b, p['TEXCOORD_0'])
idx = [v[0] for v in read_acc(js, b, prim['indices'])]
print('verts', len(pos), 'tris', len(idx) // 3)

# 位置で溶接した連結成分
key = {}
rep = []
for i, v in enumerate(pos):
    k = (round(v[0], 3), round(v[1], 3), round(v[2], 3))
    rep.append(key.setdefault(k, i))
par = list(range(len(pos)))
def find(x):
    while par[x] != x:
        par[x] = par[par[x]]
        x = par[x]
    return x
for t in range(0, len(idx), 3):
    a, bb, c = (rep[idx[t]], rep[idx[t + 1]], rep[idx[t + 2]])
    ra, rb, rc = find(a), find(bb), find(c)
    par[rb] = ra
    par[find(c)] = find(a)
comp = collections.Counter(find(rep[i]) for i in range(len(pos)))
print('components', len(comp))
for r, c in comp.most_common(12):
    vs = [pos[i] for i in range(len(pos)) if find(rep[i]) == r]
    print(c, 'x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]' % (min(v[0] for v in vs), max(v[0] for v in vs), min(v[1] for v in vs), max(v[1] for v in vs), min(v[2] for v in vs), max(v[2] for v in vs)))

# テクスチャ取り出し
mat = js['materials'][0]
ti = mat['pbrMetallicRoughness']['baseColorTexture']['index']
img = js['images'][js['textures'][ti]['source']]
bv = js['bufferViews'][img['bufferView']]
data = b[bv.get('byteOffset', 0): bv.get('byteOffset', 0) + bv['byteLength']]
ext = 'png' if img.get('mimeType') == 'image/png' else 'jpg'
fn = os.path.join(outdir, 'tex.' + ext)
open(fn, 'wb').write(data)
print('texture', fn, len(data), 'bytes')
