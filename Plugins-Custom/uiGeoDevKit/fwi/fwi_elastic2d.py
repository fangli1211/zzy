# -*- coding: utf-8 -*-
"""
2D ELASTIC full waveform inversion (P-SV, Vp/Vs two-parameter) --
time-domain adjoint-state method, GeoDevKit backend.

  - Forward : 2nd-order displacement elastic equation on a collocated grid,
              Lamé parameters lambda=Vp^2-2Vs^2, mu=Vs^2 (rho=1),
              Cerjan sponge absorbing boundaries.
  - Inverse : adjoint-state gradient w.r.t. lambda & mu, chain rule to Vp/Vs,
              steepest descent + backtracking line search.
  - Check   : finite-difference gradient verification (cosine similarity).
  - Outputs : Vp/Vs model comparison, misfit curve, shot gathers, residual maps.

The plugin launches this script as a separate process (--outdir/--niter) and
reads back PNG figures plus fwi_summary.txt / fwi_meta.txt, exactly like the
acoustic backend. Output file names are kept identical so the wizard reuses
all existing figure/import plumbing; Vp/Vs extra products are added alongside.
"""
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from pathlib import Path

OUT = Path(r'E:\fwi_demo\figures_elastic')
NITER = 30

# ---------------- grid & acquisition ----------------
nz, nx = 60, 80                  # depth x lateral grid points
dz = dx = 10.0                   # m
nt = 420                         # time steps
dt = 0.0010                      # s  (stable for Vp<=3400, dx=10: dt<dx/(Vp*sqrt2)~2ms)
fm = 4.0                         # Ricker peak frequency (Hz)
nshots = 3
sx_list = [12, 40, 68]           # source x indices (surface)
nbc = 10                         # sponge layers
sz = rz = nbc + 3                # source / receiver row (below sponge)
rx0, rxstep, ng = 3, 1, 74       # receiver start / stride / count
VMIN_VP, VMAX_VP = 1200.0, 3600.0
VMIN_VS, VMAX_VS = 500.0, 2100.0
RHO = 1.0
SRC_AMP = 2.0e4               # scale the displacement source to a healthy amplitude

t0 = 1.2 / fm


def make_wavelet(n):
    t = np.arange(n) * dt
    a = np.pi * fm * (t - t0)
    return ((1 - 2 * a * a) * np.exp(-a * a)).astype(np.float32)


wlt = make_wavelet(nt)

# Cerjan absorbing boundary (applied to displacement each step)
damp = np.ones((nz, nx), np.float32)
edge = np.exp(-(0.15 * np.arange(nbc, 0, -1)) ** 2).astype(np.float32)
for d in range(nbc):
    damp[d, :] *= edge[d]
    damp[-1 - d, :] *= edge[d]
    damp[:, d] *= edge[d]
    damp[:, -1 - d] *= edge[d]

z = np.arange(nz)[:, None] * dz
x = np.arange(nx)[None, :] * dx
depth_rows = np.arange(nz) * dz


def smooth2d(a, sigma):
    r = max(1, int(3 * sigma))
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    k = (k / k.sum()).astype(np.float32)
    b = np.apply_along_axis(lambda c: np.convolve(c, k, 'valid'), 0,
                            np.pad(a, ((r, r), (0, 0)), mode='edge'))
    b = np.apply_along_axis(lambda c: np.convolve(c, k, 'valid'), 1,
                            np.pad(b, ((0, 0), (r, r)), mode='edge'))
    return b.astype(np.float32)


# ---------------- true / initial elastic models ----------------
vp_true = 1900 * np.ones((nz, nx), np.float32)
vp_true[depth_rows >= 350, :] = 2700
anom = np.exp(-(((x - 520) / 150) ** 2 + ((z - 520) / 110) ** 2))
vp_true -= (650 * anom).astype(np.float32)
vs_true = (vp_true / 1.75).astype(np.float32)
vs_true[depth_rows >= 350, :] *= 1.02

vp_init = smooth2d(vp_true, 12.0) + 70.0
vs_init = smooth2d(vs_true, 12.0) + 45.0


