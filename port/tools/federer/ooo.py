# Xbox Top Spin model files (.ooo inside the player WADs: PlayerLod00.ooo / PlayerLod01.ooo).
# Read with Game.xbe 0x865b0 (file), 0x86d70 (object 0x1234569b), 0x6bd10 (object 0x12345679), 0x6acd0 (mesh),
# 0x6ab10 (vertex buffers). Every section starts with a tag 0x123456xx + u32.
#
# file   : tag 7c, u32 nobj, "VertexBufSize" (13 bytes), u32 total vertex bytes, nobj x u32 object tag,
#          objects, tag 94 + u32 0
# 9b     : tag, u32 id, 20 bytes, mesh, vbufs, tag 7e + u32 n + n*20 bytes, tag 94 + u32 0
# 79     : tag, u32 id, 20 bytes, mesh, tag 95 + u32 + 24 bytes (bounding box min/max), vbufs, tag 94 + u32 0
# mesh   : "OBJECT_NAME" (11) + u32 len + name, tag 8b + u32 n + n*(u32 type, u32 texture hash),
#          tag 8c + u32 n + n*108 bytes (materials, 'PAM-MA2' at +0x54), tag 8e + u32 + u32 size + size bytes,
#          tag 84 + u32 n + n*u16 (triangle strip), u32
# vbufs  : "VertexBufSize" + u32, tag 97 + u32 n, n x (tag a1 + u32 count + u32 format + count*stride)
import struct

# material record: 0x54 bytes + magic[8] at +0x54; its size depends on the magic (Game 0x6f6d0 reads 0x70 and seeks back)
MATSIZE = {b'PAM-MAT\x00': 0x68, b'PAM-MA2\x00': 0x6c, b'PAM-MA3\x00': 0x70}


def read_mat(r):
    magic = r.d[r.o + 0x54:r.o + 0x5c]
    return r.raw(MATSIZE.get(magic, 0x54))
TAG = lambda b: 0x12345600 | b
# vertex format id -> stride (Game 0x228518)
STRIDE = {0x0: 32, 0x10000: 68, 0xd: 32, 0xe: 40, 0xf: 48, 0x10: 52, 0x1000d: 68, 0x1000e: 76, 0x1000f: 84,
          0x10010: 88, 0x20000: 36, 0x17: 28, 0x40000: 40, 0x30000: 72, 0x60000: 44}


class R:
    def __init__(self, d, o=0):
        self.d, self.o = d, o

    def u32(self):
        v = struct.unpack_from('<I', self.d, self.o)[0]
        self.o += 4
        return v

    def raw(self, n):
        v = self.d[self.o:self.o + n]
        assert len(v) == n, 'short read at %x' % self.o
        self.o += n
        return v

    def tag(self, b):
        t = self.u32()
        assert t == TAG(b), 'expected tag %02x at %x, got %08x' % (b, self.o - 4, t)
        return self.u32()

    def lit(self, s):
        v = self.raw(len(s))
        assert v == s, 'expected %r at %x, got %r' % (s, self.o - len(s), v)


class W:
    def __init__(self):
        self.b = bytearray()

    def u32(self, v):
        self.b += struct.pack('<I', v)

    def raw(self, v):
        self.b += v

    def tag(self, b, v):
        self.u32(TAG(b))
        self.u32(v)


def read_mesh(r):
    m = {'name': None}
    if r.d[r.o:r.o + 11] == b'OBJECT_NAME':        # optional (Game 0x669f0 seeks back otherwise)
        r.lit(b'OBJECT_NAME')
        m['name'] = r.raw(r.u32())
    n = r.tag(0x8b)
    m['tex'] = [struct.unpack_from('<II', r.raw(8)) for _ in range(n)]
    n = r.tag(0x8c)
    m['mat'] = [read_mat(r) for _ in range(n)]
    m['8e_a'] = r.tag(0x8e)
    m['8e'] = r.raw(r.u32())
    n = r.tag(0x84)
    m['strip'] = list(struct.unpack('<%dH' % n, r.raw(2 * n)))
    m['tail'] = r.u32()
    return m


