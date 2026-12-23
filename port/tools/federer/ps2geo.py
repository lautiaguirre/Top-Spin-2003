# RenderWare 3.7 PS2 native geometry (Top Spin PS2 .DP2 = RW clump) -> plain vertices/triangles.
# Native data STRUCT: u32 platform (4), then per mesh: u32 size, u32 noPointers, DMA chain (cnt/ref/ret tags, each
# with 2 VIF words). The VIF stream unpacks every batch's attributes interleaved in VU memory (STCYCL wl=1 cl=N:
# one qword per vertex per attribute): slot = VU address % N.
import struct

VER = 0x1c020037


def vif_stream(d, base, size):
    """Concatenated VIF stream of one mesh's DMA chain."""
    out = bytearray()
    q = base
    while q < base + size:
        lo, addr = struct.unpack_from('<II', d, q)
        qwc, tid = lo & 0xffff, (lo >> 28) & 7
        out += d[q + 8:q + 16]
        if tid == 3 or tid == 0:            # ref/refe: data elsewhere in the mesh buffer
            out += d[base + addr * 16:base + addr * 16 + qwc * 16]
            q += 16
        else:                               # cnt/next/ret/end: data follows the tag
            out += d[q + 16:q + 16 + qwc * 16]
            q += 16 + qwc * 16
            if tid in (6, 7):
                break
    return bytes(out)


ELEM = {(0, 0): 4, (1, 0): 8, (2, 0): 12, (3, 0): 16, (0, 1): 2, (1, 1): 4, (2, 1): 6, (3, 1): 8,
        (0, 2): 1, (1, 2): 2, (2, 2): 3, (3, 2): 4, (3, 3): 2}


def unpacks(s):
    """[(batch, vu_addr, vn, vl, num, unsigned, bytes)] from a VIF stream; batch increases at every MSCAL."""
    res, p, batch, cl, wl = [], 0, 0, 1, 1
    while p + 4 <= len(s):
        c = struct.unpack_from('<I', s, p)[0]
        p += 4
        cmd = (c >> 24) & 0x7f
        imm = c & 0xffff
        if cmd & 0x60 == 0x60:
            vn, vl = (cmd >> 2) & 3, cmd & 3
            num = (c >> 16) & 0xff or 256
            n = ELEM[(vn, vl)] * num
            n = (n + 3) & ~3
            res.append((batch, c & 0x3ff, vn, vl, num, bool(c & 0x4000), s[p:p + n], (cl, wl)))
            p += n
        elif cmd == 1:
            cl, wl = imm & 0xff, imm >> 8
        elif cmd in (0x14, 0x15, 0x17):
            batch += 1
        elif cmd in (0x30, 0x31):
            p += 16
        elif cmd == 0x20:
            p += 4
        elif cmd in (0x50, 0x51):
            p += (imm or 65536) * 16
        elif cmd == 0x4a:
            p += ((c >> 16) & 0xff or 256) * 8
    return res
