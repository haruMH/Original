"""主要ジョイントを真上から描く(モデルは+zが正面。上が前)。使い方: python topdown_plot.py <出力.png> <glb:クリップ:フレーム> ..."""
import sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc
from PIL import Image, ImageDraw
def loc(t,q,s):
    x,y,z,w=q
    r=np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
    m=np.eye(4); m[:3,:3]=r*np.array(s); m[:3,3]=t; return m
def joints(path, clip, fr):
    js,b=load(path); nodes=js['nodes']; parent={c:i for i,n in enumerate(nodes) for c in n.get('children',[])}
    idx={n.get('name'):i for i,n in enumerate(nodes)}
    an=next(a for a in js['animations'] if a['name']==clip)
    ch={(c['target']['node'],c['target']['path']):read_acc(js,b,an['samplers'][c['sampler']]['output']) for c in an['channels']}
    cache={}
    def w(i):
        if i not in cache:
            nd=nodes[i]; g=lambda p,d:(ch[(i,p)][min(fr,len(ch[(i,p)])-1)] if (i,p) in ch else nd.get({'translation':'translation','rotation':'rotation','scale':'scale'}[p],d))
            cache[i]=(w(parent[i]) if i in parent else np.eye(4))@loc(g('translation',[0,0,0]),g('rotation',[0,0,0,1]),g('scale',[1,1,1]))
        return cache[i]
    return {k:w(idx['mixamorig:'+k])[:3,3] for k in ['Head','Neck','LeftShoulder','RightShoulder','LeftUpLeg','RightUpLeg','LeftFoot','RightFoot','LeftToeBase','RightToeBase','Hips']}
out=sys.argv[1]; specs=sys.argv[2:]
S=330; W=len(specs)*S; im=Image.new('RGB',(W,S),(35,35,35)); dr=ImageDraw.Draw(im)
for k,sp in enumerate(specs):
    path,clip,fr=sp.rsplit(':',2); J=joints(path,clip,int(fr)); ox=k*S+S//2; oy=S//2+20
    h=J['Hips']; sc=150.0
    P=lambda v:(ox+(v[0]-h[0])*sc*-1, oy-(v[2]-h[2])*sc)   # 画面右 = モデルの-x(正面から見て左手)→ 真上から見て右=+x... 反転して表示
    P=lambda v:(ox+(v[0]-h[0])*sc, oy-(v[2]-h[2])*sc)
    for a,bn,col in [('LeftShoulder','RightShoulder',(255,200,0)),('LeftUpLeg','RightUpLeg',(0,200,255)),('LeftFoot','LeftToeBase',(255,100,100)),('RightFoot','RightToeBase',(100,255,100)),('Neck','Head',(255,255,255))]:
        dr.line([P(J[a]),P(J[bn])],fill=col,width=3)
    dr.ellipse([ox-3,oy-3,ox+3,oy+3],fill=(255,255,255))
    dr.text((6,k*0+6)if False else (k*S+6,6),os.path.basename(path)+' '+clip+' f'+fr,fill=(255,255,0))
    dr.text((k*S+6,S-16),'up=front(+z)  right=+x',fill=(150,150,150))
im.save(out)
