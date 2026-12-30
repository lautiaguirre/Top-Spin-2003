# Drawings of Del Potro's animations next to the originals:  ver.py <S> out.png <yaws> <ids> [new only]     (S as in djokovic\src\pose.py)
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); T_ = os.path.dirname(os.path.dirname(HERE))
sys.path[1:1] = [HERE, os.path.join(T_, 'djokovic', 'src'), os.path.join(T_, 'nadal', 'src')]
import golpes as moves
sys.path.insert(0, os.path.join(T_, 'djokovic', 'src'))            # its pose.py, not Nadal's
import pose, anim as an
from lasso import fkall
np = pose.np
d, NM, par, A, idm = pose.load(); B = pose.Body(NM); out = []; moves.grip(par, A, idm, d, pose.EV)
OFF = [-54, -42, -30, -22, -15, -9, -5, 0, 4, 7, 10, 14, 21, 30, 40, 50]
for i in map(int, sys.argv[4].split(',')):
    a = A[idm[i]]; c = pose.contact(d, a) if i not in moves.SERVE else 151
    off = OFF if c is not None else [round(2 * x) for x in np.linspace(0, a.nf - 1, 16)]
    if i in moves.SERVE: off = [-140, -110, -90, -75, -60, -48, -38, -28, -18, -10, 0, 8, 16, 26, 36, 50]
    R, T, _ = moves.make(a, par, i, pose.EV, d)
    for tag, (G, P) in (('orig', an.fk(a, par)), ('NUEVO', fkall(R, T, par))):
        if tag == 'orig' and len(sys.argv) > 5: continue
        for y in map(float, sys.argv[3].split(',')):
            out.append(pose.strip(B, G, P, c or 0, y, '%d %s' % (i, tag), off))
pose.Image.fromarray(np.concatenate(out, 0)).save(sys.argv[2])
