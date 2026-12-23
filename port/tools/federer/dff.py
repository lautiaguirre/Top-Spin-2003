# RenderWare 3.7 clump (.DP2 of Top Spin PS2) reader: frames (names, HAnim ids), geometries with PS2 native data
# decoded to plain vertices / triangles, materials (texture names), skin (used bones, inverse bind matrices).
import struct
from ps2geo import VER, vif_stream, unpacks

T_STRUCT, T_STRING, T_EXT, T_TEXTURE, T_MATERIAL, T_MATLIST = 1, 2, 3, 6, 7, 8
T_FRAMELIST, T_GEOMETRY, T_CLUMP, T_ATOMIC, T_GEOMLIST = 0xe, 0xf, 0x10, 0x14, 0x1a
T_BINMESH, T_NATIVE, T_SKIN, T_HANIM, T_USERDATA = 0x50e, 0x510, 0x116, 0x11e, 0x11f


def chunks(d, o, end):
    while o + 12 <= end:
        t, sz, ver = struct.unpack_from('<III', d, o)
        assert ver == VER, 'bad chunk at %x' % o
        yield t, o + 12, sz
        o += 12 + sz


def child(d, o, sz, t):
    return [(a, b) for tt, a, b in chunks(d, o, o + sz) if tt == t]


def userdata_name(d, o, sz):
    """USERDATA: u32 entries; entry: u32 len + name, u32 type, u32 count, then strings (u32 len + text)."""
    n = struct.unpack_from('<I', d, o)[0]
    p = o + 4
    res = {}
    for _ in range(n):
        ln = struct.unpack_from('<I', d, p)[0]
        key = d[p + 4:p + 4 + ln].rstrip(b'\0').decode('latin1')
        p += 4 + ln
        typ, cnt = struct.unpack_from('<II', d, p)
        p += 8
        vals = []
        for _ in range(cnt):
            if typ == 3:
                ln = struct.unpack_from('<I', d, p)[0]
                vals.append(d[p + 4:p + 4 + ln].rstrip(b'\0').decode('latin1'))
                p += 4 + ln
            else:
                vals.append(struct.unpack_from('<I', d, p)[0])
                p += 4
        res[key] = vals
    return res


def read_frames(d, o, sz):
    st = child(d, o, sz, T_STRUCT)[0]
    n = struct.unpack_from('<I', d, st[0])[0]
    frames = []
    for k in range(n):
        v = struct.unpack_from('<12fiI', d, st[0] + 4 + 56 * k)
        frames.append({'rot': v[0:9], 'pos': v[9:12], 'parent': v[12], 'name': None, 'hanim': None})
    exts = child(d, o, sz, T_EXT)
    for k, (eo, es) in enumerate(exts):
        for t, a, b in chunks(d, eo, eo + es):
            if t == T_USERDATA:
                u = userdata_name(d, a, b)
                if 'name' in u:
                    frames[k]['name'] = u['name'][0]
            elif t == T_HANIM:
                ver, nid, nn = struct.unpack_from('<III', d, a)
                frames[k]['hanim'] = nid
                if nn:
                    flags, kfs = struct.unpack_from('<II', d, a + 12)
                    frames[k]['hier'] = [struct.unpack_from('<III', d, a + 20 + 12 * j) for j in range(nn)]
    return frames


def world(frames):
    """World 4x3 matrices (row vectors: rot rows = right/up/at, then pos)."""
    out = []
    for f in frames:
        r = f['rot']
        m = [list(r[0:3]), list(r[3:6]), list(r[6:9]), list(f['pos'])]
        if f['parent'] >= 0:
            pm = out[f['parent']]
            m = [mul_row(m[i], pm, i == 3) for i in range(4)]
        out.append(m)
    return out


def mul_row(v, m, point):
    x = [v[0] * m[0][j] + v[1] * m[1][j] + v[2] * m[2][j] + (m[3][j] if point else 0) for j in range(3)]
    return x


def read_material(d, o, sz):
    st = child(d, o, sz, T_STRUCT)[0]
    flags, rgba, unused, textured = struct.unpack_from('<IIII', d, st[0])
    tex = None
    for to, ts in child(d, o, sz, T_TEXTURE):
        strs = child(d, to, ts, T_STRING)
        tex = d[strs[0][0]:strs[0][0] + strs[0][1]].split(b'\0')[0].decode('latin1')
    return {'tex': tex, 'rgba': rgba}


