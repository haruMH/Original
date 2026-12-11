import sys, struct, collections
sys.path.insert(0, __file__.rsplit('\\', 1)[0].rsplit('/', 1)[0])
from glb_info import load

CT = {5120: ('b', 1), 5121: ('B', 1), 5122: ('h', 2), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}

def read_acc(js, b, idx):
    a = js['accessors'][idx]
    bv = js['bufferViews'][a['bufferView']]
    fmt, sz = CT[a['componentType']]
    n = NC[a['type']]
    stride = bv.get('byteStride') or sz * n
    base = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    out = []
    for i in range(a['count']):
        out.append(struct.unpack_from('<' + fmt * n, b, base + i * stride))
    return out

def world_pos(js):
    # ノード階層からジョイントの階層名だけ取得
    names = {i: n.get('name', str(i)) for i, n in enumerate(js['nodes'])}
    return names

if __name__ == '__main__':
    js, b = load(sys.argv[1])
    names = world_pos(js)
    skin = js['skins'][0]
    jn = [names[j] for j in skin['joints']]
    p = js['meshes'][0]['primitives'][0]['attributes']
    pos = read_acc(js, b, p['POSITION'])
    jt = read_acc(js, b, p['JOINTS_0'])
    wt = read_acc(js, b, p['WEIGHTS_0'])
    xs = [v[0] for v in pos]; ys = [v[1] for v in pos]; zs = [v[2] for v in pos]
    print('bbox x', min(xs), max(xs), 'y', min(ys), max(ys), 'z', min(zs), max(zs))
    cnt = collections.Counter()
    bb = {}
    for i in range(len(pos)):
        best = max(range(4), key=lambda k: wt[i][k])
        j = jn[jt[i][best]]
        cnt[j] += 1
        e = bb.setdefault(j, [1e9, -1e9, 1e9, -1e9, 1e9, -1e9])
        e[0] = min(e[0], pos[i][0]); e[1] = max(e[1], pos[i][0])
        e[2] = min(e[2], pos[i][1]); e[3] = max(e[3], pos[i][1])
        e[4] = min(e[4], pos[i][2]); e[5] = max(e[5], pos[i][2])
    for j, c in cnt.most_common(30):
        e = bb[j]
        print('%-28s %6d  x[%.2f,%.2f] y[%.2f,%.2f] z[%.2f,%.2f]' % (j, c, e[0], e[1], e[2], e[3], e[4], e[5]))
