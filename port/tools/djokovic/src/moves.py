# Djokovic's own way of moving and hitting (GamePart.wad: Arts\Player.art + Behaviors\Player.adb), from the user's video:
#   - forehand: compact, ends with the racket over the left shoulder, elbow high (never Nadal's lasso over the head)
#   - two-handed backhand: low base, both hands end beside the right ear with the racket head hanging behind the back
#   - run: leaning to the ball, racket at the waist pointing forward; low, wide ready position; slides only on clay, like everybody
# Same method as Nadal's (tools\nadal\src): new animations with free ids, new rules with a style that nobody uses ("Becker"; the
# port gives it to the Style number 116, see port\src\djokovic.cpp). Only what comes after the contact changes in the strokes.
import os, struct, sys
import numpy as np
from scipy.spatial.transform import Rotation as Ro
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(1, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'nadal', 'src'))
import anim, run
from lasso import cr, fk1, nrm, rmin, slerpR, smo
from importlib.util import module_from_spec, spec_from_file_location
_s = spec_from_file_location('nadal_moves', os.path.join(os.path.dirname(os.path.dirname(HERE)), 'nadal', 'src', 'moves.py'))
nadal = module_from_spec(_s); _s.loader.exec_module(nadal)
NID, contact, encode = nadal.NID, nadal.contact, nadal.encode

DRIVE = [417, 418, 419, 396,                                                       # Hewitt's own forehands
         267, 268, 269, 273, 274, 275, 276, 278, 281, 283, 285, 288, 290, 292, 294, 297, 299, 301, 306, 307,
         270, 272, 291, 937, 1007, 1004, 1005, 1008, 1009, 313, 939, 946]            # wide, on the run, stretched, high
REVES = [412, 413, 404, 415, 416]
RUNS = nadal.RUNS
LOW = [0, 1, 3, 4, 19, 20, 21, 22, 429]                                               # waiting and short steps: lower
CLAVE = 'Becker'

# seconds after contact: right hand from the neck (right, up, front) in cm, in the chest frame; racket direction (hand -> head)
K_DRIVE = [(.08, (30,  8, 50), (-.05, .55, .83)),
           (.16, (-2, 14, 44), (-.80, .35, .30)),
           (.24, (-15, 13, 30), (-.75, -.25, -.55)),
           (.34, (-17, 11, 24), (-.45, -.55, -.75)),
           (.50, (-15, 4, 25), (-.60, -.15, -.78)),
           (.66, (-10, -12, 29), (-.80, .45, -.30))]
K_REVES = [(.08, (12, -4, 48), (.40, .80, .40)),
           (.17, (27, 12, 36), (.40, .55, -.70)),
           (.26, (27, 19, 24), (.18, -.25, -.95)),
           (.38, (25, 19, 19), (.02, -.50, -.86)),
           (.54, (23, 10, 24), (-.10, .10, -.98)),
           (.70, (20, -10, 28), (-.30, .75, -.45))]


def chest(P):
    r = nrm((P[8] - P[12]) * [1, 0, 1]); u = np.array([0, 1., 0])
    return np.stack([r, u, np.cross(r, u)], 1)


def arm(R, T, par, ids, W, pole, Gend, tw=.6):
    """New rotations of the arm ids=(upper, fore, hand): wrist at W, elbow towards pole, hand with the world rotation Gend."""
    u, l, e = ids
    G, P = fk1(R, T, par)
    a1, a2 = T[l] / np.linalg.norm(T[l]), T[e] / np.linalg.norm(T[e])
    x1, x2 = run.limb(R, None, P[None], T[None], ids, W, pole, None, 0)
    g1 = rmin(G[u] @ a1, x1) @ G[u]
    g2 = g1 @ R[l]; g2 = rmin(g2 @ a2, x2) @ g2
    q = Ro.from_matrix(g2.T @ Gend).as_quat()                                       # the forearm takes part of the hand's twist
    t = 2 * np.arctan2(q[:3] @ a2, q[3]); t = (t + np.pi) % (2 * np.pi) - np.pi
    g2 = g2 @ Ro.from_rotvec(a2 * t * tw).as_matrix()
    return G[par[u]].T @ g1, g1.T @ g2, g2.T @ Gend


