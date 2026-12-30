# Arms of a whole animation solved at once (Gauss-Newton over every frame), instead of frame by frame:
#   - hand, elbow and racket go to their targets (soft), or stay with the original pose where the targets have no weight
#   - every joint stays near the poses the game's own animations use (mean and spread per joint), so forearm and wrist never twist over
#   - angular acceleration and speed are penalised between neighbouring frames: no jumps
#   - hands and racket stay out of the trunk and the head
import numpy as np
from scipy.linalg import solveh_banded
from scipy.spatial.transform import Rotation as Ro
ARM = (8, 9, 10, 12, 13, 14)
log = lambda A: Ro.from_matrix(A).as_rotvec()
exp = lambda v: Ro.from_rotvec(v).as_matrix()
tr = lambda A: np.swapaxes(A, -1, -2)
PRIOR = {}


def learn(Rs):
    """Rs: local rotations (frames, 26, 3, 3) of the game's animations."""
    for b in ARM:
        m = Ro.from_matrix(Rs[:, b]).mean()
        v = (m.inv() * Ro.from_matrix(Rs[:, b])).as_rotvec()
        w, U = np.linalg.eigh(np.cov(v.T))
        PRIOR[b] = m.as_matrix(), (U / np.sqrt(np.maximum(w, np.radians(9) ** 2))).T


class Task:
    """Targets of one animation; every array has one row per frame, every weight is 1 / tolerance."""
    def __init__(s, R, T, par):
        n = s.n = len(R)
        s.R, s.T, s.par = R, T, par
        G, P = np.zeros((n, 26, 3, 3)), np.zeros((n, 26, 3))
        for b in range(26):
            p = par[b]
            if p < 0: G[:, b], P[:, b] = R[:, b], T[:, b]
            else: G[:, b] = G[:, p] @ R[:, b]; P[:, b] = P[:, p] + np.einsum('fij,fj->fi', G[:, p], T[:, b])
        s.G, s.P = G, P
        s.K = tr(G[:, 10]) @ G[:, 25]; s.o = np.einsum('fji,fj->fi', G[:, 10], P[:, 25] - P[:, 10])      # racket in the hand
        z = lambda *k: np.zeros((n,) + k)
        s.hand, s.wh, s.dir, s.wd, s.elb, s.we = z(3), z(), z(3), z(), z(3), z()
        s.lh, s.wl, s.lG, s.wlg, s.le, s.wle = z(3), z(), np.tile(np.eye(3), (n, 1, 1)), z(), z(3), z()
        s.lr, s.wlr = z(3), z()                                       # left hand at this point of the racket (racket frame)
        s.lK, s.wlk = np.tile(np.eye(3), (n, 1, 1)), z()              # and with this rotation relative to it
        s.keepR, s.keepL = np.ones(n), np.ones(n)                     # hold on to the original pose
        s.pin = np.ones(n)                                            # how strongly (the contact with the ball: more)


def fk(s, X):
    """X: (..., n, 6, 3, 3) local rotations of ARM"""
    e = lambda A, t: np.einsum('...ij,...j->...i', A, t)
    pr, pl = s.par[8], s.par[12]
    g8 = s.G[:, pr] @ X[..., 0, :, :]; p9 = s.P[:, 8] + e(g8, s.T[:, 9])
    g9 = g8 @ X[..., 1, :, :]; p10 = p9 + e(g9, s.T[:, 10]); g10 = g9 @ X[..., 2, :, :]
    g12 = s.G[:, pl] @ X[..., 3, :, :]; p13 = s.P[:, 12] + e(g12, s.T[:, 13])
    g13 = g12 @ X[..., 4, :, :]; p14 = p13 + e(g13, s.T[:, 14]); g14 = g13 @ X[..., 5, :, :]
    return p9, p10, g10, p13, p14, g14, g10 @ s.K, p10 + e(g10, s.o)


