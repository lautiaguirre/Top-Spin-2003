# Drawings of Djokovic's new animations next to the originals:  ver.py <S> out.png <yaws> <ids>      (S as in pose.py)
import sys
import pose, moves, anim as an
d, NM, par, A, idm = pose.load(); B = pose.Body(NM); out = []
for i in map(int, sys.argv[4].split(',')):
    a = A[idm[i]]; c = pose.contact(d, a)
    off = pose.OFF if c is not None else [round(2 * x) for x in pose.np.linspace(0, a.nf - 1, 11)]
    if c is not None: off = [-10, 0, 5, 9, 13, 17, 21, 26, 32, 40, 52]
    R, T, _ = moves.make(a, par, i, pose.EV, d)
    from lasso import fkall
    for tag, (G, P) in (('orig', an.fk(a, par)), ('NUEVO', fkall(R, T, par))):
        for y in map(float, sys.argv[3].split(',')):
            out.append(pose.strip(B, G, P, c or 0, y, '%d %s' % (i, tag), off))
pose.Image.fromarray(pose.np.concatenate(out, 0)).save(sys.argv[2])
