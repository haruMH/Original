"""髪入りモデルを、既存のプレイヤーモデル(witch_girl.glb 等)と同じ規約に直す: Y上・身長1.0・Armatureに回転なし。
元は Z上・身長100・Armatureが90度回転で、このエンジンの身長計算や姿勢制御が前提とする形と違うため。
 - 頂点: (x, y, z) -> (x, z, -y) * SCALE  (法線は回転のみ)
 - ノードの移動量とアニメーションの移動チャンネル: * SCALE、Armatureの回転は削除
 - 逆バインド行列: ノードのバインド姿勢から作り直す(バインド時のスキニング行列が単位行列になる)
使い方: python normalize_glb.py <入力.glb> <出力.glb>
"""
import sys, os, json, struct
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc, CT, NC

SCALE = 0.01
src, dst = sys.argv[1:3]
js, b = load(src)
b = bytearray(b)

def acc_info(idx):
    a = js['accessors'][idx]
    bv = js['bufferViews'][a['bufferView']]
    fmt, sz = CT[a['componentType']]
    n = NC[a['type']]
    stride = bv.get('byteStride') or sz * n
    return a, fmt, n, bv.get('byteOffset', 0) + a.get('byteOffset', 0), stride

def write_acc(idx, rows):
    a, fmt, n, base, stride = acc_info(idx)
    for i, r in enumerate(rows):
        struct.pack_into('<' + fmt * n, b, base + i * stride, *[float(x) for x in r])

# 頂点
prim = js['meshes'][0]['primitives'][0]['attributes']
pos = np.array(read_acc(js, b, prim['POSITION']), dtype=np.float64)
nrm = np.array(read_acc(js, b, prim['NORMAL']), dtype=np.float64)
pos2 = np.stack([pos[:, 0], pos[:, 2], -pos[:, 1]], 1) * SCALE
nrm2 = np.stack([nrm[:, 0], nrm[:, 2], -nrm[:, 1]], 1)
write_acc(prim['POSITION'], pos2)
write_acc(prim['NORMAL'], nrm2)
pa = js['accessors'][prim['POSITION']]
pa['min'] = [float(x) for x in pos2.min(0)]; pa['max'] = [float(x) for x in pos2.max(0)]
print('height', pos2[:, 1].min(), pos2[:, 1].max())

# ノード
nodes = js['nodes']
for n in nodes:
    if 'translation' in n:
        n['translation'] = [x * SCALE for x in n['translation']]
    if n.get('name') == 'Armature':
        n.pop('rotation', None)

# アニメーション
# 一部のクリップ(idle など)は Hips が Z上の親フレーム(Armatureの90度回転込み)前提で作られており、そのままだと寝た姿勢になる。
# Hips の移動が Z 軸方向に大きいクリップだけ、Hips の移動と回転に Armature の回転(X軸90度)を掛けて Y上に直す。
def qmul(a, b):
    x1, y1, z1, w1 = a.T; x2, y2, z2, w2 = b.T
    return np.stack([w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2, w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
                     w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2, w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2], 1)
QA = np.array([np.sqrt(0.5), 0.0, 0.0, np.sqrt(0.5)])
nodes_by_name = {n.get('name'): i for i, n in enumerate(nodes)}
hips = nodes_by_name['mixamorig:Hips']
done = set(); fixed = []
for an in js['animations']:
    zup = False
    for c in an['channels']:
        if c['target']['node'] == hips and c['target']['path'] == 'translation':
            t0 = read_acc(js, b, an['samplers'][c['sampler']]['output'])[0]
            zup = abs(t0[2]) > abs(t0[1])
    if zup: fixed.append(an['name'])
    for c in an['channels']:
        path = c['target']['path']
        if path not in ('translation', 'rotation'):
            continue
        oi = an['samplers'][c['sampler']]['output']
        if oi in done:
            continue
        done.add(oi)
        rows = np.array(read_acc(js, b, oi), dtype=np.float64)
        if zup and c['target']['node'] == hips:
            if path == 'translation':
                rows = np.stack([rows[:, 0], -rows[:, 2], rows[:, 1]], 1)
            else:
                rows = qmul(np.tile(QA, (len(rows), 1)), rows)
        if path == 'translation':
            rows = rows * SCALE
        write_acc(oi, rows)
        a = js['accessors'][oi]
        if 'min' in a: a['min'] = [float(x) for x in rows.min(0)]; a['max'] = [float(x) for x in rows.max(0)]
print('animation outputs processed:', len(done), '| Hips converted from Z-up in clips:', fixed)

# 各クリップの向き(yaw)をそろえる: クリップごとに Hips のyawが違う(最大50度)ので、フレーム0の肩のラインが基準モデル(witch_girl.glb)と同じ向きになるよう Hips を Y軸まわりに回す
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
def local(n):
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4); m[:3, :3] = r * np.array(n.get('scale', [1, 1, 1])); m[:3, 3] = n.get('translation', [0, 0, 0])
    return m