def write_mesh(w, m):
    if m['name'] is not None:
        w.raw(b'OBJECT_NAME')
        w.u32(len(m['name']))
        w.raw(m['name'])
    w.tag(0x8b, len(m['tex']))
    for a, b in m['tex']:
        w.raw(struct.pack('<II', a, b))
    w.tag(0x8c, len(m['mat']))
    for x in m['mat']:
        assert len(x) == MATSIZE.get(x[0x54:0x5c], 0x54)
        w.raw(x)
    w.tag(0x8e, m['8e_a'])
    w.u32(len(m['8e']))
    w.raw(m['8e'])
    w.tag(0x84, len(m['strip']))
    w.raw(struct.pack('<%dH' % len(m['strip']), *m['strip']))
    w.u32(m['tail'])


def read_vbufs(r):
    size = None
    if r.d[r.o:r.o + 13] == b'VertexBufSize':      # optional
        r.lit(b'VertexBufSize')
        size = r.u32()
    n = r.tag(0x97)
    vb = []
    for _ in range(n):
        cnt = r.tag(0xa1)
        fmt = r.u32()
        vb.append((fmt, cnt, r.raw(cnt * STRIDE[fmt])))
    return size, vb


def write_vbufs(w, vb, size=True):
    if size is not None:
        w.raw(b'VertexBufSize')
        w.u32(sum(len(x[2]) for x in vb))
    w.tag(0x97, len(vb))
    for fmt, cnt, data in vb:
        assert len(data) == cnt * STRIDE[fmt]
        w.tag(0xa1, cnt)
        w.u32(fmt)
        w.raw(data)


def read_ooo(d):
    r = R(d)
    n = r.tag(0x7c)
    total = None
    if d[r.o:r.o + 13] == b'VertexBufSize':
        r.lit(b'VertexBufSize')
        total = r.u32()
    kinds = [r.u32() for _ in range(n)]
    objs = []
    for k in kinds:
        o = {'kind': k & 0xff}
        o['id'] = r.tag(k & 0xff)
        o['obj'] = None
        if k == TAG(0x79) and r.d[r.o:r.o + 8] == b'PAM-OBJ\x00':    # optional 0x88-byte block (Game 0x6f820)
            o['obj'] = r.raw(0x88)
        o['hdr'] = r.raw(20)
        o['mesh'] = read_mesh(r)
        if k == TAG(0x79):
            o['95_a'] = r.tag(0x95)
            o['bbox'] = r.raw(24)
            o['vbsize'], o['vb'] = read_vbufs(r)
        elif k == TAG(0x9b):
            o['vbsize'], o['vb'] = read_vbufs(r)
            n7 = r.tag(0x7e)
            o['7e'] = [r.raw(20) for _ in range(n7)]
        else:
            raise ValueError('object kind %08x' % k)
        o['end'] = r.tag(0x94)
        objs.append(o)
    end = r.tag(0x94)
    assert r.o == len(d), 'trailing bytes %x/%x' % (r.o, len(d))
    return {'total': total, 'objs': objs, 'end': end}


def write_ooo(f):
    w = W()
    w.tag(0x7c, len(f['objs']))
    if f['total'] is not None:
        w.raw(b'VertexBufSize')
        w.u32(sum(len(x[2]) for o in f['objs'] for x in o['vb']))
    for o in f['objs']:
        w.u32(TAG(o['kind']))
    for o in f['objs']:
        w.tag(o['kind'], o['id'])
        if o.get('obj'):
            w.raw(o['obj'])
        w.raw(o['hdr'])
        write_mesh(w, o['mesh'])
        if o['kind'] == 0x79:
            w.tag(0x95, o['95_a'])
            w.raw(o['bbox'])
            write_vbufs(w, o['vb'], o['vbsize'])
        else:
            write_vbufs(w, o['vb'], o['vbsize'])
            w.tag(0x7e, len(o['7e']))
            for x in o['7e']:
                w.raw(x)
        w.tag(0x94, o['end'])
    w.tag(0x94, f['end'])
    return bytes(w.b)




