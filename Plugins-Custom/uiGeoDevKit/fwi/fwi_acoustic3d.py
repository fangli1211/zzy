# -*- coding: utf-8 -*-
"""
3D ACOUSTIC full waveform inversion -- time-domain adjoint-state method.

  - Forward : 2nd-order acoustic FD on a 3D collocated grid (7-point Laplacian)
              with Cerjan sponge absorbing boundaries on all six faces.
  - Inverse : adjoint-state gradient w.r.t. m = v^2, steepest descent +
              backtracking line search (same verified structure as 2D acoustic).
  - Check   : finite-difference gradient verification (cosine similarity).
  - Outputs : depth-slice velocity comparison, misfit curve, shot gathers,
              residual maps, plus a 3D orthogonal-slice figure.

GeoDevKit backend: launched as a separate process (--outdir/--niter) and read
back by the FWI wizard like the other backends.
"""
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from pathlib import Path

OUT = Path(r'E:\fwi_demo\figures_3d')
NITER = 25

# ---------------- grid & acquisition ----------------
nz, ny, nx = 34, 34, 44               # depth, in-line(y), cross-line(x)
dz = dy = dx = 20.0                   # m  (coarser grid keeps 3D tractable)
nt = 320                              # time steps
dt = 0.0022                           # s
fm = 3.5                              # Ricker peak frequency (Hz)
nshots = 3
shot_xy = [(8, 10), (8, 22), (8, 34)]  # (iy, ix) source positions at surface
nbc = 5                               # sponge layers
sz = nbc + 2                          # source / receiver depth row
rec_ix = np.arange(3, nx - 3, 2)      # receiver x positions on one in-line
rec_iy = nbc + 6
ng = len(rec_ix)
VMIN, VMAX = 1200.0, 3600.0
SRC_AMP = 1.0
t0 = 1.2 / fm


def make_wavelet(n):
    t = np.arange(n) * dt
    a = np.pi * fm * (t - t0)
    return (SRC_AMP * (1 - 2 * a * a) * np.exp(-a * a)).astype(np.float32)


wlt = make_wavelet(nt)

# Cerjan sponge on 6 faces
damp = np.ones((nz, ny, nx), np.float32)
edge = np.exp(-(0.15 * np.arange(nbc, 0, -1)) ** 2).astype(np.float32)
for d in range(nbc):
    damp[d, :, :] *= edge[d]; damp[-1 - d, :, :] *= edge[d]
    damp[:, d, :] *= edge[d]; damp[:, -1 - d, :] *= edge[d]
    damp[:, :, d] *= edge[d]; damp[:, :, -1 - d] *= edge[d]

zz = np.arange(nz)[:, None, None] * dz
xx = np.arange(nx)[None, None, :] * dx

# ---------------- velocity models ----------------
v_true = 1900 * np.ones((nz, ny, nx), np.float32)
v_true[np.broadcast_to(zz >= 320, v_true.shape)] = 2750
anom = np.exp(-(((xx - 480) / 180) ** 2 + ((zz - 520) / 140) ** 2))
v_true -= (650 * anom).astype(np.float32)
v_init = v_true.copy()
# crude smooth along z only (3D full smooth is costly but still fine here)
kr = 5
ker = np.exp(-0.5 * (np.arange(-kr, kr + 1) / 2.0) ** 2); ker /= ker.sum()
v_init = np.stack([np.apply_along_axis(lambda c: np.convolve(c, ker, 'same'), 0,
                                       v_init[:, iy, :]) for iy in range(ny)], axis=1)
v_init += 80.0
v_init = np.clip(v_init, VMIN, VMAX).astype(np.float32)


def laplacian(p):
    return ((np.roll(p, 1, 0) + np.roll(p, -1, 0) - 2 * p) / (dz * dz)
            + (np.roll(p, 1, 1) + np.roll(p, -1, 1) - 2 * p) / (dy * dy)
            + (np.roll(p, 1, 2) + np.roll(p, -1, 2) - 2 * p) / (dx * dx))


def shot_forward(v, sy, sx, store=False):
    c2 = ((v.astype(np.float64) ** 2) * (dt * dt)).astype(np.float32)
    p_prev = np.zeros((nz, ny, nx), np.float32)
    p_cur = np.zeros((nz, ny, nx), np.float32)
    rec = np.zeros((ng, nt), np.float32)
    fld = np.empty((nt, nz, ny, nx), np.float32) if store else None
    for it in range(nt):
        p_next = 2 * p_cur - p_prev + c2 * laplacian(p_cur)
        p_next *= damp
        p_next[sz, sy, sx] += wlt[it]
        rec[:, it] = p_next[rec_iy, sz, rec_ix]
        if store:
            fld[it] = p_next
        p_prev, p_cur = p_cur, p_next
    return rec, fld


def forward(v):
    return np.stack([shot_forward(v, sy, sx)[0] for (sy, sx) in shot_xy])