def _local_from(n, ov):
    return local({**n, **ov})
def shoulder_yaw(over):
    cache2 = {}
    def w2(i):
        if i not in cache2:
            ov = over.get(i, {})
            cache2[i] = (w2(parent[i]) if i in parent else np.eye(4)) @ _local_from(nodes[i], ov)
        return cache2[i]
    ls = w2(nodes_by_name['mixamorig:LeftShoulder'])[:3, 3]; rs = w2(nodes_by_name['mixamorig:RightShoulder'])[:3, 3]
    v = np.cross([0, 1, 0], ls - rs)
    return float(np.degrees(np.arctan2(v[0], v[2])))
def ry_quat(deg):
    h = np.radians(deg) / 2
    return np.array([0.0, np.sin(h), 0.0, np.cos(h)])
TARGET_YAW = 180.0
yaw_report = {}
for an in js['animations']:
    outs = {}
    for c in an['channels']:
        outs[(c['target']['node'], c['target']['path'])] = (an['samplers'][c['sampler']]['output'], np.array(read_acc(js, b, an['samplers'][c['sampler']]['output']), dtype=np.float64))
    over0 = {}
    for (nd, path), (oi, rows) in outs.items():
        over0.setdefault(nd, {})[{'translation': 'translation', 'rotation': 'rotation', 'scale': 'scale'}[path]] = list(rows[0])
    y0 = shoulder_yaw(over0)
    delta = (TARGET_YAW - y0 + 180.0) % 360.0 - 180.0
    best = None
    for d in (delta, -delta):          # 回す向きの符号は検算して決める
        qy = ry_quat(d)
        ov = {k: dict(v) for k, v in over0.items()}
        ov[hips]['rotation'] = list(qmul(qy[None, :], np.array([ov[hips]['rotation']]))[0])
        t = np.array(ov[hips]['translation']); c_, s_ = np.cos(np.radians(d)), np.sin(np.radians(d))
        ov[hips]['translation'] = [t[0] * c_ + t[2] * s_, t[1], -t[0] * s_ + t[2] * c_]
        err = abs((shoulder_yaw(ov) - TARGET_YAW + 180.0) % 360.0 - 180.0)
        if best is None or err < best[0]:
            best = (err, d)
    err, d = best
    qy = ry_quat(d); c_, s_ = np.cos(np.radians(d)), np.sin(np.radians(d))
    for (nd, path), (oi, rows) in outs.items():
        if nd != hips:
            continue
        if path == 'rotation':
            rows = qmul(np.tile(qy, (len(rows), 1)), rows)
        elif path == 'translation':
            rows = np.stack([rows[:, 0] * c_ + rows[:, 2] * s_, rows[:, 1], -rows[:, 0] * s_ + rows[:, 2] * c_], 1)
        else:
            continue
        write_acc(oi, rows)
        a = js['accessors'][oi]
        if 'min' in a: a['min'] = [float(x) for x in rows.min(0)]; a['max'] = [float(x) for x in rows.max(0)]
    yaw_report[an['name']] = (round(y0, 1), round(d, 1), round(err, 2))
print('clip yaw (before, rotated by, residual error):', yaw_report)

# 逆バインド行列
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
def local(n):
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4); m[:3, :3] = r * np.array(n.get('scale', [1, 1, 1])); m[:3, 3] = n.get('translation', [0, 0, 0])
    return m
cache = {}
def world(i):
    if i not in cache:
        cache[i] = (world(parent[i]) if i in parent else np.eye(4)) @ local(nodes[i])
    return cache[i]
skin = js['skins'][0]
ibm = np.array([np.linalg.inv(world(j)).T.reshape(16) for j in skin['joints']])
write_acc(skin['inverseBindMatrices'], ibm)

