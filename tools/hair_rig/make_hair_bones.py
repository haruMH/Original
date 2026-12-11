"""髪束ごとのボーンチェーンを生成し、新しいglbへ書き出す(ウェイトは未設定=③で行う)。
使い方: python make_hair_bones.py <入力.glb> <hair_mask.json> <出力.glb> <出力 hair_bones.json>
"""
import sys, os, json, struct, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

N_SECTORS = 24          # 髪束の数(頭の中心からの方位で分割)
BONES_PER_CHAIN = 5     # 1束あたりのボーン数(根元→先端)
MIN_EXTENT = 10.0      # 垂れ下がりの長さがこれ未満の束は作らない
ROOT_Z_MAX = 88.0       # 根元の高さの上限(頭の付け根付近)
BAND = 3.0              # 各ボーン位置の平均を取る高さの幅(±)

src, mask_path, out_glb, out_json = sys.argv[1:5]
js, b = load(src)
mask = json.load(open(mask_path))['vertex_indices']
prim = js['meshes'][0]['primitives'][0]
pos = np.array(read_acc(js, b, prim['attributes']['POSITION']), dtype=np.float64)
hair = pos[mask]

nodes = js['nodes']
skin = js['skins'][0]
joints = skin['joints']
head_node = next(i for i, n in enumerate(nodes) if n.get('name') == 'mixamorig:Head')
head_jidx = joints.index(head_node)
ibm_old = np.array(read_acc(js, b, skin['inverseBindMatrices']), dtype=np.float64)  # (65,16) 列優先
M_head = ibm_old[head_jidx].reshape(4, 4).T      # メッシュ空間 -> Headローカル
R = M_head[:3, :3]

# 頭の中心(XY)は頭頂付近の髪頂点から求める
top = hair[hair[:, 2] > 92]
cx = (top[:, 0].min() + top[:, 0].max()) / 2
cy = (top[:, 1].min() + top[:, 1].max()) / 2   # 頭頂付近の範囲の中心
ang = np.arctan2(hair[:, 1] - cy, hair[:, 0] - cx)
sec = ((ang + math.pi) / (2 * math.pi) * N_SECTORS).astype(int) % N_SECTORS

chains = []
for s in range(N_SECTORS):
    v = hair[sec == s]
    if len(v) < 30:
        continue
    zt_raw = np.percentile(v[:, 2], 95)
    zb = np.percentile(v[:, 2], 2)
    if zt_raw - zb < MIN_EXTENT:
        continue
    zt = min(zt_raw, ROOT_Z_MAX)
    zs = np.linspace(zt, zb, BONES_PER_CHAIN)
    pts = []
    for z in zs:
        near = v[np.abs(v[:, 2] - z) <= BAND]
        if len(near) == 0:
            near = v[np.argsort(np.abs(v[:, 2] - z))[:10]]
        pts.append([near[:, 0].mean(), near[:, 1].mean(), z])
    chains.append({'sector': s, 'points': np.array(pts), 'vertex_count': int(len(v))})
print('chains', len(chains), 'of', N_SECTORS, 'sectors; center', round(cx, 2), round(cy, 2))

# ノード・ジョイント・逆バインド行列を追加
new_ibm = []
bones = []
for ch in chains:
    parent_node = head_node
    prev_P = None
    for k, P in enumerate(ch['points']):
        name = 'hair_%02d_%d' % (ch['sector'], k)
        if prev_P is None:
            t = (M_head @ np.append(P, 1.0))[:3]          # Headローカル座標での位置
        else:
            t = R @ (P - prev_P)                           # 親ボーンからの相対(向きはHeadと同じ)
        idx = len(nodes)
        nodes.append({'name': name, 'translation': [float(x) for x in t]})
        nodes[parent_node].setdefault('children', []).append(idx)
        joints.append(idx)
        m = np.eye(4)
        m[:3, :3] = R
        m[:3, 3] = -R @ P
        new_ibm.append(m.T.reshape(16))                    # 列優先
        bones.append({'name': name, 'node': idx, 'joint': len(joints) - 1, 'parent_node': parent_node,
                      'sector': ch['sector'], 'level': k, 'mesh_pos': [round(float(x), 4) for x in P]})
        parent_node = idx
        prev_P = P

# IBMを新しいaccessorとして末尾に追加(元65個+新規)
all_ibm = np.vstack([ibm_old, np.array(new_ibm)]).astype('<f4')
pad = (-len(b)) % 4
b_new = b + b'\x00' * pad
off = len(b_new)
b_new += all_ibm.tobytes()
js['bufferViews'].append({'buffer': 0, 'byteOffset': off, 'byteLength': all_ibm.nbytes})
js['accessors'].append({'bufferView': len(js['bufferViews']) - 1, 'componentType': 5126, 'count': len(all_ibm), 'type': 'MAT4'})
skin['inverseBindMatrices'] = len(js['accessors']) - 1
js['buffers'][0]['byteLength'] = len(b_new)

jb = json.dumps(js, separators=(',', ':')).encode('utf8')
jb += b' ' * ((-len(jb)) % 4)
total = 12 + 8 + len(jb) + 8 + len(b_new)
with open(out_glb, 'wb') as f:
    f.write(struct.pack('<4sII', b'glTF', 2, total))
    f.write(struct.pack('<I4s', len(jb), b'JSON') + jb)
    f.write(struct.pack('<I4s', len(b_new), b'BIN\x00') + b_new)
json.dump({'source': os.path.basename(src), 'params': {'sectors': N_SECTORS, 'bones_per_chain': BONES_PER_CHAIN,
           'min_extent': MIN_EXTENT, 'root_z_max': ROOT_Z_MAX, 'band': BAND, 'center_xy': [cx, cy]},
           'bones': bones}, open(out_json, 'w'), indent=1)
print('bones added', len(bones), 'total joints', len(joints), 'wrote', out_glb, os.path.getsize(out_glb), 'bytes')
