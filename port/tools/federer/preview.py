# Software render of an Xbox player model (.ooo + Tex.pak) in bind pose: front and side views, textured,
# alpha tested, simple diffuse light.   python -I preview.py PlayerLod00.ooo Tex.pak out.png
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ooo import read_ooo, STRIDE
from tex import read_texpak, decode_level, Image, np

W, H = 520, 1000


def triangles(o):
    """[(positions (n,3), normals, uvs, tri index array, texture hash)] per batch."""
    m = o['mesh']
    w = struct.unpack('<%dI' % (len(m['8e']) // 4), m['8e'])
    res, k, si, vbi, stage, cur = [], 0, 0, -1, None, None
    while k < len(w):
        c = w[k]
        if c == 0x1a:
            stage = w[k + 2] & 0xffff
            k += 2 + (w[k + 1] >> 16)
        elif c == 0xb:
            vbi += 1
            k += 2
        elif c == 0x11:
            n = w[k + 1]
            base = w[k + 2] & 0xffff
            fmt, cnt, data = o['vb'][max(vbi, 0)]
            st = STRIDE[fmt]
            a = np.frombuffer(data, np.float32).reshape(cnt, st // 4)
            s = m['strip'][si:si + n]
            si += n
            tris = [(s[j], s[j + 1], s[j + 2]) if j % 2 == 0 else (s[j + 1], s[j], s[j + 2])
                    for j in range(n - 2) if len({s[j], s[j + 1], s[j + 2]}) == 3]
            th = m['tex'][stage][0] if stage is not None and stage < len(m['tex']) else None
            if tris:
                res.append((a[:, 0:3], a[:, 3:6], a[:, 6:8], np.array(tris), th))
            k += 3
        else:
            k += 2
    return res


def render(objs, texs, yaw):
    img = np.full((H, W, 3), 70, np.float32)
    zb = np.full((H, W), 1e9, np.float32)
    c, s = np.cos(yaw), np.sin(yaw)
    light = np.array([0.4, 0.5, -0.75])
    light /= np.linalg.norm(light)
    for o in objs:
        for pos, nrm, uv, tris, th in triangles(o):
            x = pos[:, 0] * c + pos[:, 2] * s
            z = -pos[:, 0] * s + pos[:, 2] * c
            n = np.stack([nrm[:, 0] * c + nrm[:, 2] * s, nrm[:, 1], -nrm[:, 0] * s + nrm[:, 2] * c], 1)
            sx = W / 2 + x * 5.0
            sy = H - 40 - pos[:, 1] * 5.0
            tex = texs.get(th)
            for t in tris:
                xs, ys = sx[t], sy[t]
                x0, x1 = int(max(0, np.floor(xs.min()))), int(min(W - 1, np.ceil(xs.max())))
                y0, y1 = int(max(0, np.floor(ys.min()))), int(min(H - 1, np.ceil(ys.max())))
                if x1 < x0 or y1 < y0:
                    continue
                gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
                d = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
                if abs(d) < 1e-9:
                    continue
                l0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / d
                l1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / d
                l2 = 1 - l0 - l1
                ins = (l0 >= 0) & (l1 >= 0) & (l2 >= 0)
                if not ins.any():
                    continue
                zz = l0 * z[t[0]] + l1 * z[t[1]] + l2 * z[t[2]]
                sub = zb[y0:y1 + 1, x0:x1 + 1]
                ok = ins & (zz < sub)
                if tex is not None:
                    u = l0 * uv[t[0], 0] + l1 * uv[t[1], 0] + l2 * uv[t[2], 0]
                    v = l0 * uv[t[0], 1] + l1 * uv[t[1], 1] + l2 * uv[t[2], 1]
                    th_, tw_ = tex.shape[:2]
                    px = tex[(np.floor(v * th_).astype(int)) % th_, (np.floor(u * tw_).astype(int)) % tw_]
                    ok &= px[..., 3] > 100
                    col = px[..., :3].astype(np.float32)
                else:
                    col = np.full(gx.shape + (3,), 200.0)
                nn = l0[..., None] * n[t[0]] + l1[..., None] * n[t[1]] + l2[..., None] * n[t[2]]
                nn /= np.maximum(np.linalg.norm(nn, axis=-1, keepdims=True), 1e-6)
                sh = 0.45 + 0.65 * np.abs(nn @ light)
                sub[ok] = zz[ok]
                img[y0:y1 + 1, x0:x1 + 1][ok] = np.clip(col[ok] * sh[ok][:, None], 0, 255)
    return img.astype(np.uint8)


def main(ooo_path, pak_path, out, crop=None):
    f = read_ooo(open(ooo_path, 'rb').read())
    texs = {e['hash']: decode_level(e['data'], e['w'], e['h'], e['bpp']) for e in
            read_texpak(open(pak_path, 'rb').read())}
    views = [render(f['objs'], texs, a) for a in (0.0, np.pi, -np.pi / 2)]
    im = Image.fromarray(np.concatenate(views, 1))
    if crop:   # close-up of the head
        im2 = Image.fromarray(np.concatenate([v[40:200, 160:360] for v in views[:1]], 1)).resize((600, 480), Image.LANCZOS)
        im2.save(out.replace('.png', '_cara.png'))
    im.save(out)


if __name__ == '__main__':
    main(*sys.argv[1:4], crop=True)