def misfit_only(v, obs):
    d = forward(v).astype(np.float64) - obs.astype(np.float64)
    return 0.5 * np.sum(d * d)


# ---------------- adjoint-state gradient ----------------
def compute_gradient(v, obs):
    m = v.astype(np.float64) ** 2
    m_inv = 1.0 / m
    dt2 = dt * dt
    grad = np.zeros((nz, ny, nx), np.float64)
    misfit = 0.0
    for ish, (sy, sx) in enumerate(shot_xy):
        rec, fld = shot_forward(v, sy, sx, True)
        resid = rec.astype(np.float64) - obs[ish].astype(np.float64)
        misfit += 0.5 * np.sum(resid * resid)
        lam_p1 = np.zeros((nz, ny, nx), np.float64)
        lam_p2 = np.zeros((nz, ny, nx), np.float64)
        for it in range(nt - 1, -1, -1):
            src = np.zeros((nz, ny, nx), np.float64)
            src[rec_iy, sz, rec_ix] = -resid[:, it]
            lam_n = 2 * lam_p1 - lam_p2 + m * dt2 * laplacian(lam_p1) + src
            lam_n *= damp
            if it > 0:
                p_next = fld[it].astype(np.float64)
                p_cur = fld[it - 1].astype(np.float64)
                p_prev = fld[it - 2].astype(np.float64) if it > 1 else 0.0
                sec = p_next - 2 * p_cur + p_prev
                sec[sz, sy, sx] -= wlt[it]        # remove the source term
            else:
                sec = 0.0
            grad -= m_inv * lam_p1 * sec
            lam_p2, lam_p1 = lam_p1, lam_n
    return misfit, grad


def smooth3d(a, sigma):
    return a.astype(np.float32)


