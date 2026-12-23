# Xbox Top Spin player texture packs (Tex.pak inside the player WADs).
# Tex.pak: u32 magic 0x1234569f, u32 count, count x 9 u32 (type 0x10000001, name hash, data offset, width, height,
# bits per pixel (4 = DXT1, 8 = DXT3), mip levels, 0, 0), then the data: every level linear (not swizzled),
# blocks of 4x4 (DXT1 8 bytes, DXT3 16 bytes), smallest levels padded to one block.
import io, os, site, struct, sys
sys.path.append(site.getusersitepackages())
import numpy as np
from PIL import Image

MAGIC = 0x1234569f
DXT5 = True      # bpp 8 textures of the player packs are DXT5 (interpolated alpha), not DXT3


def read_texpak(d):
    assert struct.unpack_from('<I', d, 0)[0] == MAGIC
    n = struct.unpack_from('<I', d, 4)[0]
    ents = [list(struct.unpack_from('<9I', d, 8 + 36 * k)) for k in range(n)]
    offs = sorted(e[2] for e in ents) + [len(d)]
    res = []
    for e in ents:
        end = offs[offs.index(e[2]) + 1]
        res.append({'type': e[0], 'hash': e[1], 'w': e[3], 'h': e[4], 'bpp': e[5], 'mips': e[6], 'extra': e[7:9],
                    'data': d[e[2]:end]})
    return res


def level_size(w, h, bpp):
    return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * (8 if bpp == 4 else 16)


def write_texpak(ents):
    hdr = struct.pack('<II', MAGIC, len(ents))
    table, blobs = b'', b''
    # data packed right after the table, no padding (as in the originals)
    pos = 8 + 36 * len(ents)
    for e in ents:
        table +=struct.pack('<9I', e['type'], e['hash'], pos, e['w'], e['h'], e['bpp'], e['mips'], *e['extra'])
        blobs += e['data']
        pos += len(e['data'])
    return hdr + table + blobs


def decode_level(data, w, h, bpp):
    """DXT1/DXT3 level -> (h, w, 4) uint8."""
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    n = bw * bh
    if bpp == 8:
        a = np.frombuffer(data, np.dtype([('a', '<u8'), ('c0', '<u2'), ('c1', '<u2'), ('i', '<u4')]), n)
    else:
        a = np.frombuffer(data, np.dtype([('c0', '<u2'), ('c1', '<u2'), ('i', '<u4')]), n)
    c0, c1 = a['c0'].astype(np.int32), a['c1'].astype(np.int32)
    p0, p1 = _rgb(c0), _rgb(c1)
    four = (c0 > c1)[:, None]
    p2 = np.where(four, (2 * p0 + p1) / 3, (p0 + p1) / 2)
    p3 = np.where(four, (p0 + 2 * p1) / 3, 0)
    pal = np.stack([p0, p1, p2, p3], 1)
    alp = np.full((n, 4), 255.0)
    if bpp == 4:
        alp[:, 3] = np.where(four[:, 0], 255, 0)
    idx = (a['i'][:, None] >> (2 * np.arange(16, dtype=np.uint32))) & 3
    rgb = np.take_along_axis(pal, idx[:, :, None].astype(np.int64), 1)
    al = np.take_along_axis(alp, idx.astype(np.int64), 1)
    if bpp == 8 and DXT5:
        raw = a['a']
        a0 = (raw & 0xff).astype(np.float64)
        a1 = ((raw >> 8) & 0xff).astype(np.float64)
        bits = raw >> 16
        k = ((bits[:, None] >> (3 * np.arange(16, dtype=np.uint64))) & 7).astype(np.int64)
        big = (a0 > a1)[:, None]
        pal8 = np.stack([a0, a1] + [((7 - j) * a0 + j * a1) / 7 for j in range(1, 7)], 1)
        pal6 = np.stack([a0, a1] + [((5 - j) * a0 + j * a1) / 5 for j in range(1, 5)] +
                        [np.zeros_like(a0), np.full_like(a0, 255)], 1)
        al = np.where(big, np.take_along_axis(pal8, k, 1), np.take_along_axis(pal6, k, 1))
    elif bpp == 8:
        al = ((a['a'][:, None] >> (4 * np.arange(16, dtype=np.uint64))) & 15).astype(np.float64) * 17
    px =np.concatenate([rgb, al[:, :, None]], -1).reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4)
    return np.clip(px.reshape(bh * 4, bw * 4, 4)[:h, :w], 0, 255).astype(np.uint8)


def to_image(e):
    return Image.fromarray(decode_level(e['data'], e['w'], e['h'], e['bpp']), 'RGBA')


