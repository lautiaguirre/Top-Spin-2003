# Del Potro's own way of moving and hitting (GamePart.wad: Arts\Player.art + Behaviors\Player.adb), measured on the user's video:
#   - forehand: both hands take the racket up, upright and far to the side; the arm stretches back at shoulder height and drops late;
#     straight arm at the contact; the hand goes past the front of the face, over the left shoulder, and ends at the left of the waist
#   - forehand on the run: the racket finishes high above the head, pointing to the left, and comes down on the right side
#   - two-handed backhand: upright, racket beside the face, both hands finish above the right ear with the elbows high
#   - serve: very deep knees, left arm held high, body arched; lands on the left leg with the right one kicked back
#   - run: long strides, trunk upright; to his right with the racket high in both hands, otherwise at the waist with the left hand on it
# Same method as Nadal's and Djokovic's: new animations with free ids and new rules with a style of his own ("Gambill", now only his;
# the port gives it to the Style number 118, see port\src\djokovic.cpp). The pose at the contact itself is never changed.
import os, struct, sys
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from scipy.spatial.transform import Rotation as Ro
HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(os.path.dirname(HERE))
sys.path[1:1] = [HERE, os.path.join(TOOLS, 'nadal', 'src')]
import anim, run
import brazos
from lasso import cr, fk1, nrm, rmin, slerpR, smo
from importlib.util import module_from_spec, spec_from_file_location
_s = spec_from_file_location('djokovic_moves', os.path.join(TOOLS, 'djokovic', 'src', 'moves.py'))
dj = module_from_spec(_s); _s.loader.exec_module(dj)
NID, contact, encode, chest, arm, legs = dj.NID, dj.contact, dj.encode, dj.chest, dj.arm, dj.legs
CLAVE = 'Gambill'

DRIVE = [267, 268, 269, 270, 271, 272, 273, 274, 275, 276, 277, 278, 279, 280, 281, 283, 284, 285, 287, 288, 289, 290, 291, 292, 293,
         294, 295, 296, 297, 299, 301, 303, 305, 306, 307, 309, 311, 313, 314, 762, 763, 764, 937, 939, 943, 944, 945, 946, 947, 956,
         983, 1004, 1005, 1006, 1007, 1008, 1009]
REVES = [224, 226, 228, 229, 230, 232, 234, 235, 236, 237, 238, 239, 242, 244, 246, 247, 248, 250, 251, 252, 253, 254, 256, 258,
         906, 907, 908, 910, 911, 1012, 1013]
RUNS = [423, 439, 442, 447, 474, 469, 462, 453, 848]                  # fast runs, one per direction
RIGHT = [442, 469, 453]                                               # towards his forehand
LOW = [0, 1, 3, 4, 19, 20, 21, 22, 429]                               # waiting and short steps
SERVE = [968]
STRIDE = 1.07                                                         # longer strides, as his legs (delpotro.cpp)

# seconds from the contact; right hand from the neck (right, up, front) in cm, in the chest frame; racket direction (hand -> head)
PRE_D = [(-.95, (16, -26, 38), (-.20, .93, .30)),
         (-.70, (30, -12, 32), (.05, .99, .08)),
         (-.48, (43, -5, 20), (.12, .98, -.10)),
         (-.34, (53, -3, 2), (.22, .95, -.22)),
         (-.23, (57, -9, -16), (.40, .72, -.56)),
         (-.13, (50, -34, -22), (.52, -.30, -.80)),
         (-.06, (48, -40, -4), (.62, -.45, -.64))]
PRE_L = [(-.50, (32, 2, 34)), (-.34, (16, -8, 44)), (-.20, (-4, -6, 50)), (-.08, (-22, -12, 40))]                      # left hand; before it, on the throat
POST_D = [(.06, (30, 0, 52), (.10, .80, .60)),
          (.10, (12, 14, 48), (-.45, .86, .22)),
          (.16, (-13, 19, 37), (-.97, .22, .02)),
          (.23, (-21, 12, 23), (-.45, -.38, -.81)),
          (.36, (-19, -9, 25), (-.62, -.22, -.75)),
          (.50, (-13, -31, 31), (-.93, .10, .10)),
          (.68, (-2, -36, 36), (-.86, .38, .32))]