def out(p, a, b, r):
    """how deep p is inside the capsule a-b of radius r"""
    ab = b - a; t = np.clip(((p - a) * ab).sum(-1) / (ab * ab).sum(-1), 0, 1)
    return np.maximum(0, r - np.linalg.norm(p - a - t[..., None] * ab, axis=-1))


def residual(s, X):
    p9, p10, g10, p13, p14, g14, gk, pk = fk(s, X)
    z = gk[..., :, 2]
    sh = X.shape[:-4] + (s.n,)
    A = lambda x, w: np.broadcast_to(x * w[:, None], sh + (3,))
    r = [A(p10 - s.hand, s.wh), A(z - s.dir, s.wd), A(p9 - s.elb, s.we), A(p14 - s.lh, s.wl), A(p13 - s.le, s.wle),
         A(p14 - pk - np.einsum('...ij,...j->...i', gk, s.lr), s.wlr),
         A(Ro.from_matrix((tr(s.lG) @ g14).reshape(-1, 3, 3)).as_rotvec().reshape(sh + (3,)), s.wlg),
         A(Ro.from_matrix((tr(gk @ s.lK) @ g14).reshape(-1, 3, 3)).as_rotvec().reshape(sh + (3,)), s.wlk)]
    lo, hi, hd = s.P[:, 0] + [0, 6, 0], s.P[:, 5] - [0, 9, 0], s.P[:, 6] + [0, 9, 0]
    free = s.free[:, None]
    c = [out(p10, lo, hi, 21), out(p14, lo, hi, 21), out(p9, lo, hi, 19), out(p13, lo, hi, 19), out(p10, hd, hd + .1, 18), out(p14, hd, hd + .1, 16)]
    c += [out(pk + z * d, hd, hd + .1, 15 if d < 34 else 20) for d in (15, 30, 45, 60)] + [out(pk + z * d, lo, hi, 18) for d in (25, 50)]
    r.append(np.stack([np.broadcast_to(x, sh) for x in c], -1) * free / 2.5)
    return np.concatenate(r, -1)