def decode_native(d, o, sz, nmesh):
    """Per mesh: list of batches; batch = list of vertices dict(pos, uv, nrm, rgba, w(4), i(4))."""
    st = child(d, o, sz, T_STRUCT)[0]
    plat = struct.unpack_from('<I', d, st[0])[0]
    assert plat == 4
    p = st[0] + 4
    meshes = []
    for _ in range(nmesh):
        msz, noptr = struct.unpack_from('<II', d, p)
        ups = unpacks(vif_stream(d, p + 8, msz))
        p += 8 + msz
        batches = {}
        for b, addr, vn, vl, num, uns, data, (cl, wl) in ups:
            slot = addr % cl if cl else addr
            batches.setdefault(b, {})[slot] = (vn, vl, num, uns, data)
        mb = []
        for b in sorted(batches):
            a = batches[b]
            n = a[0][2]
            verts = [{} for _ in range(n)]
            for slot, (vn, vl, num, uns, data) in a.items():
                assert num == n, 'attribute count mismatch'
                if (vn, vl) == (2, 0) and slot == 0:
                    for k in range(n):
                        verts[k]['pos'] = struct.unpack_from('<3f', data, 12 * k)
                elif (vn, vl) == (1, 0):
                    for k in range(n):
                        verts[k]['uv'] = struct.unpack_from('<2f', data, 8 * k)
                elif (vn, vl) == (3, 2):
                    for k in range(n):
                        verts[k]['rgba'] = data[4 * k:4 * k + 4]
                elif (vn, vl) == (2, 2):
                    for k in range(n):
                        verts[k]['nrm'] = tuple(x / 127.0 for x in struct.unpack_from('<3b', data, 3 * k))
                elif (vn, vl) == (3, 0):
                    for k in range(n):
                        raw = struct.unpack_from('<4I', data, 16 * k)
                        ws, ids = [], []
                        for x in raw:
                            ws.append(struct.unpack('<f', struct.pack('<I', x & ~0x3ff))[0])
                            ids.append(((x & 0x3ff) >> 2) - 1)
                        verts[k]['w'], verts[k]['i'] = ws, ids
                else:
                    raise ValueError('attribute slot %d V%d_%d' % (slot, vn + 1, (32, 16, 8, 5)[vl]))
            mb.append(verts)
        meshes.append(mb)
    return meshes


def read_skin(d, o, sz):
    # SKIN holds a STRUCT: u32 platform (4), u8 bones, u8 used bones, u8 max weights, pad, used[], 4x4 inverse matrices
    o += 12 + 4
    nb, nu, mw, _ = struct.unpack_from('<4B', d, o)
    used = list(d[o + 4:o + 4 + nu])
    p = o + 4 + nu
    inv = [struct.unpack_from('<16f', d, p + 64 * k) for k in range(nb)]
    return {'numBones': nb, 'used': used, 'maxW': mw, 'inv': inv}


def read_geometry(d, o, sz):
    st = child(d, o, sz, T_STRUCT)[0]
    flags, ntri, nvert, nmorph = struct.unpack_from('<IIII', d, st[0])
    g = {'flags': flags}
    ml = child(d, o, sz, T_MATLIST)[0]
    mst = child(d, ml[0], ml[1], T_STRUCT)[0]
    nmat = struct.unpack_from('<I', d, mst[0])[0]
    mats = [read_material(d, a, b) for a, b in child(d, ml[0], ml[1], T_MATERIAL)]
    idx = list(struct.unpack_from('<%di' % nmat, d, mst[0] + 4))
    g['mats'] = [mats[i] if i < 0 else None for i in idx]
    g['mats'] = [m for m in mats]
    ext = child(d, o, sz, T_EXT)[0]
    bm = None
    for t, a, b in chunks(d, ext[0], ext[0] + ext[1]):
        if t == T_BINMESH:
            strip, nsplit, total = struct.unpack_from('<III', d, a)
            bm = {'strip': strip == 1, 'split': []}
            p = a + 12
            for _ in range(nsplit):
                ni, mi = struct.unpack_from('<II', d, p)
                bm['split'].append((ni, mi))
                p += 8
            g['binmesh'] = bm
        elif t == T_NATIVE:
            g['native'] = (a, b)
        elif t == T_SKIN:
            g['skin'] = read_skin(d, a, b)
    g['meshes'] = decode_native(d, g['native'][0], g['native'][1], len(bm['split']))
    return g


def read_clump(d):
    t, o, sz = next(chunks(d, 0, len(d)))
    assert t == T_CLUMP
    fl = child(d, o, sz, T_FRAMELIST)[0]
    frames = read_frames(d, fl[0], fl[1])
    gl = child(d, o, sz, T_GEOMLIST)[0]
    geoms = [read_geometry(d, a, b) for a, b in child(d, gl[0], gl[1], T_GEOMETRY)]
    atoms = []
    for a, b in child(d, o, sz, T_ATOMIC):
        ast = child(d, a, b, T_STRUCT)[0]
        fr, gi, fl2, _ = struct.unpack_from('<4I', d, ast[0])
        atoms.append((fr, gi))
    return {'frames': frames, 'geoms': geoms, 'atoms': atoms}


def strip_tris(verts):
    """Triangles (index triples into the batch) of a triangle strip batch, degenerates dropped."""
    tris = []
    for k in range(len(verts) - 2):
        a, b, c = (k, k + 1, k + 2) if k % 2 == 0 else (k + 1, k, k + 2)
        pa, pb, pc = verts[a]['pos'], verts[b]['pos'], verts[c]['pos']
        if pa == pb or pb == pc or pa == pc:
            continue
        tris.append((a, b, c))
    return tris


def bone_names(cl):
    """skin bone index -> frame name, through the HAnim hierarchy (node index -> node id -> frame)."""
    hier = None
    for f in cl['frames']:
        if f.get('hier'):
            hier = f['hier']
    by_id = {f['hanim']: f['name'] for f in cl['frames'] if f['hanim'] is not None}
    by_id_frame = {f['hanim']: i for i, f in enumerate(cl['frames']) if f['hanim'] is not None}
    names, frames = [], []
    for nid, index, flags in hier:
        names.append(by_id.get(nid))
        frames.append(by_id_frame.get(nid))
    return names, frames

