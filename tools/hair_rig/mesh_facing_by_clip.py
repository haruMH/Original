"""アニメ再生中のメッシュ(下半身・胴)の向きを、左右対称軸のyawで測る(+yaw = 正面が+x側へ回る)。基準モデルとの比較用。
使い方: python mesh_facing_by_clip.py <glb> [clip ...]"""
import sys, os, math
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc
js, b = load(sys.argv[1]); nodes = js['nodes']
a = js['meshes'][0]['primitives'][0]['attributes']
pos = np.array(read_acc(js, b, a['POSITION']), dtype=np.float64)
J = np.array(read_acc(js, b, a['JOINTS_0'])); W = np.array(read_acc(js, b, a['WEIGHTS_0']), dtype=np.float64)
sk = js['skins'][0]; joints = sk['joints']
ibm = np.array(read_acc(js, b, sk['inverseBindMatrices']), dtype=np.float64).reshape(-1, 4, 4).transpose(0, 2, 1)
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
def loc(t,q,s):
    x,y,z,w=q
    r=np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*y-z*w)*0+2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
    m=np.eye(4); m[:3,:3]=r*np.array(s); m[:3,3]=t; return m
def skin_pose(ch, fr):
    cache={}
    def w(i):
        if i not in cache:
            nd=nodes[i]
            g=lambda p,d:(ch[(i,p)][min(fr,len(ch[(i,p)])-1)] if (i,p) in ch else nd.get(p,d))
            cache[i]=(w(parent[i]) if i in parent else np.eye(4))@loc(g('translation',[0,0,0]),g('rotation',[0,0,0,1]),g('scale',[1,1,1]))
        return cache[i]
    K=np.array([w(j)@ibm[k] for k,j in enumerate(joints)])
    P=np.hstack([pos,np.ones((len(pos),1))]); out=np.zeros((len(P),3))
    for k in range(4): out+=W[:,k:k+1]*np.einsum('nij,nj->ni',K[J[:,k]],P)[:,:3]
    return out
def facing(p, lo, hi):
    h=1.0; q=p[(p[:,1]>=lo*h)&(p[:,1]<=hi*h)]; q=q[np.abs(q[:,0]-np.median(q[:,0]))<0.2]
    c=np.array([q[:,0].mean(),q[:,2].mean()]); pts=(q[:,[0,2]]-c)[::max(1,len(q)//900)]
    best=None
    for d in np.arange(-60,60.1,1.0):
        t=math.radians(d); n=np.array([math.cos(t),-math.sin(t)])
        refl=pts-2*(pts@n)[:,None]*n[None,:]
        e=((refl[:,None,:]-pts[None,:,:])**2).sum(2).min(1).mean()
        if best is None or e<best[0]: best=(e,d)
    return best[1]
# 符号の校正: 束縛姿勢を+20度(Y軸まわり)回したら何が出るか
t=math.radians(20); R=np.array([[math.cos(t),0,math.sin(t)],[0,1,0],[-math.sin(t),0,math.cos(t)]])
print('calibration (bind rotated +20 about Y): legs %.0f torso %.0f' % (facing(pos@R.T,0.12,0.45), facing(pos@R.T,0.55,0.68)))
want=set(sys.argv[2:])
for an in js['animations']:
    if want and an['name'] not in want: continue
    ch={}; n=0
    for c in an['channels']:
        s=an['samplers'][c['sampler']]; ch[(c['target']['node'],c['target']['path'])]=read_acc(js,b,s['output']); n=max(n,len(read_acc(js,b,s['input'])))
    L=[];T=[]
    for fr in range(0,n,max(1,n//6)):
        p=skin_pose(ch,fr); L.append(facing(p,0.12,0.45)); T.append(facing(p,0.55,0.68))
    print('%-13s legs/skirt %6.1f  torso %6.1f   (frames %s)' % (an['name'], float(np.mean(L)), float(np.mean(T)), [int(x) for x in L]))
