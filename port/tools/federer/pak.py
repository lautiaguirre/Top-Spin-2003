# Shared read-only helpers for the PS2 BIGWAD (PAM_PAK) inside the ISO.
import struct, zlib
ISO_BIGWAD_LBA = 1006439

class Pak:
    def __init__(self, f, base):
        self.f, self.base = f, base
        f.seek(base); h = f.read(0x10000)
        cnt, ne = struct.unpack('<HH', h[8:12]); ns, ds = struct.unpack('<II', h[0xC:0x14])
        if len(h) < ds:
            f.seek(base); h = f.read(ds)
        self.cnt, self.ne = cnt, ne
        e0 = 0x24 + 8 * cnt
        self.tab = [struct.unpack('<II', h[0x24 + 8*k:0x2c + 8*k]) for k in range(cnt)]
        ws = [struct.unpack('<6I', h[e0 + 24*k:e0 + 24*k + 24]) for k in range(ne)]
        best = None
        for ni in range(ds - ns - 8, ds - ns + 1):
            nt = h[ni:ds]
            ok = sum(1 for w in ws if 0 <= w[2] < len(nt) and (w[2] == 0 or nt[w[2] - 1] == 0))
            if best is None or ok > best[0]:
                best = (ok, ni)
        ni = best[1]
        nt = h[ni:ds]
        self.entries = []
        for k in range(ne):
            w = struct.unpack('<6I', h[e0 + 24*k:e0 + 24*k + 24])
            o = w[2]
            e = nt.find(b'\0', o)
            name = nt[o:e].decode('latin1') if 0 <= o < len(nt) and e > 0 else '?'
            self.entries.append((name, w[1] & 0xffff, w[4], w))
    def raw(self, blk):
        size, off = self.tab[blk]
        if off in (0xFFFFFFFF, 0xC0000000):
            return None
        self.f.seek(self.base + off)
        return self.f.read(size)
    def data(self, blk):
        r = self.raw(blk)
        if r is None:
            return None
        if r[:8] != b'PAM-ZLB\x00':
            return r
        n = struct.unpack('<I', r[8:12])[0]
        offs = [struct.unpack('<I', r[36 + 4*k:40 + 4*k])[0] for k in range(n)]
        out = b''
        for o in offs:
            out += zlib.decompressobj().decompress(r[o:])
        return out
    def find(self, name, d=None):
        for e in self.entries:
            if e[0].lower() == name.lower() and (d is None or e[2] == d):
                return e