def lame(vp, vs):
    vp64 = vp.astype(np.float64)
    vs64 = vs.astype(np.float64)
    lam = (RHO * (vp64 ** 2 - 2 * vs64 ** 2)).astype(np.float64)
    mu = (RHO * vs64 ** 2).astype(np.float64)
    return lam, mu


# ---------------- spatial derivative operators ----------------
def Dx(a):
    return (np.roll(a, -1, 1) - np.roll(a, 1, 1)) / (2 * dx)


def Dz(a):
    return (np.roll(a, -1, 0) - np.roll(a, 1, 0)) / (2 * dz)


def Dxx(a):
    return (np.roll(a, -1, 1) + np.roll(a, 1, 1) - 2 * a) / (dx * dx)


def Dzz(a):
    return (np.roll(a, -1, 0) + np.roll(a, 1, 0) - 2 * a) / (dz * dz)


def Dxz(a):
    # Dx(Dz(a)) -- second mixed derivative, symmetric
    return Dx(Dz(a))


def elastodynamic_op(ux, uz, lam, mu):
    div = Dx(ux) + Dz(uz)
    lux = (lam + 2 * mu) * Dxx(ux) + mu * Dzz(ux) + (lam + mu) * Dxz(uz)
    luz = (lam + 2 * mu) * Dzz(uz) + mu * Dxx(uz) + (lam + mu) * Dxz(ux)
    return lux, luz


# ---------------- forward ----------------
def shot_forward(vp, vs, sx, store=False):
    """One shot. Returns (rec_u [ng,nt,2], field [nt,2,nz,nx])."""
    lam, mu = lame(vp, vs)
    uxp = np.zeros((nz, nx), np.float32)
    uzp = np.zeros((nz, nx), np.float32)
    ux = np.zeros((nz, nx), np.float32)
    uz = np.zeros((nz, nx), np.float32)
    rec = np.zeros((ng, nt, 2), np.float32)
    fld = np.empty((nt, 2, nz, nx), np.float32) if store else None
    rcv_x = rx0 + np.arange(ng) * rxstep
    dt2 = dt * dt
    for it in range(nt):
        lux, luz = elastodynamic_op(ux, uz, lam, mu)
        nux = 2 * ux - uxp + dt2 * lux / RHO
        nuz = 2 * uz - uzp + dt2 * luz / RHO
        nuz[sz, sx] += SRC_AMP * dt2 * wlt[it] / RHO   # vertical point force
        nux *= damp
        nuz *= damp
        rec[:, it, 0] = nux[rz, rcv_x]
        rec[:, it, 1] = nuz[rz, rcv_x]
        if store:
            fld[it, 0] = nux   # u^{it+1}, same time convention as acoustic backend
            fld[it, 1] = nuz
        uxp, ux = ux, nux
        uzp, uz = uz, nuz
    return rec, fld


def forward(vp, vs):
    return np.stack([shot_forward(vp, vs, sx)[0] for sx in sx_list])


def misfit_only(vp, vs, obs):
    syn = forward(vp, vs).astype(np.float64)
    d = syn - obs.astype(np.float64)
    return 0.5 * np.sum(d * d)


