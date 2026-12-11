"""髪ボーンの回転角の上限を測る。
各ボーンを「根元は0、先端ほど大きい」比率で、全ボーン同じ向きに最大まで曲げ(最悪ケース)、
髪の頂点が髪以外の頂点(袖・体・顔・首)に食い込まないか判定し、食い込まない最大角度(先端ボーン)を二分探索する。
使い方: python measure_hair_limits.py <rigged.glb> <hair_mask.json> <hair_bones.json>
"""
import sys, math
from hair_pose import *

def violations(max_deg, phis):
    worst = 0; worst_phi = None; mind = 1e9
    for phi in phis:
        rots = {bn['node']: rot_for(bn, phi, max_deg) for bn in meta['bones']}
        sk = skin_all(rots)
        d = nearest(sk[mov], sk[others])
        v = int(((d < NEAR) & (d0 - d > CLOSER)).sum())
        if v > worst:
            worst, worst_phi = v, phi
        mind = min(mind, d.min())
    return worst, worst_phi, mind

print('moving hair verts', len(mov), 'near verts', len(others))
res = {}
for deg_phi in range(0, 360, 45):
    phi = math.radians(deg_phi)
    lo, hi = 0.0, 90.0
    for _ in range(7):
        mid = (lo + hi) / 2
        v, _, _ = violations(mid, [phi])
        if v == 0: lo = mid
        else: hi = mid
    res[deg_phi] = lo
    print('  phi %3d deg (%s): max safe tip-bone angle ~ %.1f deg' % (deg_phi, {0: 'out', 45: 'out/side', 90: 'side', 135: 'in/side', 180: 'IN', 225: 'in/side', 270: 'side', 315: 'out/side'}[deg_phi], lo))
print('ratios', RATIO)
print('summary: out %.1f, side %.1f, in %.1f' % (min(res[0], res[45], res[315]), min(res[90], res[270]), min(res[135], res[180], res[225])))
