# Top Spin PS2 player model (.DP2 RenderWare clumps) -> Xbox PlayerLodNN.ooo + Tex.pak.
#   python -I convert.py <ps2 player dir> <xbox template player dir (Sampras00)> <Men.fig> <out dir> [tag]
# ps2 dir: lodNN_{corps,tete,haircut,maindroite,maingauche,raquette}_PS2.DP2 + the PNG textures.
# Every PS2 material split becomes one skinned (0x9b) Xbox object; its material record and render states are copied
# from the Sampras object of the same kind (skin, face, cloth, shoes, alpha...).
import os, struct, sys, unicodedata, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dff
from ooo import read_ooo, write_ooo, STRIDE
from tex import read_texpak, write_texpak, encode, Image, np

SCALE = 100.0 / 7.0
PARTS = ['corps', 'tete', 'haircut', 'maindroite', 'maingauche', 'raquette']
SPHERE = 0x1892b110            # shared 64x64 reflection texture (2nd stage of skin/cloth)

# PS2 texture -> template object in the Xbox Sampras model (name prefix) and output object name
KIND = [
    ('visage', 'M_MRF_VSG'), ('peau', 'M_MRF_JMB_D'), ('tshirt', 'M_MRF_VET___001'), ('short', 'M_MRF_VET___002'),
    ('chaussure', 'M_VET_CHS_D'), ('chaussette', 'M_VET_CHT_D'), ('lacet', 'M_VET_NED_D'), ('wristband', 'M_VET_CHS_D'),
    ('headband', 'M_VET_CHS_D'), ('oeil', 'M_VET_CHS_D'), ('bouche', 'B_machoire_02'), ('cils', 'M_MRF_CIL'),
    ('cheveux', '_RAQUETTE'), ('racket', '_RAQUETTE'),
]
REFLECT = {'peau': 32, 'visage': 50, 'tshirt': 54, 'short': 61}   # texture alpha = reflection strength
ANCHOR = {'B_jambe_D', 'B_jambe_G', 'B_tête', 'B_col_04', 'B_avant_bras_D', 'B_avant_bras_G', 'B_bras_D',
          'B_bras_G', 'B_cuisse_D', 'B_cuisse_G'}


def norm(s):
    s = unicodedata.normalize('NFKD', s.strip().lower())
    return ''.join(c for c in s if not unicodedata.combining(c))


def read_fig(path):
    d = open(path, 'rb').read()
    n = struct.unpack_from('<I', d, 4)[0]
    strs = 8 + n * 44
    bones = {}
    for k in range(n):
        r = struct.unpack_from('<3f3f4fI', d, 8 + 44 * k)
        bones[d[strs + r[10]:].split(b'\0')[0].decode('latin1')] = r[0:3]
    return bones


def crc(name):
    return zlib.crc32(name.encode('latin1'))


class BoneMap:
    """PS2 frame name -> Xbox bone name (exact spelling, accents and trailing spaces included)."""

    def __init__(self, fig, face, allowed=None):
        # allowed: bones the game animates for skinned meshes (those of every original player model's palettes);
        # B_machoire_01 / B_machoire_02 exist in Men.fig but a skinned vertex on them is thrown far away in game
        self.fig, self.allowed = fig, allowed
        self.face = [n for n in face if allowed is None or n in allowed]
        self.by_norm = {norm(n): n for n in fig}
        self.cache, self.log = {}, {}

    def map(self, cl, fi):
        frames = cl['frames']
        if (id(cl), fi) in self.cache:
            return self.cache[(id(cl), fi)]
        name = frames[fi]['name'] or ''
        res = self.by_norm.get(norm(name))
        if res is not None and self.allowed is not None and res not in self.allowed:
            res = None
        if res is None:
            head = self._under_head(frames, fi)
            if head:      # face bone without an Xbox twin: nearest Xbox face bone (bind positions)
                p = self.ps2_pos(cl, fi)
                res = min(self.face, key=lambda n: sum((a - b) ** 2 for a, b in zip(self.fig[n], p)))
            else:         # missing body bone (extra finger joint...): its first mapped ancestor
                pa = frames[fi]['parent']
                res = self.map(cl, pa) if pa >= 0 else 'B_Bassin'
        self.cache[(id(cl), fi)] = res
        self.log[name] = res
        return res

    @staticmethod
    def _under_head(frames, fi):
        p = frames[fi]['parent']
        while p >= 0:
            if norm(frames[p]['name'] or '') == norm('B_tête'):
                return True
            p = frames[p]['parent']
        return False

    @staticmethod
    def ps2_pos(cl, fi):
        if 'world' not in cl:
            cl['world'] = dff.world(cl['frames'])
        x, y, z = cl['world'][fi][3]
        return (x * SCALE, y * SCALE, -z * SCALE)