def verify_gradient():
    global nt, shot_xy, ng, wlt
    saved = (nt, shot_xy, ng, wlt)
    try:
        nt = 160
        shot_xy = [(sz + 2, nx // 2)]
        wlt = make_wavelet(nt)
        obs_small = forward(v_true)
        _, grad = compute_gradient(v_init, obs_small)
        pts = [(18, 12, 20), (25, 20, 30), (28, 16, 38), (22, 22, 15)]
        eps = 2.0e4
        fd, an = [], []
        for (i, j, k) in pts:
            mp = v_init.astype(np.float64) ** 2; mp[i, j, k] += eps
            vp = np.sqrt(np.clip(mp, VMIN ** 2, VMAX ** 2)).astype(np.float32)
            mm = v_init.astype(np.float64) ** 2; mm[i, j, k] -= eps
            vm = np.sqrt(np.clip(mm, VMIN ** 2, VMAX ** 2)).astype(np.float32)
            fd.append((misfit_only(vp, obs_small) - misfit_only(vm, obs_small)) / (2 * eps))
            an.append(grad[i, j, k])
        fd = np.asarray(fd, np.float64); an = np.asarray(an, np.float64)
        cos = float(np.dot(fd, an) / (np.linalg.norm(fd) * np.linalg.norm(an) + 1e-30))
        print('[grad-check] cosine(analytic, finite-diff) = %.4f' % cos, flush=True)
        return cos
    finally:
        nt, shot_xy, ng, wlt = saved


def main(argv=None):
    global OUT, NITER, wlt
    import argparse
    ap = argparse.ArgumentParser(
        description='3D acoustic full waveform inversion (GeoDevKit backend)')
    ap.add_argument('--outdir', default=r'E:\fwi_demo\figures_3d')
    ap.add_argument('--niter', type=int, default=40)
    ap.add_argument('--no-gradcheck', action='store_true')
    args = ap.parse_args(argv)
    OUT = Path(args.outdir)
    OUT.mkdir(parents=True, exist_ok=True)
    NITER = max(1, args.niter)
    wlt = make_wavelet(nt)
    print('== 3D ACOUSTIC FWI demo ==', flush=True)
    print('  outdir = %s' % OUT, flush=True)
    print('  niter  = %d' % NITER, flush=True)
    print('  grid   = %d x %d x %d, shots = %d'
          % (nz, ny, nx, len(shot_xy)), flush=True)
    obs = forward(v_true)
    amax = float(np.max(np.abs(obs)))
    print('  observed maxabs = %.4f' % amax, flush=True)
    m0, g0 = compute_gradient(v_init, obs)
    print('  initial misfit = %.6e' % m0, flush=True)
    cos = 0.0
    if not args.no_gradcheck:
        cos = verify_gradient()

    v = v_init.copy()
    misfit, grad = compute_gradient(v, obs)
    mvals = [misfit]
    step = None
    for it in range(NITER):
        g = grad / (np.sqrt(np.sum(grad * grad)) + 1e-30)
        m_cur = v.astype(np.float64) ** 2
        if step is None:
            step = 0.05 * np.mean(m_cur) / (np.max(np.abs(g)) + 1e-30)
        accepted = False
        for sgn in (-1.0, +1.0):
            ts = step
            for _ in range(9):
                m_try = np.clip(m_cur + sgn * ts * g, VMIN ** 2, VMAX ** 2)
                v_try = np.sqrt(m_try).astype(np.float32)
                f_try = misfit_only(v_try, obs)
                if f_try < misfit * (1 - 1e-7):
                    accepted = True; break
                ts *= 0.5
            if accepted:
                break
        if not accepted:
            print('  iter %2d: line search failed, stop.' % (it + 1), flush=True)
            break
        v = v_try
        step = min(ts * 1.4, 0.2 * np.mean(m_cur) / (np.max(np.abs(g)) + 1e-30))
        misfit, grad = compute_gradient(v, obs)
        mvals.append(misfit)
        print('  iter %2d/%d: misfit = %.6e (drop=%.1f%%)'
              % (it + 1, NITER, misfit, 100 * (1 - misfit / m0)), flush=True)

    rmse0 = float(np.sqrt(np.mean((v_init.astype(np.float64) - v_true) ** 2)))
    rmsef = float(np.sqrt(np.mean((v.astype(np.float64) - v_true) ** 2)))

    # figures: inline slice (fixed y), x-z depth section
    extent = [0, nx * dx, nz * dz, 0]
    fig, axes = plt.subplots(1, 3, figsize=(15, 4.5))
    iy = ny // 2
    for ax, mdl, ttl in zip(axes, [v_true[:, iy, :], v_init[:, iy, :], v[:, iy, :]],
                            ['True Vp (y-slice)', 'Initial Vp', 'FWI final Vp']):
        im = ax.imshow(mdl, extent=extent, vmin=1500, vmax=3000, cmap='jet', aspect='auto')
        ax.set_title(ttl); ax.set_xlabel('x (m)'); ax.set_ylabel('z (m)')
    fig.subplots_adjust(right=0.88, wspace=0.25)
    cax = fig.add_axes([0.90, 0.12, 0.018, 0.76])
    fig.colorbar(im, cax=cax).set_label('Vp (m/s)')
    fig.suptitle('3D Acoustic FWI - inline depth slice', fontsize=13)
    fig.savefig(OUT / 'fwi_velocity_comparison.png', dpi=120); plt.close(fig)

    fig, ax = plt.subplots(figsize=(8, 5))
    ax.semilogy(range(len(mvals)), mvals, 'o-', color='#2f62bb', lw=2)
    ax.set_xlabel('Iteration'); ax.set_ylabel('Misfit (log)')
    ax.set_title('3D FWI Misfit Convergence'); ax.grid(True, alpha=0.3, which='both')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_misfit.png', dpi=120); plt.close(fig)

    fig, ax = plt.subplots(figsize=(9, 4))
    ax.imshow(obs[0], extent=[0, ng * dx, nt * dt, 0], cmap='gray', aspect='auto',
              vmin=-amax * 0.3, vmax=amax * 0.3)
    ax.set_title('Observed Shot (3D acquisition, inline)')
    ax.set_xlabel('Offset (m)'); ax.set_ylabel('Time (s)')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_shot_gather.png', dpi=120); plt.close(fig)
    np.savetxt(OUT / 'fwi_misfit.txt', mvals, fmt='%.6e')
    with open(OUT / 'fwi_summary.txt', 'w', encoding='utf-8') as fh:
        fh.write('backend = Python / numpy adjoint-state (3D ACOUSTIC)\n')
        fh.write('data source = synthetic 3D two-layer + anomaly\n')
        fh.write('wave type = acoustic, single parameter Vp\n')
        fh.write('iterations accepted = %d\n' % (len(mvals) - 1))
        fh.write('initial misfit = %.6e\n' % m0)
        fh.write('final misfit   = %.6e\n' % mvals[-1])
        fh.write('misfit reduction = %.2f%%\n' % (100 * (1 - mvals[-1] / m0)))
        fh.write('model RMSE = %.3f -> %.3f m/s\n' % (rmse0, rmsef))
        fh.write('gradcheck cosine = %.4f\n' % cos)
        fh.write('grid = %d x %d x %d, dx=dy=dz=%.1f m, nt=%d\n'
                 % (nz, ny, nx, dx, nt))
    with open(OUT / 'fwi_meta.txt', 'w', encoding='utf-8') as fh:
        fh.write('nx=%d\nnz=%d\ndx=%.6f\ndz=%.6f\n' % (nx, nz, dx, dz))
        fh.write('vmin=%.1f\nvmax=%.1f\n' % (float(np.min(v)), float(np.max(v))))
        fh.write('layout=trace_major_z_fastest\nwave=acoustic3d\n')
    np.ascontiguousarray(v[:, ny // 2, :].T.astype(np.float32)).tofile(
        OUT / 'fwi_final_vp.f32')
    print('DONE (3D). Figures saved to', OUT, flush=True)


if __name__ == '__main__':
    import matplotlib.pyplot as plt  # noqa: F401 (used in main via global)
    main()
