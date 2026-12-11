"""クリップ全フレームでの向き(骨盤・肩・つま先の円平均yaw)。使い方: python clip_facing.py <glb>"""
import sys, os, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc
js, b = load(sys.argv[1]); nodes = js['nodes']
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
idx = {n.get('name'): i for i, n in enumerate(nodes)}
def loc(t, q, s):
    x, y, z, w = q
    r = np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
    m = np.eye(4); m[:3,:3] = r*np.array(s); m[:3,3] = t; return m
def yaw(v): return math.atan2(v[0], v[2])
def cmean(a): return math.degrees(math.atan2(np.mean(np.sin(a)), np.mean(np.cos(a))))
for an in js['animations']:
    ch = {}
    n = 0
    for c in an['channels']:
        s = an['samplers'][c['sampler']]
        ch[(c['target']['node'], c['target']['path'])] = read_acc(js, b, s['output']); n = max(n, len(read_acc(js, b, s['input'])))
    H, S, F = [], [], []
    for fr in range(0, n, max(1, n // 12)):
        cache = {}
        def w(i):
            if i not in cache:
                nd = nodes[i]
                t = ch.get((i,'translation')); q = ch.get((i,'rotation')); sc = ch.get((i,'scale'))
                t = t[min(fr,len(t)-1)] if t else nd.get('translation',[0,0,0]); q = q[min(fr,len(q)-1)] if q else nd.get('rotation',[0,0,0,1]); sc = sc[min(fr,len(sc)-1)] if sc else nd.get('scale',[1,1,1])
                cache[i] = (w(parent[i]) if i in parent else np.eye(4)) @ loc(t,q,sc)
            return cache[i]
        P = lambda nm: w(idx[nm])[:3,3]
        H.append(yaw(np.cross([0,1,0], P('mixamorig:LeftUpLeg')-P('mixamorig:RightUpLeg'))))
        S.append(yaw(np.cross([0,1,0], P('mixamorig:LeftShoulder')-P('mixamorig:RightShoulder'))))
        F.append(yaw((P('mixamorig:LeftToeBase')-P('mixamorig:LeftFoot'))+(P('mixamorig:RightToeBase')-P('mixamorig:RightFoot'))))
    print('%-13s hips %7.1f  shoulders %7.1f  feet %7.1f' % (an['name'], cmean(np.array(H)), cmean(np.array(S)), cmean(np.array(F))))
