"""T1 (2.0 roadmap): background motion as a homography fitted to block-matching vectors, the kind of motion
`core/motion_clean` already estimates, so that the C++ core can hold it without OpenCV (principle P6).

Registered before it was written: reports/t1_motion/RESULTS.md, section 0. A research prototype: nothing in the app
uses it.

    block_vectors(g_t, g_k)  -> centres in t, vectors t -> k, kept mask      (half-size 8-bit luma in, as 26d's)
    h_block(g_t, g_k)        -> 3 x 3 homography taking t's coordinates to k's, and the inlier share
    h_block_local(g_t, g_k)  -> per-pixel map (mx, my) from tile homographies blended between tile centres

OpenCV is used here for the pyramid, box filters and findHomography; a C++ port needs those three in core (the
pyramid and box filter exist in motion_clean; a RANSAC homography does not yet).
"""
from __future__ import annotations

import numpy as np
import cv2

# v1 fixed before the first run (registration section 0); v2 (T1b, section 4) adds the global pre-search and changes
# nothing else. Recorded with every result. v1 is SET_V1.
SET_V1 = {"version": 1, "block": 16, "step": 8, "search": 6, "levels": 3, "flat_std": 2.0, "match_ratio": 0.6,
          "ransac_px": 1.0, "min_vectors": 12, "tiles": 3, "tile_min": 12}
SET_V2 = dict(SET_V1, version=2, presearch_level=4, presearch=12, presearch_core=0.8)
# v3 (T1c, section 8): Lucas-Kanade per block (sub-pixel refinement, and Shi-Tomasi's trackability test).
SET = dict(SET_V2, version=3, lk_iters=5, lk_quality=0.005, lk_max_move=1.5)


def lk_refine(g_t: np.ndarray, g_k: np.ndarray, centres: np.ndarray, vec: np.ndarray, kept: np.ndarray, s: dict):
    """T1c: forward-additive Lucas-Kanade (translation, bicubic sampling: see RESULTS section 9) on each block, from its block-matching vector; and Shi-Tomasi's
    test on the block in t (smaller eigenvalue of the gradient structure tensor at least lk_quality x the frame's
    largest). Returns the refined vectors and the new kept mask."""
    a = g_t.astype(np.float32)
    b = g_k.astype(np.float32)
    r = s["block"] // 2
    oy, ox = np.mgrid[-r:r, -r:r].astype(np.float32)
    n = len(centres)
    # Shi-Tomasi on t's block
    ax = cv2.Sobel(a, cv2.CV_32F, 1, 0, ksize=3) / 8.0
    ay = cv2.Sobel(a, cv2.CV_32F, 0, 1, ksize=3) / 8.0
    h, w = a.shape
    yi = np.clip(centres[:, 1, None, None].astype(int) + oy.astype(int), 0, h - 1)
    xi = np.clip(centres[:, 0, None, None].astype(int) + ox.astype(int), 0, w - 1)
    gx, gy = ax[yi, xi], ay[yi, xi]
    sxx, syy, sxy = (gx * gx).sum((1, 2)), (gy * gy).sum((1, 2)), (gx * gy).sum((1, 2))
    lam = 0.5 * (sxx + syy - np.sqrt((sxx - syy) ** 2 + 4 * sxy * sxy))
    ok = kept & (lam >= s["lk_quality"] * max(float(lam[kept].max()) if kept.any() else 0.0, 1e-9))
    # Lucas-Kanade from the block-matching vector
    T = a[yi, xi]
    bx = cv2.Sobel(b, cv2.CV_32F, 1, 0, ksize=3) / 8.0
    by = cv2.Sobel(b, cv2.CV_32F, 0, 1, ksize=3) / 8.0
    px = (centres[:, 0, None, None] + ox)        # block pixel positions in t
    py = (centres[:, 1, None, None] + oy)
    v = vec.astype(np.float32).copy()
    for _ in range(s["lk_iters"]):
        mx = (px + v[:, 0, None, None]).reshape(n * 2 * r, 2 * r).astype(np.float32)
        my = (py + v[:, 1, None, None]).reshape(n * 2 * r, 2 * r).astype(np.float32)
        I = cv2.remap(b, mx, my, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE).reshape(n, 2 * r, 2 * r)
        Ix = cv2.remap(bx, mx, my, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE).reshape(n, 2 * r, 2 * r)
        Iy = cv2.remap(by, mx, my, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE).reshape(n, 2 * r, 2 * r)
        e = I - T
        A, B, C = (Ix * Ix).sum((1, 2)), (Ix * Iy).sum((1, 2)), (Iy * Iy).sum((1, 2))
        ex, ey = (Ix * e).sum((1, 2)), (Iy * e).sum((1, 2))
        det = A * C - B * B
        safe = np.abs(det) > 1e-6
        dx = np.where(safe, -(C * ex - B * ey) / np.where(safe, det, 1), 0)
        dy = np.where(safe, -(A * ey - B * ex) / np.where(safe, det, 1), 0)
        step = np.hypot(dx, dy)
        scale = np.where(step > 1.0, 1.0 / np.maximum(step, 1e-9), 1.0)
        v[:, 0] += dx * scale
        v[:, 1] += dy * scale
    ok &= np.hypot(v[:, 0] - vec[:, 0], v[:, 1] - vec[:, 1]) <= s["lk_max_move"]
    return v, ok


