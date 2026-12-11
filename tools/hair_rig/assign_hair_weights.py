"""髪の頂点のウェイトを、髪ボーン(と頭)だけに付け替える。体・袖・肩のボーンの影響は髪の頂点から外す。
使い方: python assign_hair_weights.py <ボーン入りglb> <hair_mask.json> <hair_bones.json> <出力glb>
"""
import sys, os, json, math, struct
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc, CT, NC

TRANS = 6.0   # 根元より上で「頭 → 根元ボーン」へ移るなめらかな区間(高さ)
FORBIDDEN = ('Spine', 'Shoulder', 'Arm', 'Hand', 'Leg', 'Hips', 'Foot', 'Toe')

src, mask_path, bones_path, out_glb = sys.argv[1:5]
js, b = load(src)
b = bytearray(b)
mask = json.load(open(mask_path))['vertex_indices']
meta = json.load(open(bones_path))
cx, cy = meta['params']['center_xy']
NS = meta['params']['sectors']
skin = js['skins'][0]
joints = skin['joints']
nodes = js['nodes']
names = [nodes[j].get('name', '') for j in joints]
head_j = names.index('mixamorig:Head')

prim = js['meshes'][0]['primitives'][0]['attributes']
pos = np.array(read_acc(js, b, prim['POSITION']), dtype=np.float64)
J = np.array(read_acc(js, b, prim['JOINTS_0']), dtype=np.int64)
W = np.array(read_acc(js, b, prim['WEIGHTS_0']), dtype=np.float64)
wacc = js['accessors'][prim['WEIGHTS_0']]
if wacc.get('normalized'):
    W = W / float({5121: 255.0, 5123: 65535.0}[wacc['componentType']])

# 髪束(チェーン)の構成
chains = {}
for bn in meta['bones']:
    chains.setdefault(bn['sector'], []).append(bn)
for s in chains:
    chains[s].sort(key=lambda x: x['level'])
    chains[s] = [(c['joint'], c['mesh_pos'][2]) for c in chains[s]]

def chain_w(s, z):
    """束sの高さzでのボーンごとのウェイト{joint: w}"""
    ch = chains[s]
    z0 = ch[0][1]
    if z >= z0:
        h = min(1.0, (z - z0) / TRANS)
        out = {head_j: h}
        out[ch[0][0]] = out.get(ch[0][0], 0) + (1 - h)
        return out
    for k in range(len(ch) - 1):
        zk, zn = ch[k][1], ch[k + 1][1]
        if zn <= z <= zk:
            f = (zk - z) / (zk - zn) if zk > zn else 0.0
            return {ch[k][0]: 1 - f, ch[k + 1][0]: f}
    return {ch[-1][0]: 1.0}

sec_w = 2 * math.pi / NS
def ang_of(p):
    return math.atan2(p[1] - cy, p[0] - cx)
def sector_of(a):
    return int(((a + math.pi) / (2 * math.pi) * NS)) % NS

def circ_dist(a, b_):
    d = abs(a - b_) % (2 * math.pi)
    return min(d, 2 * math.pi - d)

centers = {s: -math.pi + (s + 0.5) * sec_w for s in chains}

n_chain = n_fallback = n_keep = 0
for i in mask:
    a = ang_of(pos[i]); s = sector_of(a); z = pos[i][2]
    wts = None
    if s in chains:
        d = (a - (-math.pi + (s + 0.5) * sec_w))
        d = (d + math.pi) % (2 * math.pi) - math.pi      # 束の中心からのずれ
        t = min(0.5, abs(d) / sec_w)                      # 0〜0.5: 隣の束へのブレンド量
        nb = (s + (1 if d > 0 else -1)) % NS
        wts = {}
        for jn, w in chain_w(s, z).items():
            wts[jn] = wts.get(jn, 0) + w * (1 - (t if nb in chains else 0))
        if nb in chains:
            for jn, w in chain_w(nb, z).items():
                wts[jn] = wts.get(jn, 0) + w * t
        n_chain += 1
    else:
        # 束の無い方位: 元のウェイトに体のボーンが含まれる場合だけ最寄りの束へ寄せる
        bad = any(W[i][k] > 1e-6 and any(f in names[J[i][k]] for f in FORBIDDEN) for k in range(4))
        if bad:
            near = min(chains, key=lambda c: circ_dist(a, centers[c]))
            wts = chain_w(near, z)
            n_fallback += 1
        else:
            n_keep += 1
    if wts is None:
        continue
    top = sorted(wts.items(), key=lambda kv: -kv[1])[:4]
    tot = sum(w for _, w in top)
    J[i] = [0, 0, 0, 0]; W[i] = [0, 0, 0, 0]
    for k, (jn, w) in enumerate(top):
        J[i][k] = jn; W[i][k] = w / tot
print('hair verts: chain-weighted', n_chain, 'fallback', n_fallback, 'kept original', n_keep)

# 同じaccessorの位置へ書き戻す
def write_acc(idx, arr, normalized_scale=None):
    a = js['accessors'][idx]
    bv = js['bufferViews'][a['bufferView']]
    fmt, sz = CT[a['componentType']]
    n = NC[a['type']]
    stride = bv.get('byteStride') or sz * n
    base = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    for i in range(a['count']):
        vals = arr[i]
        if normalized_scale:
            q = [int(round(v * normalized_scale)) for v in vals]
            q[int(np.argmax(q))] += int(normalized_scale) - sum(q)   # 合計を厳密に1へ
            vals = q
        struct.pack_into('<' + fmt * n, b, base + i * stride, *[int(v) if fmt != 'f' else float(v) for v in vals])

write_acc(prim['JOINTS_0'], J)
if wacc.get('normalized'):
    write_acc(prim['WEIGHTS_0'], W, {5121: 255, 5123: 65535}[wacc['componentType']])
else:
    write_acc(prim['WEIGHTS_0'], W)

jb = json.dumps(js, separators=(',', ':')).encode('utf8')
jb += b' ' * ((-len(jb)) % 4)
bb = bytes(b)
total = 12 + 8 + len(jb) + 8 + len(bb)
with open(out_glb, 'wb') as f:
    f.write(struct.pack('<4sII', b'glTF', 2, total))
    f.write(struct.pack('<I4s', len(jb), b'JSON') + jb)
    f.write(struct.pack('<I4s', len(bb), b'BIN\x00') + bb)
print('wrote', out_glb, os.path.getsize(out_glb), 'bytes; JOINTS type', js['accessors'][prim['JOINTS_0']]['componentType'], 'WEIGHTS type', wacc['componentType'], 'normalized', wacc.get('normalized'))