# ---------------- adjoint-state gradient ----------------
def compute_gradient(vp, vs, obs):
    lam, mu = lame(vp, vs)
    rcv_x = rx0 + np.arange(ng) * rxstep
    dt2 = dt * dt / RHO
    g_lam = np.zeros((nz, nx), np.float64)
    g_mu = np.zeros((nz, nx), np.float64)
    misfit = 0.0
    for ishot, sx in enumerate(sx_list):
        rec, fld = shot_forward(vp, vs, sx, True)
        resid = obs[ishot].astype(np.float64) - rec.astype(np.float64)
        misfit += 0.5 * np.sum(resid * resid)
        lp1x = np.zeros((nz, nx), np.float64)   # lam^{n+1}
        lp1z = np.zeros((nz, nx), np.float64)
        lp2x = np.zeros((nz, nx), np.float64)   # lam^{n+2}
        lp2z = np.zeros((nz, nx), np.float64)
        for it in range(nt - 1, -1, -1):
            srcx = np.zeros((nz, nx), np.float64)
            srcz = np.zeros((nz, nx), np.float64)
            srcx[rz, rcv_x] = resid[:, it, 0]
            srcz[rz, rcv_x] = resid[:, it, 1]
            ax, az = elastodynamic_op(lp1x, lp1z, lam, mu)
            lnx = 2 * lp1x - lp2x + dt2 * ax + srcx
            lnz = 2 * lp1z - lp2z + dt2 * az + srcz
            lnx *= damp
            lnz *= damp
            # forward displacement at time n (stored u^{it}, since fld holds u^{it+1})
            if it > 0:
                fux = fld[it - 1, 0].astype(np.float64)
                fuz = fld[it - 1, 1].astype(np.float64)
            else:
                fux = np.zeros((nz, nx), np.float64)
                fuz = np.zeros((nz, nx), np.float64)
            dxx_ux, dzz_ux, dxz_ux = Dxx(fux), Dzz(fux), Dxz(fux)
            dxx_uz, dzz_uz, dxz_uz = Dxx(fuz), Dzz(fuz), Dxz(fuz)
            dl = (lp1x * (dxx_ux + dxz_uz) + lp1z * (dzz_uz + dxz_ux))
            dm = (lp1x * (2 * dxx_ux + dzz_ux + dxz_uz)
                  + lp1z * (2 * dzz_uz + dxx_uz + dxz_ux))
            g_lam -= dt2 * dl
            g_mu -= dt2 * dm
            lp2x, lp1x = lp1x, lnx
            lp2z, lp1z = lp1z, lnz
    gvp = g_lam * (2 * vp.astype(np.float64))
    gvs = g_lam * (-4 * vs.astype(np.float64)) + g_mu * (2 * vs.astype(np.float64))
    return misfit, gvp, gvs


def postprocess(g):
    return smooth2d(np.asarray(g, np.float32), 1.5).astype(np.float64)


# ---------------- finite-difference gradient check ----------------
def verify_gradient():
    global nt, nshots, sx_list, ng, rxstep, wlt
    saved = (nt, nshots, sx_list, ng, rxstep, wlt)
    try:
        nt, nshots, sx_list, ng, rxstep = 240, 1, [40], 32, 2
        wlt = make_wavelet(nt)
        obs_small = forward(vp_true, vs_true)
        _, gvp, gvs = compute_gradient(vp_init, vs_init, obs_small)
        pts = [(22, 40), (38, 25), (52, 55), (45, 68)]
        evp, evs = 25.0, 25.0
        fdv, av = [], []
        fds, as_ = [], []
        for (i, j) in pts:
            vpp = vp_init.copy(); vpp[i, j] += evp
            vpm = vp_init.copy(); vpm[i, j] -= evp
            fdv.append((misfit_only(vpp, vs_init, obs_small)
                        - misfit_only(vpm, vs_init, obs_small)) / (2 * evp))
            av.append(gvp[i, j])
            vsp = vs_init.copy(); vsp[i, j] += evs
            vsm = vs_init.copy(); vsm[i, j] -= evs
            fds.append((misfit_only(vp_init, vsp, obs_small)
                        - misfit_only(vp_init, vsm, obs_small)) / (2 * evs))
            as_.append(gvs[i, j])
        def cos(a, b):
            a = np.asarray(a, np.float64); b = np.asarray(b, np.float64)
            return float(np.dot(a, b) / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-30))
        cv, cs = cos(fdv, av), cos(fds, as_)
        print('[grad-check] cosine(Vp) = %.4f' % cv, flush=True)
        print('[grad-check] cosine(Vs) = %.4f' % cs, flush=True)
        return cv, cs
    finally:
        nt, nshots, sx_list, ng, rxstep, wlt = saved


