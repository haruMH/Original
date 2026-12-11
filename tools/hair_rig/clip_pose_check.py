"""各クリップを数フレーム再生した姿勢の「上方向」と「向き(つま先の水平方向のyaw)」を調べる(エンジンと同じくノードの階層で計算)。
使い方: python clip_pose_check.py <glb>
"""
import sys, os, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

js, b = load(sys.argv[1])
nodes = js['nodes']
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
idx = {n.get('name'): i for i, n in enumerate(nodes)}

def local(t, q, s):
    x, y, z, w = q
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4); m[:3, :3] = r * np.array(s); m[:3, 3] = t
    return m

def pose_world(over):
    cache = {}
    def w(i):
        if i not in cache:
            n = nodes[i]
            t, q, s = over.get(i, {}).get('t', n.get('translation', [0, 0, 0])), over.get(i, {}).get('r', n.get('rotation', [0, 0, 0, 1])), over.get(i, {}).get('s', n.get('scale', [1, 1, 1]))
            cache[i] = (w(parent[i]) if i in parent else np.eye(4)) @ local(t, q, s)
        return cache[i]
    return w

def yaw_deg(v):   # +z が 0度、+x が +方向
    return math.degrees(math.atan2(v[0], v[2]))

print('clip        frame  hips_y  up(head-hips)           forward yaw(toe-foot)  facing(hips->spine?)')
for an in js['animations']:
    chans = {}
    ntime = 0
    for c in an['channels']:
        s = an['samplers'][c['sampler']]
        times = read_acc(js, b, s['input']); out = read_acc(js, b, s['output'])
        chans[(c['target']['node'], c['target']['path'])] = (times, out)
        ntime = max(ntime, len(times))
    for fr in (0, ntime // 2):
        over = {}
        for (nd, path), (times, out) in chans.items():
            k = min(fr, len(out) - 1)
            over.setdefault(nd, {})[{'translation': 't', 'rotation': 'r', 'scale': 's'}[path]] = list(out[k])
        w = pose_world(over)
        hips = w(idx['mixamorig:Hips'])[:3, 3]; head = w(idx['mixamorig:Head'])[:3, 3]
        foot = w(idx['mixamorig:LeftFoot'])[:3, 3]; toe = w(idx['mixamorig:LeftToeBase'])[:3, 3]
        up = head - hips
        up = up / np.linalg.norm(up)
        fw = toe - foot
        sh = w(idx['mixamorig:LeftShoulder'])[:3, 3] - w(idx['mixamorig:RightShoulder'])[:3, 3]
        print('%-10s %4d  %.2f   (%5.2f,%5.2f,%5.2f)      %7.1f deg          shoulder-line yaw %7.1f' % (an['name'], fr, hips[1], up[0], up[1], up[2], yaw_deg(fw), yaw_deg(np.cross([0, 1, 0], sh))))
