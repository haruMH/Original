import sys, json, struct

def load(path):
    d = open(path, 'rb').read()
    magic, ver, length = struct.unpack('<4sII', d[:12])
    off = 12
    js = None; bin_ = b''
    while off < len(d):
        cl, ct = struct.unpack('<I4s', d[off:off+8])
        chunk = d[off+8:off+8+cl]
        if ct == b'JSON': js = json.loads(chunk.decode('utf8'))
        elif ct.startswith(b'BIN'): bin_ = chunk
        off += 8 + cl
    return js, bin_

if __name__ == '__main__':
    js, b = load(sys.argv[1])
    print('nodes', len(js.get('nodes', [])), 'meshes', len(js.get('meshes', [])), 'skins', len(js.get('skins', [])), 'materials', len(js.get('materials', [])))
    for i, m in enumerate(js.get('meshes', [])):
        for j, p in enumerate(m['primitives']):
            a = p['attributes']
            cnt = js['accessors'][a['POSITION']]['count']
            mat = p.get('material')
            mn = js['materials'][mat].get('name') if mat is not None else None
            print('mesh', i, m.get('name'), 'prim', j, 'verts', cnt, 'attrs', sorted(a.keys()), 'mat', mat, mn)
    for i, s in enumerate(js.get('skins', [])):
        print('skin', i, 'joints', len(s['joints']))
    for i, n in enumerate(js.get('nodes', [])):
        if 'mesh' in n:
            print('node', i, n.get('name'), 'mesh', n['mesh'], 'skin', n.get('skin'))
