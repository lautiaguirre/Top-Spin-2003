# Nadal's own way of moving and hitting (GamePart.wad: Arts\Player.art + Behaviors\Player.adb), seen in the two videos:
#   - lasso.py: forehand with the "lasso" finish (racket over the head, down behind the hitting shoulder)
#   - run.py:   low run, leaning to the ball, racket upright beside the head
# New animations are appended with free ids and new rules with Style = Chang (a style the exe knows as Style id 102, two-handed
# backhand, that no player uses). The value 'Rookie' of Player.adb, unused, is renamed to 'Chang'. Nobody else changes.
import os, re, struct, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import anim, lasso, run
RD = HG = np.array([0, 0, 1.])
NID = 1083
#            wide / on the run / stretched / high forehands -> lasso
LASSO = [419, 396, 267, 268, 269, 273, 274, 275, 276, 278, 281, 283, 285, 288, 290, 292, 294, 297, 299, 301, 306, 307,
         417, 418, 270, 272, 291, 937, 1007, 1004, 1005, 1008, 1009, 313, 939, 946]
# forehands of the common pool, the game falls back to them
LASSO += [271, 277, 279, 280, 284, 287, 289, 293, 295, 296, 303, 305, 309, 311, 314, 762, 763, 764, 983, 1006]
CLAY = [990, 991, 992, 985, 986, 987]                                 # sliding forehands of clay courts
KEEP = []                                                              # ids left with the classic finish
RUNS = [423, 439, 442, 447, 474, 469, 462, 453, 848]                  # fast running loops (one per direction)


def contact(ev, foot, n):
    T = lambda k: struct.unpack_from('<2I', ev, 0x20 + 8 * k)
    for k in range(n):
        t, i, s, e = foot[6 + 4 * k:10 + 4 * k]
        if T(i)[1]:
            return s
    raise ValueError('no contact event')


def encode(d, a, R, T, old, bones, drop=0):
    """Block of the animation with new rotations; keyed positions of `bones` replaced, pelvis lowered by drop."""
    st = a.p - 12
    out = bytearray(d[st:a.end if a.end else len(d) - 4 * NID])
    q = lasso.m2q(R.reshape(-1, 3, 3)).reshape(a.nf, 26, 4)
    keep = np.abs(R - anim.qm(a.q)).max((2, 3)) < 1e-5                # untouched ones stay bit by bit
    q = q * np.where(q[..., 3:] < 0, -1, 1)
    u = np.clip(np.round((q[..., :3] + 1) * 32767.5), 0, 65535).astype('<u2')
    o = np.frombuffer(d, '<u2', a.nf * 78, a.qo).reshape(a.nf, 26, 3)
    out[a.qo - st:a.qo - st + a.nf * 156] = np.where(keep[..., None], o, u).astype('<u2').tobytes()
    b = a.p + 0x6c
    base = b + 4 * a.nf
    if drop:
        y = struct.unpack_from('<f', d, base + 4)[0]
        struct.pack_into('<f', out, base + 4 - st, y - drop)
    for f in range(a.nf):
        s, _, c = struct.unpack_from('<HBB', d, b + 4 * f)
        seen = set()
        for j in range(c):
            eo = a.eo + 16 * (s + j)
            bn = struct.unpack_from('<I', d, eo)[0] & 0xFFFF
            if bn in bones:
                struct.pack_into('<3f', out, eo + 4 - st, *T[f, bn]); seen.add(bn)
            elif bn == 0 and drop:
                struct.pack_into('<f', out, eo + 8 - st, struct.unpack_from('<f', d, eo + 8)[0] - drop)
        if 25 in bones and 25 not in seen and np.abs(T[f, 25] - (T[f - 1, 25] if f else a.base[25])).max() > .05:
            if f == 0:
                struct.pack_into('<3f', out, base + 12 * 25 - st, *T[0, 25])
            else:
                raise ValueError('racket key missing in frame %d' % f)
    return bytes(out)


def build_art(d, ev):
    """(new Player.art, {original animation id: new id})"""
    names, par, A, pos = anim.parse(d)
    idm = list(struct.unpack_from('<%di' % NID, d, len(d) - 4 * NID))
    free = [k for k in range(NID - 1, 0, -1) if idm[k] < 0]
    blocks, new = [], {}
    for i in LASSO + CLAY + RUNS:
        a = A[idm[i]]
        if i in LASSO + CLAY:
            o = a.qo + a.nf * 156 + a.h[19] * 4
            c = contact(ev, struct.unpack_from('<%di' % (6 + 4 * a.h[11]), d, o), a.h[11])
            R, T = lasso.lasso(a, par, c / 60, RD, HG)
            blk = encode(d, a, R, T, None, {25})
        else:
            R, T = run.run(a, par)
            blk = encode(d, a, R, T, None, {25}, run.DROP)
        n = free.pop(0)
        idm[n] = len(A) + len(blocks)
        blocks.append(blk)
        new[i] = n
    head = bytearray(d[:len(d) - 4 * NID])
    assert struct.unpack_from('<I', head, 0x14)[0] == len(A)
    struct.pack_into('<I', head, 0x14, len(A) + len(blocks))
    return bytes(head) + b''.join(blocks) + struct.pack('<%di' % NID, *idm), new