POST_C = [(.06, (35, 8, 46), (.25, .92, .30)),                        # on the run
          (.12, (27, 40, 28), (-.05, .97, .22)),
          (.20, (14, 48, 14), (-.88, .46, .08)),
          (.30, (11, 44, 10), (-.86, -.22, -.45)),
          (.44, (26, 36, 14), (-.42, .30, -.86)),
          (.60, (42, 4, 22), (.18, .92, .34)),
          (.78, (30, -26, 30), (-.25, .82, .50))]
PRE_R = [(-.80, (-4, -24, 36), (-.25, .95, .15)),
         (-.55, (-15, -16, 27), (-.18, .98, -.05)),
         (-.33, (-20, -17, 20), (-.22, .92, -.32)),
         (-.20, (-24, -30, 12), (-.45, .15, -.88)),
         (-.11, (-24, -46, 14), (-.45, -.62, -.64))]
POST_R = [(.08, (10, 1, 50), (.32, .85, .42)),
          (.15, (25, 19, 37), (.45, .56, -.69)),
          (.24, (26, 27, 21), (.22, -.45, -.87)),
          (.36, (25, 26, 16), (.05, -.76, -.65)),
          (.47, (26, 10, 26), (.20, .45, -.87)),
          (.62, (20, -16, 36), (.05, .97, .22)),
          (.78, (8, -26, 38), (-.20, .93, .30))]
POLE = {'d': (.55, -.35, -.55), 'D': (.30, .80, .55), 'C': (.80, .20, .55), 'r': (.55, -.75, .10), 'R': (.95, .15, .25)}
POLE_L = (-.55, -.65, .35)
GRIP = {}                                                             # left hand on the handle, from a two-handed backhand


def at(keys, t, k):
    return cr(t, [q[0] for q in keys], [q[k] for q in keys])


def grip(par, A, idm, d, ev):
    """Left hand on the handle (from a two-handed backhand) and the usual poses of the joints, for brazos.py."""
    a = A[idm[906]]
    G, P = anim.fk(a, par)
    c = contact(ev, foot(d, a), a.h[11]) // 2
    GRIP['K'], GRIP['o'] = G[c, 25].T @ G[c, 14], G[c, 25].T @ (P[c, 14] - P[c, 25])
    brazos.learn(np.concatenate([anim.qm(A[idm[i]].q) for i in DRIVE + REVES + RUNS + LOW + SERVE]))


def foot(d, a):
    return struct.unpack_from('<%di' % (6 + 4 * a.h[11]), d, a.qo + a.nf * 156 + a.h[19] * 4)


def right(s, f, W, dw, pole, w, K, off):
    """Target of the racket hand in frame f: wrist at W, racket along dw, elbow towards pole; w = weight over the original pose."""
    s.hand[f], s.dir[f] = W, dw
    x1, _ = run.limb(None, None, s.P[f][None], s.T[f][None], (8, 9, 10), W, pole, None, 0)
    s.elb[f] = s.P[f, 8] + x1 * np.linalg.norm(s.T[f, 9])
    s.wh[f], s.wd[f], s.we[f] = w / 4.5, w / .17, w / 13
    s.keepR[f] = (1 - w) ** 3
    s.K[f] = slerpR(s.K[f], K, w); s.o[f] = s.o[f] * (1 - w) + off * w


def leftfree(s, f, W, pole, w, tol=7.):
    s.lh[f] = W; s.wl[f] = w / tol
    x1, _ = run.limb(None, None, s.P[f][None], s.T[f][None], (12, 13, 14), W, pole, None, 0)
    s.le[f] = s.P[f, 12] + x1 * np.linalg.norm(s.T[f, 13]); s.wle[f] = w / 15


