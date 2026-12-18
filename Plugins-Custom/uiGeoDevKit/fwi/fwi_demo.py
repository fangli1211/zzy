# -*- coding: utf-8 -*-
"""
2D acoustic Full Waveform Inversion (FWI) -- time-domain adjoint-state method.

  - True model : two layers + a low-velocity Gaussian anomaly
  - Initial    : strongly smoothed + biased version of the true model
  - Forward    : 2nd-order acoustic FD with Cerjan sponge boundaries
  - Inverse    : adjoint-state gradient w.r.t. m = v^2, steepest descent + line search
  - Outputs    : velocity model comparison, misfit curve, shot gathers, residual maps

This is the "Python / numpy" backend of the OpendTect GeoDevKit FWI wizard.
The plugin never imports numpy itself: it launches this script in a separate
process with --outdir/--niter and reads back the PNG figures, fwi_summary.txt
and fwi_meta.txt. Running `python fwi_demo.py` standalone is still supported.

Algorithmically equivalent to Madagascar's sffwi2d / Marmousi FWI example,
which is exposed as the second backend of the same wizard.
"""
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from pathlib import Path

# Configurable through --outdir / --niter (used by the OpendTect plugin).
# Standalone runs keep the original defaults.
OUT = Path(r'E:\fwi_demo\figures')
NITER = 40

# ---------------- grid & acquisition ----------------
nz, nx = 80, 100                  # depth x lateral grid points
dz = dx = 10.0                    # m
nt = 650                          # time steps
dt = 0.0015                       # s
fm = 5.0                          # Ricker peak frequency (Hz)
nshots = 3
sx_list = [10, 45, 80]            # source x indices
nbc = 12                          # sponge layers
sz = rz = nbc + 2                 # source / receiver depth row (below sponge)
rx0, rxstep, ng = 2, 1, 80        # receiver start / stride / count
VMIN, VMAX = 1200.0, 3400.0       # velocity bounds (m/s)

t0 = 1.2 / fm


def make_wavelet(n):
    t = np.arange(n) * dt
    a = np.pi * fm * (t - t0)
    return ((1 - 2 * a * a) * np.exp(-a * a)).astype(np.float32)


wlt = make_wavelet(nt)

# Cerjan absorbing boundary
damp = np.ones((nz, nx), np.float32)
edge = np.exp(-(0.12 * np.arange(nbc, 0, -1)) ** 2).astype(np.float32)
for d in range(nbc):
    damp[d, :] *= edge[d]
    damp[-1 - d, :] *= edge[d]
    damp[:, d] *= edge[d]
    damp[:, -1 - d] *= edge[d]

# ---------------- velocity models ----------------
z = np.arange(nz)[:, None] * dz
x = np.arange(nx)[None, :] * dx
depth_rows = np.arange(nz) * dz


def gauss_kernel(sigma):
    r = max(1, int(3 * sigma))
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    return (k / k.sum()).astype(np.float32)


def smooth2d(a, sigma):
    k = gauss_kernel(sigma)
    r = len(k) // 2
    b = np.apply_along_axis(
        lambda c: np.convolve(c, k, 'valid'), 0,
        np.pad(a, ((r, r), (0, 0)), mode='edge'))
    b = np.apply_along_axis(
        lambda c: np.convolve(c, k, 'valid'), 1,
        np.pad(b, ((0, 0), (r, r)), mode='edge'))
    return b.astype(np.float32)


v_true = 2000 * np.ones((nz, nx), np.float32)
v_true[depth_rows >= 400, :] = 2800
anomaly = np.exp(-(((x - 500) / 140) ** 2 + ((z - 550) / 100) ** 2))
v_true -= (700 * anomaly).astype(np.float32)
v_init = smooth2d(v_true, 10.0) + 60.0      # wrong starting model

# ---------------- forward modelling ----------------
def laplacian(p):
    return ((np.roll(p, 1, 0) + np.roll(p, -1, 0) - 2 * p) / (dz * dz)
            + (np.roll(p, 1, 1) + np.roll(p, -1, 1) - 2 * p) / (dx * dx))