def kind_of(tex):
    t = tex.lower()
    for key, tpl in KIND:
        if key in t:
            return tpl
    raise ValueError('no template for texture ' + tex)


def part_meshes(cl, bm):
    """[(texture, [vertex], [tri])] of a clump; vertex = (pos, nrm, uv, ((xbox bone, w), ...))."""
    names, hframes = dff.bone_names(cl) if any(f.get('hier') for f in cl['frames']) else ([], [])
    wm = dff.world(cl['frames'])
    out = []
    for fr, gi in cl['atoms']:
        g = cl['geoms'][gi]
        skinned = 'skin' in g
        for mi, batches in enumerate(g['meshes']):
            mat = g['mats'][g['binmesh']['split'][mi][1]]
            if not mat['tex']:
                continue
            verts, tris, index = [], [], {}
            for b in batches:
                local = []
                for v in b:
                    p, n = v['pos'], v['nrm']
                    if not skinned:          # rigid atomic: frame space -> model space
                        m = wm[fr]
                        p = dff.mul_row(p, m, True)
                        n = dff.mul_row(n, m, False)
                        inf = ((bm.map(cl, fr), 1.0),)
                    else:
                        acc = {}
                        for w, i in zip(v['w'], v['i']):
                            if w > 1e-4 and i >= 0:
                                xb = bm.map(cl, hframes[i])
                                acc[xb] = acc.get(xb, 0) + w
                        inf = tuple(sorted(acc.items(), key=lambda a: -a[1])[:4])
                        s = sum(w for _, w in inf)
                        inf = tuple((b_, w / s) for b_, w in inf)
                    key = (tuple(round(c, 5) for c in p), tuple(round(c, 3) for c in n),
                           tuple(round(c, 5) for c in v['uv']), inf)
                    if key not in index:
                        index[key] = len(verts)
                        ln = max(1e-6, sum(c * c for c in n) ** 0.5)
                        verts.append(((p[0] * SCALE, p[1] * SCALE, -p[2] * SCALE),
                                      (n[0] / ln, n[1] / ln, -n[2] / ln), tuple(v['uv']), inf))
                    local.append(index[key])
                for a, b_, c in dff.strip_tris(b):
                    t = (local[a], local[b_], local[c])
                    if len(set(t)) == 3:
                        tris.append(t)
            out.append((mat['tex'], verts, tris))
    return out


def orient(verts, tris, sign):
    """Wind every triangle so (b-a)x(c-a) . vertex normal has the given sign (Xbox convention)."""
    res = []
    for a, b, c in tris:
        pa, pb, pc = verts[a][0], verts[b][0], verts[c][0]
        u = [pb[i] - pa[i] for i in range(3)]
        w = [pc[i] - pa[i] for i in range(3)]
        cr = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
        n = [verts[a][1][i] + verts[b][1][i] + verts[c][1][i] for i in range(3)]
        d = sum(cr[i] * n[i] for i in range(3))
        res.append((a, b, c) if d * sign >= 0 else (a, c, b))
    return res


def stripify(tris):
    """Join triangles into one strip (even positions keep the winding, degenerates between runs)."""
    s = []
    for a, b, c in tris:
        if len(s) >= 2:
            # continue the strip when the triangle shares the last edge with the right parity
            for x, y, z in ((a, b, c), (b, c, a), (c, a, b)):
                pos = len(s) - 2
                if pos % 2 == 0 and (s[-2], s[-1]) == (x, y) or pos % 2 == 1 and (s[-2], s[-1]) == (y, x):
                    s.append(z)
                    break
            else:
                s += [s[-1], a]
                if len(s) % 2 == 0:
                    s.append(a)
                s += [b, c]
            continue
        s = [a, b, c]
    return s


def strip_sign(o):
    """Winding sign of the template's strips (+1: even triangles counter-clockwise around the normal)."""
    fmt, cnt, data = o['vb'][0]
    st = STRIDE[fmt]
    s = o['mesh']['strip']
    tot = 0
    for k in range(min(len(s), 4000) - 2):
        i = s[k:k + 3]
        if len(set(i)) < 3 or max(i) >= cnt:
            continue
        p = [struct.unpack_from('<3f', data, st * j) for j in i]
        n = [struct.unpack_from('<3f', data, st * j + 12) for j in i]
        u = [p[1][x] - p[0][x] for x in range(3)]
        w = [p[2][x] - p[0][x] for x in range(3)]
        cr = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
        d = sum(cr[x] * (n[0][x] + n[1][x] + n[2][x]) for x in range(3))
        tot += (1 if d > 0 else -1) * (1 if k % 2 == 0 else -1)
    return 1 if tot > 0 else -1