# ---- encoder (numpy, endpoints = colour bounding box along the main diagonal, refined once) ----
def _565(c):
    c = np.clip(np.rint(c), 0, 255).astype(np.int32)
    return ((c[..., 0] * 31 + 127) // 255) << 11 | ((c[..., 1] * 63 + 127) // 255) << 5 | ((c[..., 2] * 31 + 127) // 255)


def _rgb(v):
    return np.stack([((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1).astype(np.float32)


def _blocks(a):
    h, w = a.shape[:2]
    return a.reshape(h // 4, 4, w // 4, 4, a.shape[2]).transpose(0, 2, 1, 3, 4).reshape(-1, 16, a.shape[2])


def _color_blocks(px):
    """px: (n,16,3) float -> (n,) u16 c0, c1, u32 indices (4-colour mode, c0 > c1)."""
    mean = px.mean(1, keepdims=True)
    cov = np.einsum('nki,nkj->nij', px - mean, px - mean)
    axis = np.ones((px.shape[0], 3), np.float32)
    for _ in range(4):
        axis = np.einsum('nij,nj->ni', cov, axis)
        axis /= np.maximum(np.linalg.norm(axis, axis=1, keepdims=True), 1e-6)
    t = np.einsum('nki,ni->nk', px - mean, axis)
    lo = mean[:, 0] + axis * t.min(1, keepdims=True)
    hi = mean[:, 0] + axis * t.max(1, keepdims=True)
    c0, c1 = _565(hi), _565(lo)
    swap = c0 < c1
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    p0, p1 = _rgb(c0), _rgb(c1)
    pal = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 1)
    dist = ((px[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1)
    idx = dist.argmin(-1).astype(np.uint32)
    idx = np.where((c0 == c1)[:, None], 0, idx)
    bits = (idx << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32)
    return c0.astype(np.uint16), c1.astype(np.uint16), bits


def encode_level(img, bpp):
    a = np.asarray(img.convert('RGBA'), np.float32)
    h, w = a.shape[:2]
    ph, pw = max(4, (h + 3) // 4 * 4), max(4, (w + 3) // 4 * 4)
    if (ph, pw) != (h, w):
        a = np.pad(a, ((0, ph - h), (0, pw - w), (0, 0)), mode='edge')
    b = _blocks(a)
    c0, c1, bits = _color_blocks(b[:, :, :3])
    out = np.zeros(len(b), [('a', '<u8'), ('c0', '<u2'), ('c1', '<u2'), ('i', '<u4')] if bpp == 8 else
                   [('c0', '<u2'), ('c1', '<u2'), ('i', '<u4')])
    out['c0'], out['c1'], out['i'] = c0, c1, bits
    if bpp == 8:
        al = np.clip(np.rint(b[:, :, 3] * 15 / 255), 0, 15).astype(np.uint64)
        out['a'] = (al << (4 * np.arange(16, dtype=np.uint64))).sum(1)
    return out.tobytes()


def encode_dxt5(img):
    """One DXT5 level (interpolated alpha: endpoints = block min/max, 8-value mode)."""
    a = np.asarray(img.convert('RGBA'), np.float32)
    h, w = a.shape[:2]
    ph, pw = max(4, (h + 3) // 4 * 4), max(4, (w + 3) // 4 * 4)
    if (ph, pw) != (h, w):
        a = np.pad(a, ((0, ph - h), (0, pw - w), (0, 0)), mode='edge')
    b = _blocks(a)
    c0, c1, bits = _color_blocks(b[:, :, :3])
    al = b[:, :, 3]
    a0, a1 = np.rint(al.max(1)).astype(np.int64), np.rint(al.min(1)).astype(np.int64)
    pal = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) / 7 for k in range(1, 7)], 1).astype(np.float32)
    idx = np.abs(al[:, :, None] - pal[:, None, :]).argmin(-1).astype(np.uint64)
    idx = np.where((a0 == a1)[:, None], 0, idx)
    abits = (idx << (3 * np.arange(16, dtype=np.uint64))).sum(1)
    out = np.zeros(len(b), [('a0', 'u1'), ('a1', 'u1'), ('ai', '<u2', 3), ('c0', '<u2'), ('c1', '<u2'), ('i', '<u4')])
    out['a0'], out['a1'] = a0, a1
    out['ai'] = np.stack([(abits >> (16 * k)) & 0xffff for k in range(3)], 1).astype(np.uint16)
    out['c0'], out['c1'], out['i'] = c0, c1, bits
    return out.tobytes()


def encode(img, bpp, mips=None):
    """All mip levels (box filtered) down to 1x1, as the Xbox packs store them."""
    w, h = img.size
    n = 1
    while (w >> n) or (h >> n):
        n += 1
    mips = mips or n
    data = b''
    cur = img.convert('RGBA')
    for k in range(mips):
        lw, lh = max(1, w >> k), max(1, h >> k)
        if k:
            cur = img.convert('RGBA').resize((lw, lh), Image.BOX)
        data += encode_dxt5(cur) if bpp == 8 and DXT5 else encode_level(cur, bpp)
    return data, mips
