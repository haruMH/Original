"""髪ボーンのポーズ変形・距離計算の共通処理(measure/verify から import)。引数: <rigged.glb> <hair_mask.json> <hair_bones.json>"""
import sys, os, json, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

glb, mask_path, bones_path = sys.argv[1:4]
js, b = load(glb)
meta = json.load(open(bones_path))
a = js['meshes'][0]['primitives'][0]['attributes']
pos = np.array(read_acc(js, b, a['POSITION']), dtype=np.float64)
J = np.array(read_acc(js, b, a['JOINTS_0']))
W = np.array(read_acc(js, b, a['WEIGHTS_0']), dtype=np.float64)
mask = np.array(json.load(open(mask_path))['vertex_indices'])
is_hair = np.zeros(len(pos), bool); is_hair[mask] = True
others = np.where(~is_hair & (pos[:, 2] > 55.0))[0]   # 髪の近くにある髪以外の頂点(上半身・頭)
skin = js['skins'][0]; joints = skin['joints']; nodes = js['nodes']
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
ibm = np.array(read_acc(js, b, skin['inverseBindMatrices']), dtype=np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
LEVELS = max(bn['level'] for bn in meta['bones']) + 1
moving_joints = {bn['joint'] for bn in meta['bones'] if bn['level'] >= 1}
mov = np.array([i for i in mask if any(W[i][k] > 0.01 and J[i][k] in moving_joints for k in range(4))])

def local(n, rot=None):
    x, y, z, w = rot or n.get('rotation', [0, 0, 0, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4); m[:3, :3] = r * np.array(n.get('scale', [1, 1, 1])); m[:3, 3] = n.get('translation', [0, 0, 0])
    return m

def skin_all(rots):
    cache = {}
    def w(i):
        if i not in cache:
            cache[i] = (w(parent[i]) if i in parent else np.eye(4)) @ local(nodes[i], rots.get(i))
        return cache[i]
    K = np.array([w(joints[k]) @ ibm[k] for k in range(len(joints))])
    P = np.hstack([pos, np.ones((len(pos), 1))])
    out = np.zeros((len(pos), 3))
    for k in range(4):
        out += W[:, k:k + 1] * np.einsum('nij,nj->ni', K[J[:, k]], P)[:, :3]
    return out

def nearest(src, dst):
    """srcの各点からdstの最近傍点までの距離(行列積で計算)"""
    a2 = (src ** 2).sum(1)[:, None]
    b2 = (dst ** 2).sum(1)[None, :]
    d2 = a2 + b2 - 2.0 * src.astype(np.float32) @ dst.astype(np.float32).T
    return np.sqrt(np.maximum(d2.min(1), 0.0))

def quat(axis, deg):
    h = math.radians(deg) / 2
    s = math.sin(h)
    return [axis[0] * s, axis[1] * s, axis[2] * s, math.cos(h)]

RATIO = [0.0, 0.35, 0.6, 0.8, 1.0]            # 根元は回さず、先端ほど大きく
RATIO = (RATIO + [1.0] * LEVELS)[:LEVELS]
AZ = [2 * math.pi * k / 8 for k in range(8)]  # 曲げる向き(ボーンに垂直な面内)
NEAR = 0.5      # 髪以外の頂点にここまで近づき
CLOSER = 0.4    # かつ元より0.4以上近づいた頂点を「食い込み」とみなす

bind = skin_all({})
d0 = nearest(bind[mov], bind[others])

# 曲げる向きは「束ごとの放射方向(頭の中心から外向き)」を基準にする: phi=0 外向き, 90 接線, 180 体側(内向き)
NS = meta['params']['sectors']
head_k = next(k for k, j in enumerate(joints) if nodes[j].get('name') == 'mixamorig:Head')
R = ibm[head_k][:3, :3]          # メッシュ空間の向き -> ボーンローカルの向き

def rot_for(bn, phi, deg):
    th = -math.pi + (bn['sector'] + 0.5) * 2 * math.pi / NS
    r = np.array([math.cos(th), math.sin(th)]); t = np.array([-r[1], r[0]])
    m = math.cos(phi) * r + math.sin(phi) * t           # 毛先を動かしたい向き(メッシュXY)
    u = np.array([m[1], -m[0], 0.0])                     # 下向きの毛束がmの向きへ倒れる回転軸
    ax = R @ u
    return quat(ax / np.linalg.norm(ax), deg * RATIO[bn['level']])


names_j = [nodes[j].get('name', '') for j in joints]