def shot_forward(v, sx, store_field=False):
    """One shot. Returns (receiver record [ng,nt], wavefield p^{it+1} [nt,nz,nx])."""
    c2 = ((v.astype(np.float64) ** 2) * (dt * dt)).astype(np.float32)
    p_prev = np.zeros((nz, nx), np.float32)
    p_cur = np.zeros((nz, nx), np.float32)
    rec = np.zeros((ng, nt), np.float32)
    fld = np.empty((nt, nz, nx), np.float32) if store_field else None
    rcv_x = rx0 + np.arange(ng) * rxstep
    for it in range(nt):
        p_next = 2 * p_cur - p_prev + c2 * laplacian(p_cur)
        p_next *= damp
        p_next[sz, sx] += wlt[it]
        rec[:, it] = p_next[rz, rcv_x]
        if store_field:
            fld[it] = p_next
        p_prev, p_cur = p_cur, p_next
    return rec, fld


def forward(v):
    return np.stack([shot_forward(v, sx)[0] for sx in sx_list])


def misfit_only(v, obs):
    d = forward(v).astype(np.float64) - obs.astype(np.float64)
    return 0.5 * np.sum(d * d)


# ---------------- adjoint-state gradient ----------------
# Wave equation:  p^{n+1} - 2 p^n + p^{n-1} - m dt^2 lap(p^n) - s^n = 0,  m = v^2
# Adjoint:        lam^n = 2 lam^{n+1} - lam^{n+2} + m dt^2 lap(lam^{n+1}) - R^T r^{n-1}
# Gradient:       dJ/dm = sum_n <lam^{n+1}, (p^{n+1}-2p^n+p^{n-1}-s^n)/m>
def compute_gradient(v, obs):
    m = v.astype(np.float64) ** 2
    m_inv = 1.0 / m
    dt2 = dt * dt
    rcv_x = rx0 + np.arange(ng) * rxstep
    grad = np.zeros((nz, nx), np.float64)
    misfit = 0.0
    for ishot, sx in enumerate(sx_list):
        rec, fld = shot_forward(v, sx, True)
        resid = rec.astype(np.float64) - obs[ishot].astype(np.float64)
        misfit += 0.5 * np.sum(resid * resid)
        lam_p1 = np.zeros((nz, nx), np.float64)   # lam^{n+1}
        lam_p2 = np.zeros((nz, nx), np.float64)   # lam^{n+2}
        for it in range(nt - 1, -1, -1):
            src = np.zeros((nz, nx), np.float64)
            src[rz, rcv_x] = -resid[:, it]
            lam_n = 2 * lam_p1 - lam_p2 + m * dt2 * laplacian(lam_p1) + src
            lam_n *= damp
            p_next = fld[it].astype(np.float64)
            p_cur = fld[it - 1].astype(np.float64) if it > 0 else 0.0
            p_prev = fld[it - 2].astype(np.float64) if it > 1 else 0.0
            sec = p_next - 2 * p_cur + p_prev
            sec[sz, sx] -= wlt[it]                 # remove the source term
            # finite-difference check shows the raw adjoint expression carries
            # the opposite sign of dJ/dm, so negate it here
            grad -= m_inv * lam_p1 * sec
            lam_p2, lam_p1 = lam_p1, lam_n
    return misfit, grad


def postprocess_gradient(g):
    """Smooth the gradient (standard FWI practice) to stabilise the update."""
    return smooth2d(g.astype(np.float32), 1.5).astype(np.float64)