# ---------------- inversion ----------------
def main(argv=None):
    global OUT, NITER, vp_true, vs_true, vp_init, vs_init, wlt
    import argparse
    ap = argparse.ArgumentParser(
        description='2D elastic (Vp/Vs) full waveform inversion (GeoDevKit backend)')
    ap.add_argument('--outdir', default=str(OUT))
    ap.add_argument('--niter', type=int, default=NITER)
    ap.add_argument('--no-gradcheck', action='store_true')
    ap.add_argument('--model-npz', default='')
    args = ap.parse_args(argv)
    OUT = Path(args.outdir)
    OUT.mkdir(parents=True, exist_ok=True)
    NITER = max(1, args.niter)
    data_source = 'synthetic (2-layer + anomaly, Vp/Vs elastic)'
    if args.model_npz:
        try:
            d = np.load(args.model_npz)
            need = (nz, nx)
            shape_ok = all(np.asarray(d[k]).shape == need
                           for k in ('v_true', 'v_init'))
            if not shape_ok:
                print('  WARNING: %s grid %s != elastic grid %s; '
                      'falling back to synthetic model.'
                      % (args.model_npz,
                         np.asarray(d['v_true']).shape, need), flush=True)
            else:
                vp_true = np.asarray(d['v_true'], np.float32)
                vp_init = np.asarray(d['v_init'], np.float32)
                ratio = float(d['vs_ratio']) if 'vs_ratio' in d else 1.75
                vs_true = (vp_true / ratio).astype(np.float32)
                vs_init = (vp_init / ratio).astype(np.float32)
                if 'wlt' in d and np.asarray(d['wlt']).size == nt:
                    wlt = np.asarray(d['wlt'], np.float32).ravel()
                data_source = 'real velocity: %s' % args.model_npz
        except Exception as exc:
            print('  WARNING: could not load %s (%s); using synthetic model.'
                  % (args.model_npz, exc), flush=True)

    print('== 2D ELASTIC FWI demo (Vp/Vs) ==', flush=True)
    print('  outdir = %s' % OUT, flush=True)
    print('  niter  = %d' % NITER, flush=True)
    print('  data   = %s' % data_source, flush=True)
    print('Generating observed multi-component data from TRUE model ...', flush=True)
    obs = forward(vp_true, vs_true)
    amax = float(np.max(np.abs(obs)))
    print('  observed maxabs = %.4f' % amax, flush=True)

    m0, _, _ = compute_gradient(vp_init, vs_init, obs)
    m0c = misfit_only(vp_init, vs_init, obs)
    print('  initial misfit = %.6e (check=%.6e)' % (m0, m0c), flush=True)
    rmse0_vp = float(np.sqrt(np.mean((vp_init.astype(np.float64) - vp_true) ** 2)))
    rmse0_vs = float(np.sqrt(np.mean((vs_init.astype(np.float64) - vs_true) ** 2)))
    print('  Vp RMSE initial = %.2f m/s; Vs RMSE initial = %.2f m/s'
          % (rmse0_vp, rmse0_vs), flush=True)
    cv = cs = 0.0
    if not args.no_gradcheck:
        cv, cs = verify_gradient()

    vp = vp_init.copy()
    vs = vs_init.copy()
    misfit, gvp, gvs = compute_gradient(vp, vs, obs)
    mvals = [misfit]
    snaps_vp = [vp.copy()]
    snaps_vs = [vs.copy()]
    step_vp = step_vs = None

    for it in range(NITER):
        gpv, gsv = postprocess(gvp), postprocess(gvs)
        nvp = np.sqrt(np.sum(gpv * gpv)) + 1e-30
        nvs = np.sqrt(np.sum(gsv * gsv)) + 1e-30
        dpv, dsv = gpv / nvp, gsv / nvs
        if step_vp is None:
            step_vp = 35.0
            step_vs = 20.0
        accepted = False
        for sgn in (-1.0, +1.0):
            tvp, tvs = step_vp, step_vs
            for _ in range(9):
                vpt = np.clip(vp + sgn * tvp * dpv, VMIN_VP, VMAX_VP).astype(np.float32)
                vst = np.clip(vs + sgn * tvs * dsv, VMIN_VS, VMAX_VS).astype(np.float32)
                ft = misfit_only(vpt, vst, obs)
                if ft < misfit * (1 - 1e-7):
                    accepted = True
                    break
                tvp *= 0.5
                tvs *= 0.5
            if accepted:
                break
        if not accepted:
            print('  iter %2d: line search failed, stop.' % (it + 1), flush=True)
            break
        vp, vs = vpt, vst
        step_vp, step_vs = tvp * 1.3, tvs * 1.3
        misfit, gvp, gvs = compute_gradient(vp, vs, obs)
        mvals.append(misfit)
        snaps_vp.append(vp.copy())
        snaps_vs.append(vs.copy())
        print('  iter %2d/%d: misfit=%.6e (drop=%.1f%%, sgn=%+.0f)'
              % (it + 1, NITER, misfit, 100 * (1 - misfit / m0), sgn), flush=True)

    rmsef_vp = float(np.sqrt(np.mean((vp.astype(np.float64) - vp_true) ** 2)))
    rmsef_vs = float(np.sqrt(np.mean((vs.astype(np.float64) - vs_true) ** 2)))

    # ---------------- figures (same names as acoustic backend) ----------------
    extent = [0, nx * dx, nz * dz, 0]
    i_a = min(8, len(snaps_vp) - 1)
    i_b = min(16, len(snaps_vp) - 1)
    models = [vp_true, vp_init, snaps_vp[i_a], snaps_vp[i_b], snaps_vp[-1]]
    titles = ['True Vp', 'Initial Vp', 'Vp iter %d' % i_a,
              'Vp iter %d' % i_b, 'Vp final']
    fig, axes = plt.subplots(2, 3, figsize=(15, 8))
    for ax, mdl, ttl in zip(axes.flat[:5], models, titles):
        im = ax.imshow(mdl, extent=extent, vmin=1400, vmax=3000,
                       cmap='jet', aspect='auto')
        ax.set_title(ttl, fontsize=11); ax.set_xlabel('x (m)'); ax.set_ylabel('z (m)')
    axes.flat[5].axis('off')
    fig.subplots_adjust(left=0.07, right=0.88, bottom=0.08, top=0.92,
                        wspace=0.30, hspace=0.32)
    cax = fig.add_axes([0.90, 0.12, 0.018, 0.76])
    fig.colorbar(im, cax=cax).set_label('Vp (m/s)')
    fig.suptitle('2D Elastic FWI - Vp Inversion', fontsize=14)
    fig.savefig(OUT / 'fwi_velocity_comparison.png', dpi=120)
    plt.close(fig)

    # Vp/Vs dual-parameter panel
    fig, axes = plt.subplots(2, 3, figsize=(15, 8))
    for row, (true_m, init_m, fin_m, label, vmin, vmax) in enumerate([
            (vp_true, vp_init, vp, 'Vp', 1400, 3000),
            (vs_true, vs_init, vs, 'Vs', 700, 1800)]):
        for col, (mdl, ttl) in enumerate([(true_m, 'True ' + label),
                                          (init_m, 'Initial ' + label),
                                          (fin_m, 'Final ' + label)]):
            im = axes[row, col].imshow(mdl, extent=extent, vmin=vmin, vmax=vmax,
                                       cmap='jet', aspect='auto')
            axes[row, col].set_title(ttl, fontsize=11)
    fig.subplots_adjust(left=0.07, right=0.88, bottom=0.08, top=0.93,
                        wspace=0.25, hspace=0.30)
    cax = fig.add_axes([0.90, 0.12, 0.018, 0.76])
    fig.colorbar(im, cax=cax)
    fig.suptitle('2D Elastic FWI - Vp & Vs', fontsize=14)
    fig.savefig(OUT / 'fwi_vp_vs_comparison.png', dpi=120)
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(8, 5))
    ax.semilogy(range(len(mvals)), mvals, 'o-', color='#b23a2b', lw=2)
    ax.set_xlabel('Iteration'); ax.set_ylabel('Misfit (energy, log scale)')
    ax.set_title('2D Elastic FWI Misfit Convergence'); ax.grid(True, alpha=0.3, which='both')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_misfit.png', dpi=120); plt.close(fig)

    fig, axes = plt.subplots(1, 3, figsize=(16, 4))
    axes[0].imshow(obs[1][:, :, 1], extent=[0, ng * dx, nt * dt, 0], cmap='gray',
                   aspect='auto', vmin=-amax * 0.35, vmax=amax * 0.35)
    axes[0].set_title('Observed Vz (true model)')
    syn0 = forward(snaps_vp[0], snaps_vs[0])
    synf = forward(vp, vs)
    axes[1].imshow(syn0[1][:, :, 1] - obs[1][:, :, 1],
                   extent=[0, ng * dx, nt * dt, 0], cmap='gray', aspect='auto',
                   vmin=-amax * 0.35, vmax=amax * 0.35)
    axes[1].set_title('Residual: initial')
    axes[2].imshow(synf[1][:, :, 1] - obs[1][:, :, 1],
                   extent=[0, ng * dx, nt * dt, 0], cmap='gray', aspect='auto',
                   vmin=-amax * 0.35, vmax=amax * 0.35)
    axes[2].set_title('Residual: final')
    for ax in axes:
        ax.set_xlabel('Offset (m)'); ax.set_ylabel('Time (s)')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_shot_residual.png', dpi=120); plt.close(fig)

    fig, ax = plt.subplots(figsize=(9, 4))
    ax.imshow(obs[1][:, :, 1], extent=[0, ng * dx, nt * dt, 0], cmap='gray',
              aspect='auto', vmin=-amax * 0.3, vmax=amax * 0.3)
    ax.set_title('Observed Multi-component Vz Shot'); ax.set_xlabel('Offset (m)')
    ax.set_ylabel('Time (s)')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_shot_gather.png', dpi=120); plt.close(fig)

    np.savetxt(OUT / 'fwi_misfit.txt', mvals, fmt='%.6e')
    np.ascontiguousarray(vp.T.astype(np.float32)).tofile(OUT / 'fwi_final_vp.f32')
    np.ascontiguousarray(vs.T.astype(np.float32)).tofile(OUT / 'fwi_final_vs.f32')
    np.ascontiguousarray(vp.T.astype(np.float32)).tofile(OUT / 'fwi_final_vp_elastic.f32')
    np.ascontiguousarray(vs.T.astype(np.float32)).tofile(OUT / 'fwi_final_vs_elastic.f32')
    with open(OUT / 'fwi_summary.txt', 'w', encoding='utf-8') as fh:
        fh.write('backend = Python / numpy adjoint-state (2D ELASTIC Vp/Vs)\n')
        fh.write('data source = %s\n' % data_source)
        fh.write('wave type = elastic P-SV, two-parameter (Vp, Vs)\n')
        fh.write('iterations accepted = %d\n' % (len(mvals) - 1))
        fh.write('initial misfit = %.6e\n' % m0)
        fh.write('final misfit   = %.6e\n' % mvals[-1])
        fh.write('misfit reduction = %.2f%%\n' % (100 * (1 - mvals[-1] / m0)))
        fh.write('Vp RMSE = %.3f -> %.3f m/s\n' % (rmse0_vp, rmsef_vp))
        fh.write('Vs RMSE = %.3f -> %.3f m/s\n' % (rmse0_vs, rmsef_vs))
        fh.write('gradcheck cosine Vp = %.4f, Vs = %.4f\n' % (cv, cs))
        fh.write('grid = %d x %d, dx = %.1f m, nt = %d, dt = %.4f s, shots = %d\n'
                 % (nz, nx, dx, nt, dt, nshots))
    with open(OUT / 'fwi_meta.txt', 'w', encoding='utf-8') as fh:
        fh.write('nx=%d\nnz=%d\ndx=%.6f\ndz=%.6f\n' % (nx, nz, dx, dz))
        fh.write('vmin=%.1f\nvmax=%.1f\n' % (float(np.min(vp)), float(np.max(vp))))
        fh.write('layout=trace_major_z_fastest\n')
        fh.write('wave=elastic\n')
    with open(OUT / 'fwi_elastic_result.txt', 'w', encoding='utf-8') as fh:
        fh.write('mode=elastic2d\n')
        fh.write('misfit_reduction_pct=%.4f\n' % (100 * (1 - mvals[-1] / m0)))
        fh.write('vp_rmse_initial=%.3f\nvp_rmse_final=%.3f\n' % (rmse0_vp, rmsef_vp))
        fh.write('vs_rmse_initial=%.3f\nvs_rmse_final=%.3f\n' % (rmse0_vs, rmsef_vs))
        fh.write('gradcheck_vp=%.4f\ngradcheck_vs=%.4f\n' % (cv, cs))
    print('DONE (elastic). Figures saved to', OUT, flush=True)


if __name__ == '__main__':
    main()