def build_adb(d, new):
    W = lambda o: struct.unpack_from('<I', d, o)[0]
    T = lambda o, n: d[o:o + n].split(b'\0')[0].decode('latin1')
    nc, nv, nr, nf, rs = W(0x18), W(0x1C), W(0x28), W(0x24), W(0x2C)
    out = bytearray(d)
    o = 0x34
    cats = {}
    for _ in range(nc):
        cats[T(o + 4, 32)] = (W(o + 36), W(o + 40)); o += 44
    vo, vals = o, []
    for _ in range(nv):
        vals.append(T(o + 4, 36)); o += 40
    F = {}
    for _ in range(nf):
        F[T(o, 32)] = (W(o + 36), W(o + 40)); o += 44
    base = o
    n, first = cats['Style']
    V = lambda name: first + vals[first:first + n].index(name)
    chang, hew, common, warren = V('Rookie'), V('Hewitt'), V('Common'), V('Warren')
    out[vo + 40 * chang + 4:vo + 40 * chang + 40] = b'Chang'.ljust(36, b'\0')
    # clay: the exe asks first for Style = Clay (table 0x22EA58); the port gives Nadal a copy that asks for 'Matt' (nobody's style).
    # The name must be one of the terms the exe registers (0x232388...): an unknown one crashes the game.
    clay, matt = V('Clay'), V('Matt')
    so, sz = F['Style']
    lst = lambda r, f: [x for x in struct.unpack_from('<%di' % (F[f][1] // 4), d, r + F[f][0]) if x != -1]
    setl = lambda buf, r, v: struct.pack_into('<%di' % (sz // 4), buf, r + so, *(v + [-1] * (sz // 4 - len(v))))
    name = lambda r, f: {vals[x] for x in lst(r, f)}
    extra, added, top = [], 0, max(struct.unpack_from('<i', d, base + k * rs)[0] for k in range(nr))
    done, left = set(), []
    for k in range(nr):
        r = base + k * rs
        aid = struct.unpack_from('<i', d, r + F['AnimationId'][0])[0]
        act, sty, typ = name(r, 'Action'), lst(r, 'Style'), name(r, 'Type')
        fh = 'Shoot' in act and 'Forehand' in typ and 'Baseline' in name(r, 'Qualifier')
        move = 'Move' in act and 'InGame' in name(r, 'Mode') and warren in sty
        if clay in sty:
            if aid in CLAY:
                done.add(aid)
                row = bytearray(d[r:r + rs])
                top += 1
                struct.pack_into('<i', row, F['Id'][0], top)
                struct.pack_into('<i', row, F['AnimationId'][0], new[aid])
                setl(row, 0, [matt])
                extra.append(bytes(row))
            else:
                setl(out, r, sty + [matt]); added += 1
            continue
        if fh and aid not in LASSO and common in sty and not name(r, 'Fx') <= {'Slice'}:
            left.append((aid, sorted(name(r, 'Style')), sorted(name(r, 'Fx'))))
        if (fh and aid in LASSO or move and aid in RUNS) and aid not in done:
            done.add(aid)
            row = bytearray(d[r:r + rs])
            top += 1
            struct.pack_into('<i', row, F['Id'][0], top)
            struct.pack_into('<i', row, F['AnimationId'][0], new[aid])
            setl(row, 0, [chang])
            extra.append(bytes(row))
        elif (fh and aid in KEEP or move and aid not in RUNS or 'Shoot' in act and hew in sty and not fh) and chang not in sty:
            setl(out, r, sty + [chang]); added += 1
    miss = set(new) - done
    assert not miss, 'animations without a rule: %s' % miss
    struct.pack_into('<I', out, 0x28, nr + len(extra))
    assert base + nr * rs == len(d)
    print('  drives sin látigo (de otros estilos):', left)
    print('  Player.adb: %d reglas nuevas de Nadal, %d compartidas' % (len(extra), added))
    return bytes(out) + b''.join(extra)


def drives(d):
    """Ids of the animations of every forehand that is not a volley (or a smash or a serve), from a finished Player.adb."""
    W = lambda o: struct.unpack_from('<I', d, o)[0]
    T = lambda o, n: d[o:o + n].split(b'\0')[0].decode('latin1')
    nc, nv, nr, nf, rs = W(0x18), W(0x1C), W(0x28), W(0x24), W(0x2C)
    o = 0x34 + 44 * nc
    vals = [T(o + 40 * i + 4, 36) for i in range(nv)]; o += 40 * nv
    F = {T(o + 44 * i, 32): (W(o + 44 * i + 36), W(o + 44 * i + 40)) for i in range(nf)}; o += 44 * nf
    name = lambda r, f: {vals[x] for x in struct.unpack_from('<%di' % (F[f][1] // 4), d, r + F[f][0]) if x != -1}
    fore, rest = set(), set()
    for r in range(o, o + nr * rs, rs):
        if 'Shoot' in name(r, 'Action'):
            aid = struct.unpack_from('<i', d, r + F['AnimationId'][0])[0]
            (fore if name(r, 'Type') == {'Forehand'} and 'Baseline' in name(r, 'Qualifier') else rest).add((aid, tuple(sorted(name(r, 'Type'))), tuple(sorted(name(r, 'Qualifier')))))
    return fore, rest
