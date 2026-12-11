"""バインド姿勢のメッシュの左右対称軸の向き(yaw)を調べる。使い方: python mesh_symmetry_yaw.py <glb> [y下限 y上限]"""
import sys, os, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc
js, b = load(sys.argv[1])
p = np.array(read_acc(js, b, js['meshes'][0]['primitives'][0]['attributes']['POSITION']), dtype=np.float64)
lo, hi = (float(sys.argv[2]), float(sys.argv[3])) if len(sys.argv) > 3 else (0.0, 1.0)
h = p[:, 1].max() - p[:, 1].min()
q = p[(p[:, 1] >= lo * h) & (p[:, 1] <= hi * h)]
q = q[np.abs(q[:, 0]) < 0.35 * h]     # 腕の広がりを除く
c = np.array([q[:, 0].mean(), 0, q[:, 2].mean()])
pts = q[::max(1, len(q) // 1500)] - np.array([c[0], 0, c[2]])
best = None
for d in np.arange(-45, 45.1, 0.5):
    t = math.radians(d)
    # 対称面の法線(水平)を yaw d だけ回した向き
    n = np.array([math.cos(t), 0, -math.sin(t)])
    refl = pts - 2 * (pts @ n)[:, None] * n[None, :]
    dm = ((refl[:, None, [0, 2]] - pts[None, :, [0, 2]]) ** 2).sum(2).min(1)
    e = dm.mean()
    if best is None or e < best[0]: best = (e, d)
print('%s: symmetry yaw offset = %.1f deg (0 = faces +z)' % (os.path.basename(sys.argv[1]), best[1]))
