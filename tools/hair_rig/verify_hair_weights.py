"""ウェイト付け替えの検証。
使い方: python verify_hair_weights.py <元glb> <新glb> <hair_mask.json> <hair_bones.json>
 1) ウェイト合計=1  2) 髪頂点に体のボーンが残っていない  3) 髪以外の頂点は元と完全一致・髪ボーン無し
 4) 髪ボーンを回すポーズ変形で、髪以外の頂点が動かない(髪だけ動く)ことを数値確認
"""
import sys, os, json, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

src, new, mask_path, bones_path = sys.argv[1:5]
FORBIDDEN = ('Spine', 'Shoulder', 'Arm', 'Hand', 'Leg', 'Hips', 'Foot', 'Toe')

def mesh_data(path):
    js, b = load(path)
    a = js['meshes'][0]['primitives'][0]['attributes']
    return js, b, np.array(read_acc(js, b, a['POSITION']), dtype=np.float64), np.array(read_acc(js, b, a['JOINTS_0'])), np.array(read_acc(js, b, a['WEIGHTS_0']), dtype=np.float64)

js0, b0, pos, J0, W0 = mesh_data(src)
js, b, pos1, J, W = mesh_data(new)
mask = np.array(json.load(open(mask_path))['vertex_indices'])
meta = json.load(open(bones_path))
is_hair = np.zeros(len(pos), bool); is_hair[mask] = True
skin = js['skins'][0]; joints = skin['joints']; nodes = js['nodes']
names = [nodes[j].get('name', '') for j in joints]
NHAIR0 = 65  # 元のジョイント数。これ以降が髪ボーン

print('1) weight sum min/max: %.6f / %.6f' % (W.sum(1).min(), W.sum(1).max()))
print('   position unchanged:', bool(np.abs(pos - pos1).max() == 0))

def bones_used(idx):
    used = {}
    for i in idx:
        for k in range(4):
            if W[i][k] > 1e-6:
                used[J[i][k]] = used.get(J[i][k], 0) + 1
    return used

hu = bones_used(mask)
bad = {names[j]: c for j, c in hu.items() if any(f in names[j] for f in FORBIDDEN)}
print('2) hair verts: using body bones (Spine/Shoulder/Arm/Hand/Leg/Hips...):', bad if bad else 'none')
body_used = {names[j]: c for j, c in hu.items() if j < NHAIR0}
print('   non-hair-bone influences left on hair verts:', body_used)

others = np.where(~is_hair)[0]
same = np.array_equal(J[others], J0[others]) and np.abs(W[others] - W0[others]).max() < 1e-9
used_o = bones_used(others)
print('3) non-hair verts weights identical to original:', same, '/ hair-bone influence on non-hair verts:', sum(c for j, c in used_o.items() if j >= NHAIR0))

# --- ポーズ変形テスト ---
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
def quat(axis, deg):
    h = math.radians(deg) / 2
    s = math.sin(h)
    return [axis[0] * s, axis[1] * s, axis[2] * s, math.cos(h)]
def local(n, rot=None):
    x, y, z, w = rot or n.get('rotation', [0, 0, 0, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4); m[:3, :3] = r * np.array(n.get('scale', [1, 1, 1])); m[:3, 3] = n.get('translation', [0, 0, 0])
    return m
def worlds(rots):
    cache = {}
    def w(i):
        if i not in cache:
            cache[i] = (w(parent[i]) if i in parent else np.eye(4)) @ local(nodes[i], rots.get(i))
        return cache[i]
    return w
ibm = np.array(read_acc(js, b, skin['inverseBindMatrices']), dtype=np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
hair_nodes = [bn['node'] for bn in meta['bones']]

def skin_all(rots):
    wf = worlds(rots)
    K = np.array([wf(joints[k]) @ ibm[k] for k in range(len(joints))])
    P = np.hstack([pos, np.ones((len(pos), 1))])
    out = np.zeros((len(pos), 3))
    for k in range(4):
        M = K[J[:, k]]
        out += W[:, k:k + 1] * np.einsum('nij,nj->ni', M, P)[:, :3]
    return out

bind = skin_all({})
print('4) pose test (all hair bones rotated; displacement in mesh units, model height 100)')
sleeve = [i for i in others if any(f in names[J[i][int(np.argmax(W[i]))]] for f in ('Arm', 'Hand')) and 'Shoulder' not in names[J[i][int(np.argmax(W[i]))]]]
sleeve = np.array(sleeve)
for label, axis, deg in [('forward 20deg', (1, 0, 0), 20), ('forward 35deg', (1, 0, 0), 35), ('side 25deg', (0, 0, 1), 25)]:
    q = quat(axis, deg)
    rots = {n: q for n in hair_nodes}
    d = np.linalg.norm(skin_all(rots) - bind, axis=1)
    sk = skin_all(rots)
    hs = sk[mask]
    dmin = np.min(np.linalg.norm(hs[::4, None, :] - sk[sleeve][None, ::3, :], axis=2))
    print('   %-14s non-hair max disp %.2e | hair max disp %.2f, mean %.2f | min dist hair->sleeve %.2f' % (label, d[others].max(), d[mask].max(), d[mask].mean(), dmin))
print('   (bind) min dist hair->sleeve %.2f' % np.min(np.linalg.norm(bind[mask][::4, None, :] - bind[sleeve][None, ::3, :], axis=2)))