# 脚・スカートの向きをそろえる: 骨の向き(肩のライン)をそろえても、再生中のメッシュは脚が右へ流れる等で正面からずれる(runで約20度)。
# 再生中メッシュの下半身の左右対称軸が、全フレーム平均で正面(+z)を向くよう Hips を Y軸まわりに回す。
import math
Jn = np.array(read_acc(js, b, prim['JOINTS_0'])); Wn = np.array(read_acc(js, b, prim['WEIGHTS_0']), dtype=np.float64)
IBM = np.array(read_acc(js, b, skin['inverseBindMatrices']), dtype=np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
PH = np.hstack([pos2, np.ones((len(pos2), 1))])
def clip_channels(an):
    ch = {}; n = 0
    for c in an['channels']:
        sp = an['samplers'][c['sampler']]
        ch[(c['target']['node'], c['target']['path'])] = np.array(read_acc(js, b, sp['output']), dtype=np.float64)
        n = max(n, len(read_acc(js, b, sp['input'])))
    return ch, n
def skin_frame(ch, fr, hips_xf=None):
    cache3 = {}
    def w3(i):
        if i not in cache3:
            nd = nodes[i]
            ov = {}
            for pth in ('translation', 'rotation', 'scale'):
                if (i, pth) in ch: ov[pth] = list(ch[(i, pth)][min(fr, len(ch[(i, pth)]) - 1)])
            cache3[i] = (w3(parent[i]) if i in parent else np.eye(4)) @ local({**nd, **ov})
        return cache3[i]
    K = np.array([w3(j) @ IBM[k] for k, j in enumerate(skin['joints'])])
    o = np.zeros((len(PH), 3))
    for k in range(4): o += Wn[:, k:k + 1] * np.einsum('nij,nj->ni', K[Jn[:, k]], PH)[:, :3]
    return o
def legs_yaw(pts3):
    q = pts3[(pts3[:, 1] >= 0.12) & (pts3[:, 1] <= 0.45)]
    q = q[np.abs(q[:, 0] - np.median(q[:, 0])) < 0.3]
    c = np.array([q[:, 0].mean(), q[:, 2].mean()]); pts = (q[:, [0, 2]] - c)[::max(1, len(q) // 500)]
    best = None
    for d in np.arange(-60, 60.1, 2.0):
        t = math.radians(d); n_ = np.array([math.cos(t), -math.sin(t)])
        refl = pts - 2 * (pts @ n_)[:, None] * n_[None, :]
        e = ((refl[:, None, :] - pts[None, :, :]) ** 2).sum(2).min(1).mean()
        if best is None or e < best[0]: best = (e, d)
    return best[1]
def mean_legs_yaw(ch, n):
    fr_list = list(range(0, n, max(1, n // 6)))
    return float(np.mean([legs_yaw(skin_frame(ch, f)) for f in fr_list]))
def rotate_hips(an, d):
    qy = ry_quat(d); c_, s_ = np.cos(np.radians(d)), np.sin(np.radians(d))
    for c in an['channels']:
        if c['target']['node'] != hips: continue
        oi = an['samplers'][c['sampler']]['output']
        rows = np.array(read_acc(js, b, oi), dtype=np.float64)
        if c['target']['path'] == 'rotation': rows = qmul(np.tile(qy, (len(rows), 1)), rows)
        elif c['target']['path'] == 'translation': rows = np.stack([rows[:, 0] * c_ + rows[:, 2] * s_, rows[:, 1], -rows[:, 0] * s_ + rows[:, 2] * c_], 1)
        else: continue
        write_acc(oi, rows)
        a = js['accessors'][oi]
        if 'min' in a: a['min'] = [float(x) for x in rows.min(0)]; a['max'] = [float(x) for x in rows.max(0)]
leg_report = {}
for an in js['animations']:
    ch, n = clip_channels(an)
    y0 = mean_legs_yaw(ch, n)
    # 回す向きの符号は検算して決める
    best = None
    for d in (-y0, y0):
        rotate_hips(an, d)
        ch2, _ = clip_channels(an)
        y1 = mean_legs_yaw(ch2, n)
        if best is None or abs(y1) < abs(best[1]): best = (d, y1)
        rotate_hips(an, -d)            # 元へ戻す
    rotate_hips(an, best[0])
    leg_report[an['name']] = (round(y0, 1), round(best[0], 1), round(best[1], 1))
print('legs yaw (before, rotated by, residual):', leg_report)
# 見た目の微調整(度): 待機は骨盤・肩・つま先が右へ振れて見えるので +9度 回す(+で左へ=モデル+x側)
MANUAL_TRIM = {'idle': 9.0}
for an in js['animations']:
    if an['name'] in MANUAL_TRIM: rotate_hips(an, MANUAL_TRIM[an['name']])
print('manual trim:', MANUAL_TRIM)

# 検証: バインド時のスキニング結果が頂点位置と一致するか
J = np.array(read_acc(js, b, prim['JOINTS_0'])); W = np.array(read_acc(js, b, prim['WEIGHTS_0']), dtype=np.float64)
K = np.array([world(j) @ ibm[k].reshape(4, 4).T for k, j in enumerate(skin['joints'])])
P = np.hstack([pos2, np.ones((len(pos2), 1))])
out = np.zeros((len(P), 3))
for k in range(4):
    out += W[:, k:k + 1] * np.einsum('nij,nj->ni', K[J[:, k]], P)[:, :3]
print('bind skinning error (should be ~0): %.2e' % np.abs(out - pos2).max())

jb = json.dumps(js, separators=(',', ':')).encode('utf8')
jb += b' ' * ((-len(jb)) % 4)
bb = bytes(b)
with open(dst, 'wb') as f:
    f.write(struct.pack('<4sII', b'glTF', 2, 12 + 8 + len(jb) + 8 + len(bb)))
    f.write(struct.pack('<I4s', len(jb), b'JSON') + jb)
    f.write(struct.pack('<I4s', len(bb), b'BIN\x00') + bb)
print('wrote', dst, os.path.getsize(dst), 'bytes')
