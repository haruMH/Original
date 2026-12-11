"""game_constants.h の HairSway 定数を読み、角度上限いっぱいの「極端な入力」で髪が体・袖に食い込まず、髪以外の頂点が動かないことを確認する。
使い方: python verify_hair_limits.py <rigged.glb> <hair_mask.json> <hair_bones.json> <game_constants.h>
"""
import sys, re, math, random
from hair_pose import *

consts = open(sys.argv[4], encoding='utf8').read()
def cf(name):
    return float(re.search(r'%s\s*=\s*([0-9.]+)f' % name, consts).group(1))
OUT, SIDE, IN = cf('MAX_ANGLE_OUT_DEG'), cf('MAX_ANGLE_SIDE_DEG'), cf('MAX_ANGLE_IN_DEG')
ratio = [float(x) for x in re.search(r'LEVEL_RATIO\[[^\]]*\]\s*=\s*\{([^}]*)\}', consts).group(1).replace('f', '').split(',')]
assert ratio == RATIO, (ratio, RATIO)
print('constants: out %.1f side %.1f in %.1f deg, ratio %s' % (OUT, SIDE, IN, ratio))

def allowed(phi):
    cp, cm, s = max(math.cos(phi), 0.0), max(-math.cos(phi), 0.0), math.sin(phi)
    return 1.0 / math.sqrt((cp / OUT) ** 2 + (cm / IN) ** 2 + (s / SIDE) ** 2)

sleeve = np.array([i for i in range(len(pos)) if not is_hair[i] and pos[i][2] > 55 and
                   any(k in names_j[J[i][int(np.argmax(W[i]))]] for k in ('ForeArm', 'Hand', 'Arm')) and 'Shoulder' not in names_j[J[i][int(np.argmax(W[i]))]]])

def evaluate(rots):
    sk = skin_all(rots)
    d = nearest(sk[mov], sk[others])
    v = int(((d < NEAR) & (d0 - d > CLOSER)).sum())
    moved_other = np.linalg.norm(sk[~is_hair] - bind[~is_hair], axis=1).max()
    ds = nearest(sk[mov], sk[sleeve]).min()
    return v, moved_other, ds

# 1) 全束が同じ向きへ上限いっぱいまで曲がる最悪ケース(向きを15度刻み)
worst = (0, 0.0, 1e9)
for deg in range(0, 360, 15):
    phi = math.radians(deg)
    rots = {bn['node']: rot_for(bn, phi, allowed(phi)) for bn in meta['bones']}
    v, mo, ds = evaluate(rots)
    worst = (max(worst[0], v), max(worst[1], mo), min(worst[2], ds))
print('1) coherent sweep (24 dirs): violations max %d | non-hair verts max move %.2e | min dist hair->sleeve %.2f' % worst)

# 2) ボーンごとにランダムな向き・上限いっぱいの角度(極端な入力)
random.seed(1)
worst = (0, 0.0, 1e9)
for _ in range(40):
    rots = {}
    for bn in meta['bones']:
        phi = random.uniform(0, 2 * math.pi)
        rots[bn['node']] = rot_for(bn, phi, allowed(phi))
    v, mo, ds = evaluate(rots)
    worst = (max(worst[0], v), max(worst[1], mo), min(worst[2], ds))
print('2) random per-bone extremes (40 trials): violations max %d | non-hair verts max move %.2e | min dist hair->sleeve %.2f' % worst)

# 3) 比較: 上限の3倍を与えると食い込みが出る(上限に意味があることの確認)
rots = {bn['node']: rot_for(bn, math.pi, allowed(math.pi) * 3) for bn in meta['bones']}
print('3) control: inward x3 limit -> violations %d, min dist hair->sleeve %.2f' % (evaluate(rots)[0], evaluate(rots)[2]))
print('bind: min dist hair->sleeve %.2f' % nearest(bind[mov], bind[sleeve]).min())
