import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from glb_info import load
from glb_verts import read_acc

js, b = load(sys.argv[1])
nodes = js['nodes']
parent = {}
for i, n in enumerate(nodes):
    for c in n.get('children', []):
        parent[c] = i
skin = js['skins'][0]
print('skeleton', skin.get('skeleton'), 'ibm acc', skin.get('inverseBindMatrices'), 'scenes', js['scenes'])
for i, n in enumerate(nodes):
    if n.get('name') in ('mixamorig:Hips', 'mixamorig:Head', 'mixamorig:HeadTop_End', 'mixamorig:Neck') or i in (65,) or i not in parent:
        print(i, n.get('name'), {k: n[k] for k in n if k in ('translation', 'rotation', 'scale', 'matrix')}, 'parent', parent.get(i), 'children', n.get('children'))
j = skin['joints']
print('joint count', len(j), 'first joints', j[:3])
ibm = read_acc(js, b, skin['inverseBindMatrices'])
hi = [k for k, x in enumerate(j) if nodes[x].get('name') == 'mixamorig:Head'][0]
print('head joint idx', hi, 'node', j[hi])
print('ibm head', [round(v, 4) for v in ibm[hi]])
print('accessor ibm', js['accessors'][skin['inverseBindMatrices']], 'bufferView', js['bufferViews'][js['accessors'][skin['inverseBindMatrices']]['bufferView']])
print('buffers', js['buffers'], 'bufferViews', len(js['bufferViews']))