def legs(R, T, par, G0, P0, drop):
    """Lowers the pelvis; the feet stay where they were (knees bend)."""
    T[0] = T[0] - [0, drop, 0]
    for u, l, e in ((16, 17, 18), (21, 22, 23)):
        g, p = fk1(R, T, par)
        knee = P0[l] - .5 * (P0[u] + P0[e]); fr = chest(P0)[:, 2]
        x1, x2 = run.limb(R, None, p[None], T[None], (u, l, e), P0[e], nrm(knee) * min(np.linalg.norm(knee), 8) + fr * 3, None, 0)
        a1, a2 = T[l] / np.linalg.norm(T[l]), T[e] / np.linalg.norm(T[e])
        g1 = rmin(G0[u] @ a1, x1) @ G0[u]; g2 = rmin(G0[l] @ a2, x2) @ G0[l]
        R[u], R[l], R[e] = g[par[u]].T @ g1, g1.T @ g2, g2.T @ G0[e]


def swing(a, par, tc, keys, pole, two=False, drop=0., t0=.02, t1=.12, t2=.58, t3=.95):
    """Follow-through through `keys`; tc = contact in seconds. Returns local rotations and positions."""
    G, P = anim.fk(a, par)
    R, T = anim.qm(a.q).copy(), a.T.copy()
    c = int(round(tc * 30))
    off = G[c, 10].T @ (P[c, 25] - P[c, 10])
    K = G[c, 10].T @ G[c, 25]                                                      # racket in the hand
    Kg, og = G[c, 25].T @ G[c, 14], G[c, 25].T @ (P[c, 14] - P[c, 25])               # left hand on the handle
    prev = G[c, 25]
    for f in range(a.nf):
        t = f / 30 - tc
        if drop:
            Ko, oo = G[f, 10].T @ G[f, 25], G[f, 10].T @ (P[f, 25] - P[f, 10])
            legs(R[f], T[f], par, G[f], P[f], drop)
            g, p = fk1(R[f], T[f], par); R[f, 25] = g[10] @ Ko; T[f, 25] = p[10] + g[10] @ oo
        w = smo((t - t0) / (t1 - t0)) * (1 - smo((t - t2) / (t3 - t2)))
        if f < c or w <= 0:
            continue
        g, p = fk1(R[f], T[f], par); M = chest(p)
        dw = M @ nrm(cr(t, [k[0] for k in keys], [k[2] for k in keys]))
        W = p[5] + M @ cr(t, [k[0] for k in keys], [k[1] for k in keys])
        prev = rmin(prev[:, 2], dw) @ prev                                         # carried by the shortest turn from the last frame
        Gh = prev @ K.T
        Ko, oo = G[f, 10].T @ G[f, 25], G[f, 10].T @ (P[f, 25] - P[f, 10])
        old = R[f].copy()
        new = arm(R[f], T[f], par, (8, 9, 10), W, M @ nrm(np.array(pole)), Gh)
        for b, r in zip((8, 9, 10), new):
            R[f, b] = slerpR(old[b], r, w)
        g, p = fk1(R[f], T[f], par)
        R[f, 25] = g[10] @ slerpR(Ko, K, w); T[f, 25] = p[10] + g[10] @ (oo * (1 - w) + off * w)
        if two:
            Wl = T[f, 25] + R[f, 25] @ og
            new = arm(R[f], T[f], par, (12, 13, 14), Wl, M @ nrm(np.array([-.5, -.1, .85])), R[f, 25] @ Kg)
            for b, r in zip((12, 13, 14), new):
                R[f, b] = slerpR(old[b], r, w)
    return R, T


def corre(a, par):
    """Run: a little lower, more lean, racket hand beside the waist, the racket pointing forward."""
    return run.run(a, par, drop=4., lean=7., hand=(27, -31, 14), dirr=(-.12, .30, .95), pump=.6)


POLE_D, POLE_R, BASE = (.35, .75, .55), (.95, -.15, .30), 7.


def baja(a, par, drop):
    G, P = anim.fk(a, par)
    R, T = anim.qm(a.q).copy(), a.T.copy()
    for f in range(a.nf):
        Ko, oo = G[f, 10].T @ G[f, 25], G[f, 10].T @ (P[f, 25] - P[f, 10])
        legs(R[f], T[f], par, G[f], P[f], drop)
        g, p = fk1(R[f], T[f], par); R[f, 25] = g[10] @ Ko; T[f, 25] = p[10] + g[10] @ oo
    return R, T


