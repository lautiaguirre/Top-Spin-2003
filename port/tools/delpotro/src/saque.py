# Del Potro's serve, on Gambill's (id 968, contact at 151/60 s): the feet stay apart (platform), the knees bend much more, the racket
# waits upright beside the head while the left arm stays up; after the hit the right leg is kicked back, level with the hip.
import numpy as np
from anim import fk, qm
from lasso import fk1, nrm, rmin, slerpR, smo
TC = 151 / 60
TROPHY = [(-.95, (34, -52, 8), (.25, -.80, .54)),                     # right hand from the neck, chest frame; racket direction
          (-.72, (46, -30, -4), (.35, .60, -.72)),
          (-.55, (42, -10, -4), (.10, .985, -.14)),
          (-.32, (38, -3, -6), (-.05, .985, -.16)),
          (-.20, (34, 6, -10), (-.20, .80, -.56))]
win = lambda t, a, b, c, d: smo((t - a) / (b - a)) * (1 - smo((t - c) / (d - c)))


def ry(t):
    c, s = np.cos(t), np.sin(t)
    return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])


def serve(a, par, mv):
    G, P = fk(a, par)
    R, T = qm(a.q).copy(), a.T.copy()
    c = int(round(TC * 30))
    turn = [ry(-y) for y in a.yaw[::2]]                               # figure -> court
    way = np.r_[np.zeros((1, 3)), np.cumsum([ry(-y) @ m for y, m in zip(a.yaw, a.mv)], 0)][::2]
    K, off = G[c, 10].T @ G[c, 25], G[c, 10].T @ (P[c, 25] - P[c, 10])
    f0 = int(round((TC - 1.05) * 30))
    stay = turn[f0] @ P[f0, 18] + way[f0]                             # right foot before he used to bring it in
    for f in range(a.nf):
        t = f / 30 - TC
        Ko, oo = G[f, 10].T @ G[f, 25], G[f, 10].T @ (P[f, 25] - P[f, 10])
        Q = P[f].copy()
        w = win(t, -1.05, -.97, -.24, -.06)                           # platform
        if w:
            q = turn[f].T @ (stay - way[f]); q[1] = P[f, 23, 1] + 1
            Q[18] = Q[18] * (1 - w) + q * w; Q[17] = Q[17] + (Q[18] - P[f, 18]) * .5
        mv.legs(R[f], T[f], par, G[f], Q, 7. * win(t, -.95, -.55, -.33, -.10))
        k = win(t, .06, .22, .30, .46)                                # kick
        if k:
            g, p = fk1(R[f], T[f], par)
            v = nrm(p[18] - p[16]); flat = nrm(v * [1, 0, 1]); D = slerpR(np.eye(3), rmin(v, nrm(flat + [0, -.10, 0])), k)
            R[f, 16] = g[par[16]].T @ D @ g[16]
            g, p = fk1(R[f], T[f], par)                               # knee almost straight
            v, u = nrm(p[18] - p[17]), nrm(p[17] - p[16]); D = slerpR(np.eye(3), rmin(v, nrm(u + [0, .25, 0])), .75 * k)
            R[f, 17] = g[16].T @ D @ g[17]
        g, p = fk1(R[f], T[f], par); R[f, 25] = g[10] @ Ko; T[f, 25] = p[10] + g[10] @ oo
    s = mv.brazos.Task(R, T, par)
    for f in range(a.nf):
        t = f / 30 - TC
        if abs(t) < .05: s.pin[f] = 12
        M, neck = mv.chest(s.P[f]), s.P[f, 5]
        w = win(t, -.98, -.70, -.26, -.14)
        if w:                                                         # trophy: racket upright
            mv.right(s, f, neck + M @ mv.at(TROPHY, t, 1), M @ nrm(mv.at(TROPHY, t, 2)), M @ nrm(np.array([.75, -.60, -.25])), w, K, off)
        w = win(t, -.80, -.62, -.17, -.02)
        if w:                                                         # left arm straight up
            u = nrm(nrm(P[f, 14] - P[f, 12]) * .35 + np.array([0, 1., 0]))
            mv.leftfree(s, f, s.P[f, 12] + u * 54, M @ nrm(np.array([-.6, .1, .5])), w); s.keepL[f] = (1 - w) ** 3
    return mv.brazos.solve(s)[:2] + (0.,)