def solve(s, acc=1 / np.radians(3.2), vel=1 / np.radians(30), prior=.42, keep=1 / np.radians(2.5), it=26):
    n, X0 = s.n, s.R[:, list(ARM)].copy()
    kk = np.stack([s.keepR] * 3 + [s.keepL] * 3, 1)
    keep = (keep * s.pin)[:, None]
    s.free = np.clip(1 - np.minimum(s.keepR, s.keepL), 0, 1)
    Rm = np.stack([PRIOR[b][0] for b in ARM]); W = np.stack([PRIOR[b][1] for b in ARM])
    X, lam, last = X0.copy(), 1e-2, None
    h, E = 1e-4, np.zeros((18, 6, 3))
    for k in range(18): E[k, k // 3, k % 3] = h
    dE = exp(E.reshape(-1, 3)).reshape(18, 6, 3, 3)
    hub = lambda q: 1 / np.sqrt(1 + (np.linalg.norm(q, axis=-1, keepdims=True) / 2.2) ** 2)       # poses far from the usual ones: cost grows slower
    N = n * 18

    def parts(X):
        r = residual(s, X)
        k0 = Ro.from_matrix((tr(X0) @ X).reshape(-1, 3, 3)).as_rotvec().reshape(n, 6, 3) * (kk * keep)[..., None]
        q = np.einsum('bij,nbj->nbi', W, Ro.from_matrix((tr(Rm)[None] @ X).reshape(-1, 3, 3)).as_rotvec().reshape(n, 6, 3)); wq = hub(q) * prior * (1 - kk)[..., None]
        v = Ro.from_matrix((tr(X[:-1]) @ X[1:]).reshape(-1, 3, 3)).as_rotvec().reshape(n - 1, 6, 3)
        a = v[1:] - v[:-1]
        f = (1 - np.minimum(np.minimum(kk[2:], kk[1:-1]), kk[:-2]))[..., None]; fv = (1 - np.minimum(kk[1:], kk[:-1]))[..., None]
        f = np.sqrt(f); fv = np.sqrt(fv)
        cost = (r ** 2).sum() + (k0 ** 2).sum() + ((q * wq) ** 2).sum() + ((a * f * acc) ** 2).sum() + ((v * fv * vel) ** 2).sum()
        return cost, r, k0, q, wq, v, a, f, fv
    cur = parts(X)
    for _ in range(it):
        cost, r, k0, q, wq, v, a, f, fv = cur
        J = (residual(s, X[None] @ dE[:, None]) - r[None]) / h                                    # (18, n, m)
        H = np.zeros((n, 3, 18, 18)); g = np.einsum('knm,nm->nk', J, r)                            # H[f, j]: block (f, f + j)
        H[:, 0] += np.einsum('knm,lnm->nkl', J, J)
        for b in range(6):
            i = slice(3 * b, 3 * b + 3)
            H[:, 0, i, i] += ((kk * keep)[:, b] ** 2)[:, None, None] * np.eye(3); g[:, i] += k0[:, b] * (kk * keep)[:, b][:, None]
            H[:, 0, i, i] += np.einsum('n,ij->nij', wq[:, b, 0] ** 2, W[b].T @ W[b]); g[:, i] += (q[:, b] * wq[:, b] ** 2) @ W[b]
        D = np.arange(18)
        fa = np.repeat(f[..., 0] ** 2 * acc ** 2, 3, 1); aa = a.reshape(n - 2, 18) * fa            # acceleration: +1 -2 +1
        for i, ci in enumerate((1, -2, 1)):
            g[i:n - 2 + i] += ci * aa
            for j, cj in enumerate((1, -2, 1)):
                if j >= i: H[i:n - 2 + i, j - i, D, D] += ci * cj * fa
        fb = np.repeat(fv[..., 0] ** 2 * vel ** 2, 3, 1); vv = v.reshape(n - 1, 18) * fb
        g[:-1] -= vv; g[1:] += vv
        H[:-1, 0, D, D] += fb; H[1:, 0, D, D] += fb; H[:-1, 1, D, D] -= fb
        ab = np.zeros((54, N))                                        # upper banded form
        for j in range(3):
            B = H[:n - j, j]
            for r_ in range(18):
                for c_ in range(18):
                    if j == 0 and c_ < r_: continue
                    col = (np.arange(n - j) + j) * 18 + c_; row = np.arange(n - j) * 18 + r_
                    ab[53 + row - col, col] = B[:, r_, c_]
        ok = False
        for _t in range(7):
            m = ab.copy(); m[53] += lam * (ab[53] + 1)
            d = -solveh_banded(m, g.reshape(-1), overwrite_ab=True, check_finite=False).reshape(n, 6, 3)
            mx = np.linalg.norm(d, axis=-1).max(); d *= min(1, .6 / mx)
            Y = X @ exp(d.reshape(-1, 3)).reshape(n, 6, 3, 3)
            new = parts(Y)
            if new[0] < cost: ok = True; break
            lam *= 5
        if not ok: break
        done = cost - new[0] < 1e-4 * cost
        X, cur, lam = Y, new, max(lam / 4, 1e-5)
        if done: break
    R, T = s.R.copy(), s.T.copy()
    R[:, list(ARM)] = X
    p9, p10, g10, p13, p14, g14, gk, pk = fk(s, X)
    par = s.par
    if par[25] < 0: R[:, 25], T[:, 25] = gk, pk
    else:
        Gp = {10: g10}.get(par[25], s.G[:, par[25]]); Pp = p10 if par[25] == 10 else s.P[:, par[25]]
        R[:, 25] = tr(Gp) @ gk; T[:, 25] = np.einsum('fji,fj->fi', Gp, pk - Pp)
    return R, T, cur[0]