def lefton(s, f, up, w, Kg=None, og=None):
    """Left hand on the racket, `up` cm above the usual place of a two-handed grip."""
    s.lr[f] = (GRIP['o'] if og is None else og) + [0, 0, up]; s.wlr[f] = w / 2.5
    s.lK[f] = GRIP['K'] if Kg is None else Kg; s.wlk[f] = w / .55


def stroke(a, par, tc, pre, post, pp, pq, two=False, hold=(.02, .12, .62, 1.0), wait=0):
    """Preparation through `pre`, original pose around the contact (tc seconds), finish through `post`."""
    s = brazos.Task(anim.qm(a.q).copy(), a.T.copy(), par)
    c = min(int(round(tc * 30)), a.nf - 1)
    K, off = s.K[c].copy(), s.o[c].copy()
    Kg, og = s.G[c, 25].T @ s.G[c, 14], s.G[c, 25].T @ (s.P[c, 14] - s.P[c, 25])
    for f in range(a.nf):
        t = f / 30 - tc
        if abs(t) < .035: s.pin[f] = 12
        M, neck = chest(s.P[f]), s.P[f, 5]
        if f > c:
            keys, pole = post, pq
            w = smo((t - hold[0]) / (hold[1] - hold[0])) * (1 - smo((t - hold[2]) / (hold[3] - hold[2])))
        else:
            keys, pole = pre, pp
            w = smo((-t - .03) / .08) * smo((f + 1 - wait) / min(6., .25 * c + 1))                 # the game blends the first frames with the run
        if w <= 0:
            continue
        right(s, f, neck + M @ at(keys, t, 1), M @ nrm(at(keys, t, 2)), M @ nrm(np.array(pole)), w, K, off)
        if two:
            lefton(s, f, 0, w, Kg, og); s.keepL[f] = (1 - w) ** 3
        elif f <= c:                                                  # left hand: on the throat of the racket, then across the chest
            ts = [q[0] for q in PRE_L]; u = smo((t - ts[0]) / .12)
            if u < 1: lefton(s, f, 17., w * (1 - u))
            if u > 0: leftfree(s, f, neck + M @ at(PRE_L, max(t, ts[0]), 1), M @ nrm(np.array(POLE_L)), w * u)
            s.keepL[f] = (1 - w) ** 3
        elif keys is POST_D:                                          # both hands together at the end
            u = smo((t - .34) / .14) * w
            if u > 0: lefton(s, f, 10., u); s.keepL[f] = (1 - u) ** 3
    return brazos.solve(s)[:2]


def step(a, par, wide=9., drop=-3.):
    """Waiting and short steps: tall, the feet further apart, the racket in front of the waist."""
    G, P = anim.fk(a, par)
    R, T = anim.qm(a.q).copy(), a.T.copy()
    for f in range(a.nf):
        Ko, oo = G[f, 10].T @ G[f, 25], G[f, 10].T @ (P[f, 25] - P[f, 10])
        r = nrm((P[f, 16] - P[f, 21]) * [1, 0, 1])
        Q = P[f].copy(); Q[[17, 18]] += r * wide * np.array([[.5], [1]]); Q[[22, 23]] -= r * wide * np.array([[.5], [1]])
        legs(R[f], T[f], par, G[f], Q, drop)
        g, p = fk1(R[f], T[f], par); R[f, 25] = g[10] @ Ko; T[f, 25] = p[10] + g[10] @ oo
    return R, T