def make(a, par, i, ev, d):
    if i in LOW:
        return baja(a, par, 5.) + (5.,)
    if i in RUNS:
        return corre(a, par) + (4.,)
    o = a.qo + a.nf * 156 + a.h[19] * 4
    c = contact(ev, struct.unpack_from('<%di' % (6 + 4 * a.h[11]), d, o), a.h[11])
    if i in REVES:
        return swing(a, par, c / 60, K_REVES, POLE_R, True, BASE) + (BASE,)
    return swing(a, par, c / 60, K_DRIVE, POLE_D) + (0,)


def build_art(d, ev):
    """(new Player.art, {original animation id: new id})"""
    names, par, A, pos = anim.parse(d)
    idm = list(struct.unpack_from('<%di' % NID, d, len(d) - 4 * NID))
    free = [k for k in range(NID - 1, 0, -1) if idm[k] < 0]
    blocks, new = [], {}
    for i in DRIVE + REVES + RUNS + LOW:
        a = A[idm[i]]
        R, T, drop = make(a, par, i, ev, d)
        n = free.pop(0)
        idm[n] = len(A) + len(blocks)
        blocks.append(encode(d, a, R, T, None, {25}, drop))
        new[i] = n
    head = bytearray(d[:len(d) - 4 * NID])
    assert struct.unpack_from('<I', head, 0x14)[0] == len(A)
    struct.pack_into('<I', head, 0x14, len(A) + len(blocks))
    return bytes(head) + b''.join(blocks) + struct.pack('<%di' % NID, *idm), new


def build_adb(d, new):
    """New rules with Style = Becker for his animations; the other strokes and moves of Hewitt's and the common run are shared."""
    W = lambda o: struct.unpack_from('<I', d, o)[0]
    S = lambda o, n: d[o:o + n].split(b'\0')[0].decode('latin1')
    nc, nv, nr, nf, rs = W(0x18), W(0x1C), W(0x28), W(0x24), W(0x2C)
    out, o, cats, vals, F = bytearray(d), 0x34, {}, [], {}
    for _ in range(nc):
        cats[S(o + 4, 32)] = (W(o + 36), W(o + 40)); o += 44
    for _ in range(nv):
        vals.append(S(o + 4, 36)); o += 40
    for _ in range(nf):
        F[S(o, 32)] = (W(o + 36), W(o + 40)); o += 44
    base = o
    assert base + nr * rs == len(d)
    n, first = cats['Style']
    his = first + vals[first:first + n].index(CLAVE)
    so, sz = F['Style']
    lst = lambda r, f: [x for x in struct.unpack_from('<%di' % (F[f][1] // 4), d, r + F[f][0]) if x != -1]
    setl = lambda buf, r, v: struct.pack_into('<%di' % (sz // 4), buf, r + so, *(v + [-1] * (sz // 4 - len(v))))
    name = lambda r, f: {vals[x] for x in lst(r, f)}
    extra, shared, top = [], 0, max(struct.unpack_from('<i', d, base + k * rs)[0] for k in range(nr))
    done = set()
    for k in range(nr):
        r = base + k * rs
        aid = struct.unpack_from('<i', d, r + F['AnimationId'][0])[0]
        act, sty, typ, st = name(r, 'Action'), lst(r, 'Style'), name(r, 'Type'), name(r, 'Style')
        if his in sty and not ('Move' in act and aid in LOW):
            continue
        shoot, move = 'Shoot' in act, 'Move' in act and ('InGame' in name(r, 'Mode') and 'Warren' in st or his in sty)
        mine = aid in new and (move if aid in RUNS + LOW else aid not in done and shoot and 'Baseline' in name(r, 'Qualifier'))
        if mine:
            done.add(aid); top += 1
            row = bytearray(d[r:r + rs])
            struct.pack_into('<i', row, F['Id'][0], top)
            struct.pack_into('<i', row, F['AnimationId'][0], new[aid])
            setl(row, 0, [his]); extra.append(bytes(row))
            if his in sty:
                setl(out, r, [x for x in sty if x != his])
        elif move or shoot and 'Hewitt' in st and aid not in new and 'Clay' not in st:   # on clay the exe asks for Style = Clay by itself
            setl(out, r, sty + [his]); shared += 1
    assert set(new) == done, 'animations without a rule: %s' % (set(new) - done)
    struct.pack_into('<I', out, 0x28, nr + len(extra))
    print('  Player.adb: %d reglas nuevas de Djokovic, %d compartidas' % (len(extra), shared))
    return bytes(out) + b''.join(extra)