def global_presearch(pt: list[np.ndarray], pk: list[np.ndarray], g_t: np.ndarray, g_k: np.ndarray, s: dict):
    """T1b: one global translation, at half-size pixels, by exhaustive search (+-presearch) at `presearch_level`
    halvings below half size, on the central `presearch_core` of the frame. (0, 0) in v1."""
    if not s.get("presearch"):
        return 0, 0
    a, b = g_t.astype(np.float32), g_k.astype(np.float32)
    for _ in range(s["presearch_level"]):
        a, b = cv2.pyrDown(a), cv2.pyrDown(b)
    h, w = a.shape
    S = s["presearch"]
    my, mx = int(round(h * (1 - s["presearch_core"]) / 2)), int(round(w * (1 - s["presearch_core"]) / 2))
    core = a[my:h - my, mx:w - mx]
    pad = cv2.copyMakeBorder(b, S, S, S, S, cv2.BORDER_REPLICATE)
    best, by, bx = np.inf, 0, 0
    for dy in range(-S, S + 1):
        for dx in range(-S, S + 1):
            sh = pad[S + my + dy:S + h - my + dy, S + mx + dx:S + w - mx + dx]
            c = float(np.mean((core - sh) ** 2))
            if c < best:
                best, by, bx = c, dy, dx
    f = 2 ** s["presearch_level"]
    return by * f, bx * f


def _pyramid(g: np.ndarray, levels: int) -> list[np.ndarray]:
    p = [g.astype(np.float32)]
    for _ in range(levels - 1):
        p.append(cv2.pyrDown(p[-1]))
    return p


def _centres(h: int, w: int, block: int, step: int):
    r = block // 2
    ys = np.arange(r, h - r + 1, step)
    xs = np.arange(r, w - r + 1, step)
    cy, cx = np.meshgrid(ys, xs, indexing="ij")
    return cy.ravel(), cx.ravel()


def _ssd_at(a, b, cy, cx, dy, dx, r):
    """Mean squared difference of the (2r x 2r) block of `a` at each centre against `b` at the centre + (dy, dx),
    integer displacements per block; `b` sampled with its edge repeated."""
    h, w = a.shape
    oy, ox = np.mgrid[-r:r, -r:r]
    ya = np.clip(cy[:, None, None] + oy, 0, h - 1)
    xa = np.clip(cx[:, None, None] + ox, 0, w - 1)
    yb = np.clip(ya + dy[:, None, None], 0, h - 1)
    xb = np.clip(xa + dx[:, None, None], 0, w - 1)
    d = a[ya, xa] - b[yb, xb]
    return (d * d).mean(axis=(1, 2))