def corre(a, par, i):
    """Run: upright trunk; to his right the racket is high in both hands, otherwise at the waist, the left hand on its throat."""
    hand, dirr, pump = ((27, -11, 30), (.06, .99, .02), .18) if i in RIGHT else ((13, -34, 33), (-.74, .56, .36), .55)
    R, T = run.run(a, par, drop=0., lean=-21., hand=hand, dirr=dirr, pump=pump)
    n, loop = a.nf, [f % (a.nf - 1) for f in range(3 * (a.nf - 1) + 1)]                            # three strides: the middle one closes the cycle
    s = brazos.Task(R[loop], T[loop], par)
    K, off = s.K[0].copy(), s.o[0].copy()
    for f in range(s.n):
        M = chest(s.P[f])
        right(s, f, s.P[f, 10].copy(), M @ nrm(np.array(dirr, float)), M @ nrm(np.array([.8, -.8, -.2])), 1., K, off)
        lefton(s, f, 17., 1.); s.keepR[f] = s.keepL[f] = 0
        s.wh[f], s.wd[f] = 1 / 5., 1 / .3
    R3, T3, _ = brazos.solve(s)
    R3, T3 = R3[n - 1:2 * n - 1], T3[n - 1:2 * n - 1]
    b = list(brazos.ARM) + [25]
    R[:, b] = R3[:, b]; T[:, 25] = T3[:, 25] + T[:, 0] - T3[:, 0]     # only the arms and the racket are new
    return R, T


def make(a, par, i, ev, d):
    if i in LOW:
        return step(a, par) + (-3.,)
    if i in RUNS:
        return corre(a, par, i) + (0.,)
    if i in SERVE:
        import saque
        return saque.serve(a, par, sys.modules[__name__])
    c = contact(ev, foot(d, a), a.h[11]) / 60
    if i in REVES:
        return stroke(a, par, c, PRE_R, POST_R, POLE['r'], POLE['R'], True) + (0,)
    wide = abs(a.mv[:, 2].sum()) > 240                                # sideways during the stroke, cm
    return stroke(a, par, c, PRE_D, POST_C if wide else POST_D, POLE['d'], POLE['C' if wide else 'D'], wait=2 * (i == 1004)) + (0,)      # 1004: no racket key in frame 1


def encode_all(d, a, R, T, stride=1.):
    """Block with the new rotations, racket keys, pelvis heights and, for the steps, longer root motion."""
    st, b = a.p - 12, a.p + 0x6c
    T = T.copy()
    for f in range(1, a.nf):                                          # no key for the racket (it hardly moved): it stays one frame more
        s, _, c = struct.unpack_from('<HBB', d, b + 4 * f)
        if 25 not in {struct.unpack_from('<I', d, a.eo + 16 * (s + j))[0] & 0xFFFF for j in range(c)}:
            if np.abs(T[f, 25] - T[f - 1, 25]).max() > 8:
                raise ValueError('racket key missing in frame %d' % f)
            T[f, 25] = T[f - 1, 25]
    out = bytearray(encode(d, a, R, T, None, {25}))
    base = b + 4 * a.nf
    struct.pack_into('<f', out, base + 4 - st, T[0, 0, 1])
    for f in range(a.nf):
        s, _, c = struct.unpack_from('<HBB', d, b + 4 * f)
        has = False
        for j in range(c):
            eo = a.eo + 16 * (s + j)
            if struct.unpack_from('<I', d, eo)[0] & 0xFFFF == 0:
                struct.pack_into('<f', out, eo + 8 - st, T[f, 0, 1]); has = True
        if f and not has and abs(T[f, 0, 1] - T[f - 1, 0, 1]) > .15:
            raise ValueError('pelvis key missing in frame %d' % f)
    if stride != 1:
        n = len(a.mv); o = a.qo + a.nf * 156 + 4 * n - st
        out[o:o + 12 * n] = (a.mv * np.array([stride, 1, stride], 'f')).astype('<f4').tobytes()
    return bytes(out)


def _blocks(ids, d, ev):
    names, par, A, pos = anim.parse(d)
    idm = struct.unpack_from('<%di' % NID, d, len(d) - 4 * NID)
    grip(par, A, idm, d, ev)
    out = []
    for i in ids:
        a = A[idm[i]]
        R, T, _ = make(a, par, i, ev, d)
        try:
            out.append((i, encode_all(d, a, R, T, STRIDE if i in RUNS + LOW else 1.)))
        except ValueError as e:
            raise ValueError('%d: %s' % (i, e))
    return out