def build_object(name, tpl, texhash, verts, tris, sign):
    """Skinned 0x9b object: one material from the template, one batch (and vertex buffer) per vertex format."""
    m0 = tpl['mesh']
    w8 = struct.unpack('<%dI' % (len(m0['8e']) // 4), m0['8e'])
    flags = w8[3]
    single = tpl['kind'] == 0x79 or not any(t[0] == SPHERE for t in m0['tex'])
    tex = [(texhash, 0x10000001)] if single else [(SPHERE, 0x10000001), (texhash, 0x10000001)]
    stages = (0xffff0000, 0xffffffff) if single else (0x00000001, 0xffffffff)
    # bone palette in order of first use
    pal = []
    for v in verts:
        for b, _ in v[3]:
            if b not in pal:
                pal.append(b)
    pidx = {b: k for k, b in enumerate(pal)}
    groups = {0xe: [], 0xf: [], 0x10: []}
    fmt_of = []
    for v in verts:
        n = len(v[3])
        f = 0xe if n <= 2 else 0xf if n == 3 else 0x10
        fmt_of.append(f)
    order = {}
    for i, v in enumerate(verts):
        order[i] = len(groups[fmt_of[i]])
        groups[fmt_of[i]].append(i)
    # a triangle goes to the batch of its "widest" vertex; vertices of other formats are promoted (copied) into it
    bt = {0xe: [], 0xf: [], 0x10: []}
    for t in tris:
        bt[max(fmt_of[i] for i in t)].append(t)
    vb, strips, cmds = [], [], []
    for f in (0xe, 0xf, 0x10):
        if not bt[f]:
            continue
        local, vl = {}, []
        for t in bt[f]:
            for i in t:
                if i not in local:
                    local[i] = len(vl)
                    vl.append(i)
        st = stripify(orient(verts, bt[f], sign))
        st = [local[i] for i in st]
        data = bytearray()
        nw = {0xe: 2, 0xf: 3, 0x10: 4}[f]
        for i in vl:
            p, nrm, uv, inf = verts[i]
            inf = list(inf) + [(inf[-1][0], 0.0)] * (nw - len(inf))
            data += struct.pack('<3f3f2f', *p, *nrm, *uv)
            data += struct.pack('<%df' % (nw - 1), *[w for _, w in inf[:nw - 1]])
            idx = [pidx[b] for b, _ in inf] + [0] * (4 - nw if f != 0xe else 0)
            data += struct.pack('<%dH' % len(idx), *idx)
        assert len(data) == len(vl) * STRIDE[f]
        vb.append((f, len(vl), bytes(data)))
        cmds += [0x1a, 0x20000, *stages, 0xb, f, 0x11, len(st), len(vl) << 16]
        strips += st
    e8 = [3, 0, 4, flags, 0x15, 0, 0x16, 0] + cmds
    mesh = {'name': name.encode('latin1'), 'tex': tex, 'mat': [m0['mat'][0]], '8e_a': 4 + 3 * len(vb),
            '8e': struct.pack('<%dI' % len(e8), *e8), 'strip': strips, 'tail': 0}
    cloth = 'VET' in tpl['mesh']['name'].decode('latin1') and 'MRF' in tpl['mesh']['name'].decode('latin1')
    p7e = [struct.pack('<4I', *[crc(b)] * 4) + struct.pack('<I', int(b in ANCHOR and not cloth)) for b in pal]
    return {'kind': 0x9b, 'id': crc(name), 'obj': None, 'hdr': bytes(16) + struct.pack('<I', 2), 'mesh': mesh,
            'vbsize': sum(len(x[2]) for x in vb), 'vb': vb, '7e': p7e, 'end': 0}


def allowed_bones(players, fig):
    """Bones of the skinned palettes of every original player model (+ the eye bones, animated too)."""
    import glob
    from pak import Pak
    hmap = {crc(n): n for n in fig}
    res = {'B_oeil_D_02', 'B_oeil_G_02'}
    for w in glob.glob(os.path.join(players, '*.wad')):
        p = Pak(open(w, 'rb'), 0)
        for name, blk, dd, ww in p.entries:
            if name.endswith('.ooo') and blk < p.cnt:
                for o in read_ooo(p.data(blk))['objs']:
                    if o['kind'] == 0x9b:
                        res |= {hmap[h] for h in (struct.unpack_from('<I', x)[0] for x in o['7e']) if h in hmap}
    return res


def convert(ps2dir, xdir, figpath, outdir, tag='Federer', players=None):
    fig = read_fig(figpath)
    os.makedirs(outdir, exist_ok=True)
    tpl_file = read_ooo(open(os.path.join(xdir, 'PlayerLod00.ooo'), 'rb').read())
    tpls = {}
    for o in tpl_file['objs']:
        nm = o['mesh']['name'].decode('latin1')
        tpls.setdefault(nm, o)
    byprefix = lambda p: next(o for n, o in tpls.items() if n.startswith(p))
    face = set()
    hmap = {crc(n): n for n in fig}
    for o in tpl_file['objs']:
        nm = o['mesh']['name'].decode('latin1')
        if o['kind'] == 0x9b and ('VSG' in nm or 'CIL' in nm):
            face |= {hmap[struct.unpack_from('<I', x)[0]] for x in o['7e'] if struct.unpack_from('<I', x)[0] in hmap}
        if o['kind'] == 0x79:
            face.add(hmap.get(struct.unpack_from('<I', o['hdr'])[0], 'B_tête'))
    sign = strip_sign(byprefix('M_MRF_JMB_D'))
    allowed = allowed_bones(players, fig) if players else None
    textures, texhash = {}, {}
    report = {}
    for lod, xlod in (('lod01', 'PlayerLod00'), ('lod02', 'PlayerLod01')):
        bm = BoneMap(fig, sorted(face), allowed)
        objs, used = [], {}
        for part in PARTS:
            path = os.path.join(ps2dir, '%s_%s_PS2.DP2' % (lod, part))
            cl = dff.read_clump(open(path, 'rb').read())
            for tex, verts, tris in part_meshes(cl, bm):
                if not tris:
                    continue
                tpl = byprefix(kind_of(tex))
                key = tex.lower()
                if key not in texhash:
                    texhash[key] = crc('%s/%s' % (tag, key))
                used[key] = used.get(key, 0) + 1
                name = '%s_%s_%s_%d' % (tag, part, tex, used[key])
                if 'racket' in key:
                    name = '_RAQUETTE' if key == 'racket00' else name
                objs.append(build_object(name, tpl, texhash[key], verts, tris, sign))
                textures[key] = tex
        # palette flag (Game 0x85310/0x86b00/0x86b60): only flag-0 entries go into the model's merged bone list,
        # every palette entry is then looked up there (not found -> 0xffff, vertices thrown away). Flag 1 = bone
        # already contributed by an earlier object: first appearance 0, the rest 1, as in the original models.
        seen = set()
        for o in objs:
            new = []
            for x in o['7e']:
                h = x[:4]
                new.append(x[:16] + struct.pack('<I', int(h in seen)))
                seen.add(h)
            o['7e'] = new
        out = {'total': 1, 'objs': objs, 'end': 0}
        open(os.path.join(outdir, xlod + '.ooo'), 'wb').write(write_ooo(out))
        report[xlod] = [(o['mesh']['name'].decode(), sum(c for _, c, _ in o['vb']), len(o['mesh']['strip'])) for o in objs]
        report[xlod + ' bones'] = {k: v for k, v in bm.log.items() if norm(k) != norm(v)}
    # Tex.pak: the PS2 PNGs (DXT3 when they have alpha, else DXT1) + the shared sphere texture
    ents = []
    for key in sorted(textures):
        img = Image.open(os.path.join(ps2dir, key + '.png')).convert('RGBA')
        a = np.asarray(img)[:, :, 3]
        bpp = 8 if a.min() < 128 and a.max() > a.min() else 4
        if bpp == 4:
            img.putalpha(255)
        # skin / face / clothes: on Xbox the alpha is the strength of the reflection (2nd stage, sphere texture);
        # same level as the original players (mean alpha of their textures), else he shines much more than the rest
        refl = next((v for k, v in REFLECT.items() if k in key), None)
        if refl is not None:
            img.putalpha(refl)
            bpp = 8
        data, mips = encode(img, bpp)
        ents.append({'type': 0x10000001, 'hash': texhash[key], 'w': img.size[0], 'h': img.size[1], 'bpp': bpp,
                     'mips': mips, 'extra': [0, 0], 'data': data})
        report.setdefault('tex', []).append((key, img.size, bpp, int(a.min()), int(a.max())))
    sph = [e for e in read_texpak(open(os.path.join(xdir, 'Tex.pak'), 'rb').read()) if e['hash'] == SPHERE]
    open(os.path.join(outdir, 'Tex.pak'), 'wb').write(write_texpak(ents + sph))
    return report


if __name__ == '__main__':
    rep = convert(*sys.argv[1:])
    for k, v in rep.items():
        print(k)
        for x in (v.items() if isinstance(v, dict) else v):
            print('   ', x)