def block_vectors(g_t: np.ndarray, g_k: np.ndarray, s: dict = SET):
    """Where each block of t is found in k. Full search at the coarsest level with box-filtered squared differences,
    a 3 x 3 refinement at each finer level, a parabola for the half pixel at the finest. Returns (centres (N, 2) as x,
    y in t; vectors (N, 2); kept (N,) bool). A block is left out when it is flat (std under flat_std codes) or when its
    best match is not clearly better than no motion and than its own worst neighbour (match_ratio)."""
    L = s["levels"]
    pt, pk = _pyramid(g_t, L), _pyramid(g_k, L)
    h0, w0 = pt[0].shape
    cy0, cx0 = _centres(h0, w0, s["block"], s["step"])
    n = cy0.size
    # coarsest level: every displacement in +-search, box-filtered
    a, b = pt[-1], pk[-1]
    f = 2 ** (L - 1)
    cyc, cxc = np.clip(cy0 // f, 0, a.shape[0] - 1), np.clip(cx0 // f, 0, a.shape[1] - 1)
    S = s["search"]
    k = max(4, s["block"] // 2)   # the block at the coarsest level, in its pixels (it covers 4x more of the picture)
    best = np.full(n, np.inf, np.float32)
    vy = np.zeros(n, np.int32)
    vx = np.zeros(n, np.int32)
    gy, gx = global_presearch(pt, pk, g_t, g_k, s)          # v2: the search centres on the global translation
    oy, ox = int(round(gy / f)), int(round(gx / f))
    P = S + max(abs(oy), abs(ox))
    pad = cv2.copyMakeBorder(b, P, P, P, P, cv2.BORDER_REPLICATE)
    for dy in range(oy - S, oy + S + 1):
        for dx in range(ox - S, ox + S + 1):
            sh = pad[P + dy:P + dy + a.shape[0], P + dx:P + dx + a.shape[1]]
            c = cv2.boxFilter((a - sh) ** 2, -1, (k, k), normalize=True, borderType=cv2.BORDER_REPLICATE)[cyc, cxc]
            better = c < best
            best[better], vy[better], vx[better] = c[better], dy, dx
    # finer levels: double, then the best of the 3 x 3 around it
    r = s["block"] // 2
    costs = None
    for lev in range(L - 2, -1, -1):
        a, b = pt[lev], pk[lev]
        fl = 2 ** lev
        cy, cx = np.clip(cy0 // fl, 0, a.shape[0] - 1), np.clip(cx0 // fl, 0, a.shape[1] - 1)
        vy, vx = vy * 2, vx * 2
        costs = np.stack([_ssd_at(a, b, cy, cx, vy + oy, vx + ox, r) for oy in (-1, 0, 1) for ox in (-1, 0, 1)])
        i = costs.argmin(axis=0)
        vy, vx = vy + (i // 3 - 1), vx + (i % 3 - 1)
        if lev == 0:
            costs = np.stack([_ssd_at(a, b, cy, cx, vy + oy, vx + ox, r) for oy in (-1, 0, 1) for ox in (-1, 0, 1)])
    # half-pixel: a parabola through the costs at -1, 0, +1 on each axis
    c = costs.reshape(3, 3, n)

    def parabola(lo, mid, hi):
        den = lo - 2 * mid + hi
        return np.where(den > 1e-6, np.clip(0.5 * (lo - hi) / np.maximum(den, 1e-6), -0.5, 0.5), 0.0)

    fy = vy + parabola(c[0, 1], c[1, 1], c[2, 1])
    fx = vx + parabola(c[1, 0], c[1, 1], c[1, 2])
    # which blocks to trust
    a = pt[0]
    oy, ox = np.mgrid[-r:r, -r:r]
    blk = a[np.clip(cy0[:, None, None] + oy, 0, h0 - 1), np.clip(cx0[:, None, None] + ox, 0, w0 - 1)]
    std = blk.reshape(n, -1).std(axis=1)
    zero = _ssd_at(pt[0], pk[0], cy0, cx0, np.zeros(n, np.int32), np.zeros(n, np.int32), r)
    worst = c.reshape(9, n).max(axis=0)
    bestc = c[1, 1]
    moved = (vy != 0) | (vx != 0)
    clear = (bestc <= s["match_ratio"] * worst) & (~moved | (bestc <= s["match_ratio"] * np.maximum(zero, 1e-6)))
    kept = (std >= s["flat_std"]) & clear
    centres = np.stack([cx0, cy0], axis=1).astype(np.float32)
    vec = np.stack([fx, fy], axis=1).astype(np.float32)
    if s.get("lk_iters"):                                   # v3 (T1c)
        vec, kept = lk_refine(g_t, g_k, centres, vec, kept, s)
    return centres, vec, kept


def h_block(g_t: np.ndarray, g_k: np.ndarray, s: dict = SET):
    """Homography t -> k by RANSAC on the kept block vectors; (H, inlier share, inlier mask, centres, vectors) or
    (None, 0, ...)."""
    centres, vec, kept = block_vectors(g_t, g_k, s)
    if kept.sum() < s["min_vectors"]:
        return None, 0.0, None, centres, vec
    p, q = centres[kept], centres[kept] + vec[kept]
    H, inl = cv2.findHomography(p, q, cv2.RANSAC, s["ransac_px"])
    if H is None:
        return None, 0.0, None, centres, vec
    mask = np.zeros(len(centres), bool)
    mask[np.flatnonzero(kept)[inl[:, 0] > 0]] = True
    return H.astype(np.float64), float(inl.mean()), mask, centres, vec


def _apply(H, xx, yy):
    X = H[0, 0] * xx + H[0, 1] * yy + H[0, 2]
    Y = H[1, 0] * xx + H[1, 1] * yy + H[1, 2]
    Z = H[2, 0] * xx + H[2, 1] * yy + H[2, 2]
    return X / Z, Y / Z


def h_block_local(g_t: np.ndarray, g_k: np.ndarray, s: dict = SET):
    """The global homography, refined per tile of a tiles x tiles grid by a homography fitted (RANSAC) to the vectors
    in that tile that agree with it within 3 x ransac_px; the tiles' maps blended bilinearly between tile centres. A
    tile with fewer than tile_min such vectors keeps the global map. Returns (mx, my, tiles refined) or None."""
    H, share, inl, centres, vec = h_block(g_t, g_k, s)
    if H is None:
        return None
    h, w = g_t.shape
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float64)
    gx, gy = _apply(H, xx, yy)
    T = s["tiles"]
    q = centres + vec
    px, py = _apply(H, centres[:, 0].astype(np.float64), centres[:, 1].astype(np.float64))
    agree = np.hypot(q[:, 0] - px, q[:, 1] - py) <= 3 * s["ransac_px"]
    mx, my = np.zeros((T, T, h, w)), np.zeros((T, T, h, w))
    refined = 0
    for i in range(T):
        for j in range(T):
            sel = agree & (centres[:, 1] >= i * h / T) & (centres[:, 1] < (i + 1) * h / T) \
                & (centres[:, 0] >= j * w / T) & (centres[:, 0] < (j + 1) * w / T)
            Ht = None
            if sel.sum() >= s["tile_min"]:
                Ht, _ = cv2.findHomography(centres[sel], q[sel], cv2.RANSAC, s["ransac_px"])
            if Ht is None:
                mx[i, j], my[i, j] = gx, gy
            else:
                mx[i, j], my[i, j] = _apply(Ht.astype(np.float64), xx, yy)
                refined += 1
    # bilinear weights between tile centres (clamped at the borders)
    ty = np.clip((yy / (h / T)) - 0.5, 0, T - 1)
    tx = np.clip((xx / (w / T)) - 0.5, 0, T - 1)
    i0, j0 = np.floor(ty).astype(int), np.floor(tx).astype(int)
    i1, j1 = np.minimum(i0 + 1, T - 1), np.minimum(j0 + 1, T - 1)
    fy, fx = ty - i0, tx - j0
    rows, cols = np.arange(h)[:, None], np.arange(w)[None, :]

    def blend(m):
        return ((1 - fy) * (1 - fx) * m[i0, j0, rows, cols] + (1 - fy) * fx * m[i0, j1, rows, cols]
                + fy * (1 - fx) * m[i1, j0, rows, cols] + fy * fx * m[i1, j1, rows, cols])

    return blend(mx).astype(np.float32), blend(my).astype(np.float32), refined