def build_art(d, ev):
    """(new Player.art, {original animation id: new id})"""
    names, par, A, pos = anim.parse(d)
    idm = list(struct.unpack_from('<%di' % NID, d, len(d) - 4 * NID))
    free = [k for k in range(NID - 1, 0, -1) if idm[k] < 0]
    ids = DRIVE + REVES + RUNS + LOW + SERVE
    with ProcessPoolExecutor(min(4, os.cpu_count() or 1)) as pool:    # a few at a time in each process
        parts = list(pool.map(_blocks, [ids[k::12] for k in range(12)], [d] * 12, [ev] * 12))
    done = {i: blk for part in parts for i, blk in part}
    blocks, new = [], {}
    for i in ids:
        n = free.pop(0)
        idm[n] = len(A) + len(blocks)
        blocks.append(done[i])
        new[i] = n
    head = bytearray(d[:len(d) - 4 * NID])
    assert struct.unpack_from('<I', head, 0x14)[0] == len(A)
    struct.pack_into('<I', head, 0x14, len(A) + len(blocks))
    return bytes(head) + b''.join(blocks) + struct.pack('<%di' % NID, *idm), new


def rowname(row, F, vals, f):
    return {vals[x] for x in struct.unpack_from('<%di' % (F[f][1] // 4), row, F[f][0]) if x != -1}


def build_adb(d, new):
    """His own rules (Style = Gambill) use the new animations; every common stroke or step he can fall back to gets a rule of his.
    Returns the new file and the ids of every backhand animation (for delpotro.cpp)."""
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
    extra, own, shared, top = [], 0, 0, max(struct.unpack_from('<i', d, base + k * rs)[0] for k in range(nr))
    done, cloned = set(), set()
    for k in range(nr):
        r = base + k * rs
        aid = struct.unpack_from('<i', d, r + F['AnimationId'][0])[0]
        act, sty, typ, st = name(r, 'Action'), lst(r, 'Style'), name(r, 'Type'), name(r, 'Style')
        move = 'Move' in act and (his in sty or 'Warren' in st)
        stroke_ = 'Shoot' in act and 'Baseline' in name(r, 'Qualifier') and not name(r, 'Fx') <= {'Slice'}
        fits = aid in new and (move if aid in RUNS + LOW else 'Serve' in act if aid in SERVE else stroke_)
        if fits and sty == [his]:                                     # already only his
            struct.pack_into('<i', out, r + F['AnimationId'][0], new[aid]); own += 1; done.add(aid)
        elif fits and (his in sty or 'Common' in st or 'Warren' in st):
            mode = tuple(sorted(name(r, 'Mode'))) if move else tuple(sorted(name(r, 'Fx')))
            if (aid, mode) not in cloned:
                cloned.add((aid, mode)); done.add(aid); top += 1
                row = bytearray(d[r:r + rs])
                struct.pack_into('<i', row, F['Id'][0], top)
                struct.pack_into('<i', row, F['AnimationId'][0], new[aid])
                setl(row, 0, [his]); extra.append(bytes(row))
            if his in sty:
                setl(out, r, [x for x in sty if x != his])
        elif move and his not in sty:
            setl(out, r, sty + [his]); shared += 1
    back = sorted({struct.unpack_from('<i', x, F['AnimationId'][0])[0] for x in [bytes(out[base + k * rs:base + (k + 1) * rs]) for k in range(nr)] + extra
                   if 'Shoot' in rowname(x, F, vals, 'Action') and 'Backhand' in rowname(x, F, vals, 'Type')})
    assert set(new) == done, 'animations without a rule: %s' % sorted(set(new) - done)
    struct.pack_into('<I', out, 0x28, nr + len(extra))
    print('  Player.adb: %d reglas nuevas de Del Potro, %d cambiadas, %d compartidas' % (len(extra), own, shared))
    return bytes(out) + b''.join(extra), back
