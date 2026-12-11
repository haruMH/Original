import sys, os, json, collections, colorsys
d0 = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, d0)
from glb_info import load
from glb_verts import read_acc
from PIL import Image

path, outdir = sys.argv[1], sys.argv[2]
js, b = load(path)
p = js['meshes'][0]['primitives'][0]['attributes']
pos = read_acc(js, b, p['POSITION'])
uv = read_acc(js, b, p['TEXCOORD_0'])
jt = read_acc(js, b, p['JOINTS_0'])
wt = read_acc(js, b, p['WEIGHTS_0'])
names = [n.get('name', str(i)) for i, n in enumerate(js['nodes'])]
jn = [names[j] for j in js['skins'][0]['joints']]
tex = Image.open(os.path.join(outdir, 'tex.png')).convert('RGB')
W, H = tex.size
px = tex.load()

def samp(u, v):
    return px[min(W - 1, max(0, int((u % 1.0) * W))), min(H - 1, max(0, int((v % 1.0) * H)))]

def hair_color(c):
    h, s, v = colorsys.rgb_to_hsv(c[0] / 255, c[1] / 255, c[2] / 255)
    return s < 0.28 and v > 0.55 and 0.55 < h < 0.95

# 髪の判定: 髪色 かつ 上半身の範囲(z>=60, |x|<=12)
Z_MIN, X_MAX = 60.0, 12.0
mask = []
for i in range(len(pos)):
    c = samp(*uv[i])
    if hair_color(c) and pos[i][2] >= Z_MIN and abs(pos[i][0]) <= X_MAX:
        mask.append(i)
print('hair verts', len(mask), 'of', len(pos))

def dom(i):
    k = max(range(4), key=lambda k: wt[i][k])
    return jn[jt[i][k]]

cnt = collections.Counter(dom(i) for i in mask)
print('dominant bones of hair verts:')
for j, c in cnt.most_common():
    print('  %-26s %d' % (j, c))

# 除外すべき部位に髪判定が混ざっていないか（腕・袖・手・脚・胴の下側）
bad_names = ('Arm', 'ForeArm', 'Hand', 'UpLeg', 'Leg', 'Foot', 'Toe', 'Hips')
bad = [i for i in mask if any(k in dom(i) for k in bad_names) and 'Shoulder' not in dom(i)]
print('arm/sleeve/leg/hips verts in mask:', len(bad))
sh = [i for i in mask if 'Shoulder' in dom(i)]
print('shoulder-dominant verts in mask:', len(sh))
zs = [pos[i][2] for i in mask]; xs = [pos[i][0] for i in mask]; ys = [pos[i][1] for i in mask]
print('mask bbox x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f]' % (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))

# 袖(Arm/ForeArm/Hand系)の頂点との最小距離
mset = set(mask)
sleeve = [i for i in range(len(pos)) if i not in mset and (any(k in dom(i) for k in ('ForeArm', 'Hand')) or dom(i).endswith('Arm'))]
import math
mn = 1e9
step = max(1, len(mask) // 1500)
for i in mask[::step]:
    for j in sleeve[::2]:
        d = math.dist(pos[i], pos[j])
        if d < mn:
            mn = d
print('min dist hair->sleeve verts (approx):', round(mn, 2), 'sleeve verts', len(sleeve))

json.dump({'source': 'witch_girl_mixamo.glb', 'rule': 'hair color & z>=%.0f & |x|<=%.0f' % (Z_MIN, X_MAX), 'count': len(mask), 'vertex_indices': mask}, open(os.path.join(outdir, 'hair_mask.json'), 'w'))