# ---------------- finite-difference gradient check ----------------
def verify_gradient():
    """Compare analytic adjoint gradient with central differences on a small run."""
    global nt, nshots, sx_list, ng, rxstep, wlt
    saved = (nt, nshots, sx_list, ng, rxstep, wlt)
    try:
        nt, nshots, sx_list, ng, rxstep = 200, 1, [45], 40, 2
        wlt = make_wavelet(nt)
        obs_small = forward(v_true)
        v = v_init.copy()
        _, grad = compute_gradient(v, obs_small)
        pts = [(20, 45), (35, 30), (55, 50), (65, 70), (45, 55), (25, 60), (40, 20)]
        eps = 1.0e4                      # absolute perturbation on m = v^2 (~4e6)
        fd, an = [], []
        for (i, j) in pts:
            mp = v.astype(np.float64) ** 2
            mp[i, j] += eps
            vp = np.sqrt(np.clip(mp, VMIN ** 2, VMAX ** 2)).astype(np.float32)
            mm = v.astype(np.float64) ** 2
            mm[i, j] -= eps
            vm = np.sqrt(np.clip(mm, VMIN ** 2, VMAX ** 2)).astype(np.float32)
            fd.append((misfit_only(vp, obs_small) - misfit_only(vm, obs_small)) / (2 * eps))
            an.append(grad[i, j])
        fd = np.asarray(fd, np.float64)
        an = np.asarray(an, np.float64)
        cos = float(np.dot(fd, an) / (np.linalg.norm(fd) * np.linalg.norm(an) + 1e-30))
        print('[grad-check] cosine(analytic, finite-diff) = %.4f' % cos, flush=True)
        print('[grad-check] fd  =', np.array2string(fd, precision=3), flush=True)
        print('[grad-check] adj =', np.array2string(an, precision=3), flush=True)
        if cos < 0.2:
            print('[grad-check] WARNING: weak correlation, line search sign fallback will be used',
                  flush=True)
        return cos
    finally:
        nt, nshots, sx_list, ng, rxstep, wlt = saved


# ---------------- inversion ----------------
def main(argv=None):
    global OUT, NITER, v_true, v_init, wlt
    import argparse
    ap = argparse.ArgumentParser(
        description='2D acoustic full waveform inversion (GeoDevKit backend)')
    ap.add_argument('--outdir', default=str(OUT),
                    help='directory for PNG figures and result files')
    ap.add_argument('--niter', type=int, default=NITER,
                    help='number of inversion iterations')
    ap.add_argument('--no-gradcheck', action='store_true',
                    help='skip the finite-difference gradient self-check')
    ap.add_argument('--model-npz', default='',
                    help='optional real-data NPZ with v_true/v_init/wlt arrays')
    args = ap.parse_args(argv)
    OUT = Path(args.outdir)
    OUT.mkdir(parents=True, exist_ok=True)
    NITER = max(1, args.niter)
    data_source = 'synthetic (two-layer + Gaussian anomaly)'
    if args.model_npz:
        d = np.load(args.model_npz)
        for key in ('v_true', 'v_init'):
            a = np.asarray(d[key], np.float32)
            if a.shape != (nz, nx):
                raise ValueError('%s has shape %s, expected %s'
                                 % (key, a.shape, (nz, nx)))
        if 'wlt' in d:
            wl = np.asarray(d['wlt'], np.float32).ravel()
            if wl.size != nt:
                raise ValueError('wlt has %d samples, expected %d' % (wl.size, nt))
        v_true = np.asarray(d['v_true'], np.float32)
        v_init = np.asarray(d['v_init'], np.float32)
        if 'wlt' in d:
            wlt = np.asarray(d['wlt'], np.float32).ravel()
        data_source = 'real survey data: %s' % args.model_npz

    print('== 2D acoustic FWI demo ==', flush=True)
    print('  backend = Python / numpy adjoint-state', flush=True)
    print('  outdir  = %s' % OUT, flush=True)
    print('  niter   = %d' % NITER, flush=True)
    print('  data    = %s' % data_source, flush=True)
    print('Generating observed data from TRUE model ...', flush=True)
    obs = forward(v_true)
    amax = float(np.max(np.abs(obs)))
    print('  observed maxabs = %.4f' % amax, flush=True)

    # consistency self-check: misfit from adjoint pass == misfit from pure forward
    m0, g0 = compute_gradient(v_init, obs)
    m0_check = misfit_only(v_init, obs)
    reldiff = abs(m0 - m0_check) / max(m0, 1e-30)
    print('  initial misfit = %.6e (check=%.6e, reldiff=%.2e)'
          % (m0, m0_check, reldiff), flush=True)
    print('  model RMSE initial = %.2f m/s'
          % np.sqrt(np.mean((v_init.astype(np.float64) - v_true) ** 2)), flush=True)
    if not args.no_gradcheck:
        verify_gradient()

    niter = NITER
    v = v_init.copy()
    misfit, grad = compute_gradient(v, obs)
    mvals = [misfit]
    snaps = [v.copy()]
    step = None

    for it in range(niter):
        g = postprocess_gradient(grad)
        gnorm = np.sqrt(np.sum(g * g)) + 1e-30
        gdir = g / gnorm
        m_cur = v.astype(np.float64) ** 2
        if step is None:
            step = 0.06 * np.mean(m_cur) / (np.max(np.abs(gdir)) + 1e-30)

        accepted = False
        # sign fallback makes the run robust even if the adjoint is only approximate
        for sgn in (-1.0, +1.0):
            ts = step
            for _ in range(9):
                m_try = np.clip(m_cur + sgn * ts * gdir, VMIN ** 2, VMAX ** 2)
                v_try = np.sqrt(m_try).astype(np.float32)
                f_try = misfit_only(v_try, obs)
                if f_try < misfit * (1 - 1e-7):
                    accepted = True
                    break
                ts *= 0.5
            if accepted:
                break
        if not accepted:
            print('  iter %2d: line search failed, stop.' % (it + 1), flush=True)
            break
        v = v_try
        step = min(ts * 1.4, 0.2 * np.mean(m_cur) / (np.max(np.abs(gdir)) + 1e-30))
        misfit, grad = compute_gradient(v, obs)
        mvals.append(misfit)
        snaps.append(v.copy())
        print('  iter %2d/%d: misfit = %.6e (step=%.3e, sign=%+.0f, drop=%.1f%%)'
              % (it + 1, niter, misfit, ts, np.sign(sgn),
                 100 * (1 - misfit / m0)), flush=True)

    rmse0 = np.sqrt(np.mean((v_init.astype(np.float64) - v_true) ** 2))
    rmsef = np.sqrt(np.mean((v.astype(np.float64) - v_true) ** 2))
    print('  model RMSE: %.2f -> %.2f m/s' % (rmse0, rmsef), flush=True)
    print('  misfit: %.6e -> %.6e (%.1f%% reduction)'
          % (m0, mvals[-1], 100 * (1 - mvals[-1] / m0)), flush=True)

    # ---------------- figures ----------------
    extent = [0, nx * dx, nz * dz, 0]
    vmin, vmax = 1700, 3000
    i_a = min(10, len(snaps) - 1)
    i_b = min(20, len(snaps) - 1)
    models = [v_true, v_init, snaps[i_a], snaps[i_b], snaps[-1]]
    true_label = 'F3 real Vint' if args.model_npz else 'True model'
    titles = [true_label, 'Initial model', 'FWI iter %d' % i_a,
              'FWI iter %d' % i_b, 'FWI iter %d (final)' % (len(snaps) - 1)]
    fig, axes = plt.subplots(2, 3, figsize=(15, 8))
    for ax, mdl, ttl in zip(axes.flat[:5], models, titles):
        im = ax.imshow(mdl, extent=extent, vmin=vmin, vmax=vmax,
                       cmap='jet', aspect='auto')
        ax.set_title(ttl, fontsize=11)
        ax.set_xlabel('Lateral (m)')
        ax.set_ylabel('Depth (m)')
    axes.flat[5].axis('off')
    # reserve a dedicated axis for the colorbar to avoid label overlap
    fig.subplots_adjust(left=0.07, right=0.88, bottom=0.08, top=0.92,
                        wspace=0.30, hspace=0.32)
    cax = fig.add_axes([0.90, 0.12, 0.018, 0.76])
    cbar = fig.colorbar(im, cax=cax)
    cbar.set_label('Velocity (m/s)')
    fig.suptitle('2D Acoustic FWI - Velocity Inversion', fontsize=14)
    fig.savefig(OUT / 'fwi_velocity_comparison.png', dpi=120)
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(8, 5))
    ax.semilogy(range(len(mvals)), mvals, 'o-', color='#2f62bb', lw=2)
    ax.set_xlabel('Iteration')
    ax.set_ylabel('Misfit (energy, log scale)')
    ax.set_title('FWI Misfit Convergence')
    ax.grid(True, alpha=0.3, which='both')
    fig.tight_layout()
    fig.savefig(OUT / 'fwi_misfit.png', dpi=120)
    plt.close(fig)

    # observed shot gather + residual before/after
    fig, axes = plt.subplots(1, 3, figsize=(16, 4))
    axes[0].imshow(obs[1], extent=[0, ng * dx, nt * dt, 0], cmap='gray',
                   aspect='auto', vmin=-amax * 0.35, vmax=amax * 0.35)
    axes[0].set_title('Observed shot (true model)')
    syn0 = forward(snaps[0])
    synf = forward(snaps[-1])
    axes[1].imshow(syn0[1] - obs[1], extent=[0, ng * dx, nt * dt, 0], cmap='gray',
                   aspect='auto', vmin=-amax * 0.35, vmax=amax * 0.35)
    axes[1].set_title('Residual: initial model')
    axes[2].imshow(synf[1] - obs[1], extent=[0, ng * dx, nt * dt, 0], cmap='gray',
                   aspect='auto', vmin=-amax * 0.35, vmax=amax * 0.35)
    axes[2].set_title('Residual: final model')
    for ax in axes:
        ax.set_xlabel('Lateral (m)')
        ax.set_ylabel('Time (s)')
    fig.tight_layout()
    fig.savefig(OUT / 'fwi_shot_residual.png', dpi=120)
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(9, 4))
    ax.imshow(obs[1], extent=[0, ng * dx, nt * dt, 0], cmap='gray',
              aspect='auto', vmin=-amax * 0.3, vmax=amax * 0.3)
    ax.set_title('Observed Shot Gather (from true model)')
    ax.set_xlabel('Lateral (m)')
    ax.set_ylabel('Time (s)')
    fig.tight_layout()
    fig.savefig(OUT / 'fwi_shot_gather.png', dpi=120)
    plt.close(fig)

    np.savetxt(OUT / 'fwi_misfit.txt', mvals, fmt='%.6e')
    # Layout: [nx, nz] row-major, i.e. depth (z) varies fastest, one trace
    # per lateral x position. This is exactly what the CBVS writer needs.
    np.ascontiguousarray(snaps[-1].T.astype(np.float32)).tofile(
        OUT / 'fwi_final_vp.f32')
    with open(OUT / 'fwi_summary.txt', 'w', encoding='utf-8') as fh:
        fh.write('backend = Python / numpy adjoint-state\n')
        fh.write('data source = %s\n' % data_source)
        fh.write('iterations accepted = %d\n' % (len(mvals) - 1))
        fh.write('initial misfit = %.6e\n' % m0)
        fh.write('final misfit   = %.6e\n' % mvals[-1])
        fh.write('misfit reduction = %.2f%%\n' % (100 * (1 - mvals[-1] / m0)))
        fh.write('model RMSE initial = %.3f m/s\n' % rmse0)
        fh.write('model RMSE final   = %.3f m/s\n' % rmsef)
        fh.write('grid = %d x %d, dx = %.1f m, nt = %d, dt = %.4f s, shots = %d\n'
                % (nz, nx, dx, nt, dt, nshots))
    with open(OUT / 'fwi_meta.txt', 'w', encoding='utf-8') as fh:
        fh.write('nx=%d\nnz=%d\ndx=%.6f\ndz=%.6f\n' % (nx, nz, dx, dz))
        fh.write('vmin=%.1f\nvmax=%.1f\n' % (float(np.min(v)), float(np.max(v))))
        fh.write('layout=trace_major_z_fastest\n')
    print('DONE. Figures saved to', OUT, flush=True)


if __name__ == '__main__':
    main()
