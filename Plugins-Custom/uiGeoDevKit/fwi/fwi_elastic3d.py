# -*- coding: utf-8 -*-
"""
3D ELASTIC full waveform inversion (P-SV-SH, Vp/Vs two-parameter) --
time-domain adjoint-state method, GeoDevKit backend.

  - Forward : 2nd-order displacement elastic equation on a 3D collocated grid,
              Lamé parameters lambda = Vp^2 - 2*Vs^2, mu = Vs^2 (rho=1),
              Cerjan sponge absorbing boundaries on all six faces.
              Three-component (ux,uy,uz) records at surface receivers.
  - Inverse : adjoint-state gradient w.r.t. lambda & mu, chain rule to Vp/Vs,
              steepest descent + backtracking line search with Vp/Vs step
              decoupling (same proven scheme as fwi_elastic2d.py).
  - Check   : finite-difference gradient verification (cosine similarity)
              for both Vp and Vs.
  - Outputs : Vp/Vs comparison panels on an inline depth slice, misfit curve,
              x-component shot gather/residual, 3D orthogonal slices, and the
              same fwi_summary.txt / fwi_meta.txt / fwi_final_vp.f32 contract
              used by the FWI wizard.

The grid is deliberately modest (26x26x32) so a 20-iteration run completes in
a few minutes on a laptop CPU while still showing the Vp/Vs crosstalk that is
characteristic of 3D elastic FWI.
"""
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from pathlib import Path

OUT = Path(r'E:\fwi_demo\figures_elastic3d')
NITER = 20

# ---------------- grid & acquisition ----------------
nz, ny, nx = 26, 26, 32          # depth, in-line(y), cross-line(x)
dz = dy = dx = 20.0              # m
nt = 260                         # time steps -> 0.364 s record (must exceed t0)
dt = 0.0014                      # s (Vp<=3400, h=20: dt < h/(Vp*sqrt3) ~ 3.4ms)
fm = 3.5                         # Ricker peak frequency (Hz)
nshots = 2
shot_xy = [(7, 9), (7, 23)]      # (iy, ix) surface sources
nbc = 4                          # sponge layers
sz = nbc + 2                     # source / receiver depth row
rec_iy = nbc + 5                 # receiver in-line
rec_ix = np.arange(2, nx - 2, 2) # receiver cross-line positions
ng = len(rec_ix)
VMIN_VP, VMAX_VP = 1200.0, 3600.0
VMIN_VS, VMAX_VS = 500.0, 2100.0
RHO = 1.0
SRC_AMP = 2.0e4                  # displacement source scaling (healthy amplitude)
t0 = 0.6 / fm                    # 0.171 s: wavelet peak inside the 0.364 s record


def make_wavelet(n):
    t = np.arange(n) * dt
    a = np.pi * fm * (t - t0)
    return ((1 - 2 * a * a) * np.exp(-a * a)).astype(np.float32)


wlt = make_wavelet(nt)

# Cerjan sponge on six faces
damp = np.ones((nz, ny, nx), np.float32)
edge = np.exp(-(0.15 * np.arange(nbc, 0, -1)) ** 2).astype(np.float32)
for d in range(nbc):
    damp[d, :, :] *= edge[d]; damp[-1 - d, :, :] *= edge[d]
    damp[:, d, :] *= edge[d]; damp[:, -1 - d, :] *= edge[d]
    damp[:, :, d] *= edge[d]; damp[:, :, -1 - d] *= edge[d]

zz = np.arange(nz)[:, None, None] * dz
xx = np.arange(nx)[None, None, :] * dx
yy = np.arange(ny)[None, :, None] * dy
depth_rows = np.arange(nz) * dz


def smooth3d_light(a, sigma_z=2.0, sigma_y=1.5, sigma_x=1.5):
    """Cheap separable smoothing for the initial model (no 3D convolution)."""
    def conv1(c, s):
        r = max(1, int(3 * s))
        k = np.exp(-0.5 * (np.arange(-r, r + 1) / s) ** 2)
        k = (k / k.sum()).astype(np.float32)
        return np.convolve(c, k, 'same')
    b = np.stack([np.apply_along_axis(conv1, 0, a[:, iy, :], sigma_z)
                  for iy in range(ny)], axis=1)
    b = np.stack([np.apply_along_axis(conv1, 1, b[:, :, ix], sigma_y)
                  for ix in range(nx)], axis=2)
    b = np.stack([np.apply_along_axis(conv1, 1, b[:, iy, :], sigma_x)
                  for iy in range(ny)], axis=1)
    return b.astype(np.float32)


# ---------------- true / initial elastic models ----------------
vp_true = 1900.0 * np.ones((nz, ny, nx), np.float32)
vp_true[np.broadcast_to(depth_rows[:, None, None] >= 300, vp_true.shape)] = 2750.0
anom = np.exp(-(((xx - 460) / 170) ** 2 + ((zz - 480) / 130) ** 2
                + ((yy - 260) / 220) ** 2))
vp_true -= (620 * anom).astype(np.float32)
vs_true = (vp_true / 1.75).astype(np.float32)
vs_true[np.broadcast_to(depth_rows[:, None, None] >= 300, vs_true.shape)] *= 1.02

vp_init = smooth3d_light(vp_true) + 80.0
vs_init = smooth3d_light(vs_true) + 45.0
vp_init = np.clip(vp_init, VMIN_VP, VMAX_VP).astype(np.float32)
vs_init = np.clip(vs_init, VMIN_VS, VMAX_VS).astype(np.float32)


def lame(vp, vs):
    vp64 = vp.astype(np.float64)
    vs64 = vs.astype(np.float64)
    lam = (RHO * (vp64 ** 2 - 2 * vs64 ** 2)).astype(np.float64)
    mu = (RHO * vs64 ** 2).astype(np.float64)
    return lam, mu


# ---------------- spatial derivative operators ----------------
def Dx(a):  return (np.roll(a, -1, 2) - np.roll(a, 1, 2)) / (2 * dx)
def Dy(a):  return (np.roll(a, -1, 1) - np.roll(a, 1, 1)) / (2 * dy)
def Dz(a):  return (np.roll(a, -1, 0) - np.roll(a, 1, 0)) / (2 * dz)

def Dxx(a): return (np.roll(a, -1, 2) + np.roll(a, 1, 2) - 2 * a) / (dx * dx)
def Dyy(a): return (np.roll(a, -1, 1) + np.roll(a, 1, 1) - 2 * a) / (dy * dy)
def Dzz(a): return (np.roll(a, -1, 0) + np.roll(a, 1, 0) - 2 * a) / (dz * dz)

def Dxy(a): return Dx(Dy(a))
def Dxz(a): return Dx(Dz(a))
def Dyz(a): return Dy(Dz(a))


def elastodynamic_op(ux, uy, uz, lam, mu):
    """3D displacement elastic operator (frozen-coefficient form)."""
    dxx_u, dyy_u, dzz_u = Dxx(ux), Dyy(ux), Dzz(ux)
    dxx_v, dyy_v, dzz_v = Dxx(uy), Dyy(uy), Dzz(uy)
    dxx_w, dyy_w, dzz_w = Dxx(uz), Dyy(uz), Dzz(uz)
    dxy_u, dxz_u, dyz_u = Dxy(ux), Dxz(ux), Dyz(ux)
    dxy_v, dxz_v, dyz_v = Dxy(uy), Dxz(uy), Dyz(uy)
    dxy_w, dxz_w, dyz_w = Dxy(uz), Dxz(uz), Dyz(uz)
    lux = ((lam + 2 * mu) * dxx_u + mu * (dyy_u + dzz_u)
           + (lam + mu) * (dxy_v + dxz_w))
    luy = ((lam + 2 * mu) * dyy_v + mu * (dxx_v + dzz_v)
           + (lam + mu) * (dxy_u + dyz_w))
    luz = ((lam + 2 * mu) * dzz_w + mu * (dxx_w + dyy_w)
           + (lam + mu) * (dxz_u + dyz_v))
    return lux, luy, luz


def elastodynamic_op_adjoint(lx, ly, lz, lam, mu):
    """Transpose of the frozen-coefficient operator above.

    A(u) = diag(a)*Dxx(u) + diag(b)*Dyy(u) + ... has A^T = Dxx(a*.) + ...
    because Dxx/Dxy are symmetric for centered differences.  Using A itself
    in the adjoint step (as a naive 3D port would) is wrong once lam/mu vary
    in space -- that was the source of a near-zero Vs gradient cosine.
    """
    a, b, c = lam + 2 * mu, mu, lam + mu
    gx = (Dxx(a * lx) + Dyy(b * lx) + Dzz(b * lx)
          + Dxy(c * ly) + Dxz(c * lz))
    gy = (Dxy(c * lx) + Dxx(b * ly) + Dyy(a * ly) + Dzz(b * ly)
          + Dyz(c * lz))
    gz = (Dxz(c * lx) + Dyz(c * ly) + Dxx(b * lz) + Dyy(b * lz)
          + Dzz(a * lz))
    return gx, gy, gz


# ---------------- forward ----------------
def shot_forward(vp, vs, sy, sx, store=False):
    """One shot. Returns (rec [ng,nt,3], field [nt,3,nz,ny,nx])."""
    lam, mu = lame(vp, vs)
    uxp = np.zeros((nz, ny, nx), np.float32)
    uyp = np.zeros((nz, ny, nx), np.float32)
    uzp = np.zeros((nz, ny, nx), np.float32)
    ux = np.zeros((nz, ny, nx), np.float32)
    uy = np.zeros((nz, ny, nx), np.float32)
    uz = np.zeros((nz, ny, nx), np.float32)
    rec = np.zeros((ng, nt, 3), np.float32)
    fld = np.empty((nt, 3, nz, ny, nx), np.float32) if store else None
    dt2 = dt * dt / RHO
    for it in range(nt):
        lux, luy, luz = elastodynamic_op(ux, uy, uz, lam, mu)
        nux = 2 * ux - uxp + dt2 * lux
        nuy = 2 * uy - uyp + dt2 * luy
        nuz = 2 * uz - uzp + dt2 * luz
        nuz[sz, sy, sx] += SRC_AMP * dt2 * wlt[it] / RHO   # vertical point force
        nux *= damp; nuy *= damp; nuz *= damp
        rec[:, it, 0] = nux[sz, rec_iy, rec_ix]
        rec[:, it, 1] = nuy[sz, rec_iy, rec_ix]
        rec[:, it, 2] = nuz[sz, rec_iy, rec_ix]
        if store:
            fld[it, 0] = nux; fld[it, 1] = nuy; fld[it, 2] = nuz
        uxp, ux = ux, nux
        uyp, uy = uy, nuy
        uzp, uz = uz, nuz
    return rec, fld


def forward(vp, vs):
    return np.stack([shot_forward(vp, vs, sy, sx)[0] for (sy, sx) in shot_xy])


def misfit_only(vp, vs, obs):
    syn = forward(vp, vs).astype(np.float64)
    d = syn - obs.astype(np.float64)
    return 0.5 * np.sum(d * d)


# ---------------- adjoint-state gradient ----------------
def compute_gradient(vp, vs, obs):
    lam, mu = lame(vp, vs)
    dt2 = dt * dt / RHO
    g_lam = np.zeros((nz, ny, nx), np.float64)
    g_mu = np.zeros((nz, ny, nx), np.float64)
    misfit = 0.0
    for ish, (sy, sx) in enumerate(shot_xy):
        rec, fld = shot_forward(vp, vs, sy, sx, True)
        resid = obs[ish].astype(np.float64) - rec.astype(np.float64)
        misfit += 0.5 * np.sum(resid * resid)
        lp1x = np.zeros((nz, ny, nx), np.float64)
        lp1y = np.zeros((nz, ny, nx), np.float64)
        lp1z = np.zeros((nz, ny, nx), np.float64)
        lp2x = np.zeros((nz, ny, nx), np.float64)
        lp2y = np.zeros((nz, ny, nx), np.float64)
        lp2z = np.zeros((nz, ny, nx), np.float64)
        for it in range(nt - 1, -1, -1):
            sxr = np.zeros((nz, ny, nx), np.float64)
            syr = np.zeros((nz, ny, nx), np.float64)
            szr = np.zeros((nz, ny, nx), np.float64)
            sxr[sz, rec_iy, rec_ix] = resid[:, it, 0]
            syr[sz, rec_iy, rec_ix] = resid[:, it, 1]
            szr[sz, rec_iy, rec_ix] = resid[:, it, 2]
            ax, ay, az = elastodynamic_op_adjoint(lp1x, lp1y, lp1z, lam, mu)
            lnx = 2 * lp1x - lp2x + dt2 * ax + sxr
            lny = 2 * lp1y - lp2y + dt2 * ay + syr
            lnz = 2 * lp1z - lp2z + dt2 * az + szr
            lnx *= damp; lny *= damp; lnz *= damp
            if it > 0:
                fux, fuy, fuz = (fld[it - 1, 0].astype(np.float64),
                                 fld[it - 1, 1].astype(np.float64),
                                 fld[it - 1, 2].astype(np.float64))
            else:
                fux = np.zeros((nz, ny, nx), np.float64)
                fuy = np.zeros((nz, ny, nx), np.float64)
                fuz = np.zeros((nz, ny, nx), np.float64)
            # Frozen-coefficient adjoint: gradient is the adjoint field times
            # the second-derivative operator that multiplies lambda / mu in
            # elastodynamic_op (same structure as the verified 2D backend).
            dxx_ux, dyy_ux, dzz_ux = Dxx(fux), Dyy(fux), Dzz(fux)
            dxx_uy, dyy_uy, dzz_uy = Dxx(fuy), Dyy(fuy), Dzz(fuy)
            dxx_uz, dyy_uz, dzz_uz = Dxx(fuz), Dyy(fuz), Dzz(fuz)
            dxy_ux, dxz_ux, dyz_ux = Dxy(fux), Dxz(fux), Dyz(fux)
            dxy_uy, dxz_uy, dyz_uy = Dxy(fuy), Dxz(fuy), Dyz(fuy)
            dxy_uz, dxz_uz, dyz_uz = Dxy(fuz), Dxz(fuz), Dyz(fuz)
            # ∂lambda: Dxx(ux)+Dxy(uy)+Dxz(uz), etc.
            dl = (lp1x * (dxx_ux + dxy_uy + dxz_uz)
                  + lp1y * (dxy_ux + dyy_uy + dyz_uz)
                  + lp1z * (dxz_ux + dyz_uy + dzz_uz))
            # ∂mu: 2*normal + shear + mixed terms
            dm = (lp1x * (2 * dxx_ux + dyy_ux + dzz_ux + dxy_uy + dxz_uz)
                  + lp1y * (dxy_ux + dxx_uy + 2 * dyy_uy + dzz_uy + dyz_uz)
                  + lp1z * (dxz_ux + dyz_uy + dxx_uz + dyy_uz + 2 * dzz_uz))
            g_lam -= dt2 * dl
            g_mu -= dt2 * dm
            lp2x, lp1x = lp1x, lnx
            lp2y, lp1y = lp1y, lny
            lp2z, lp1z = lp1z, lnz
    gvp = g_lam * (2 * vp.astype(np.float64))
    gvs = g_lam * (-4 * vs.astype(np.float64)) + g_mu * (2 * vs.astype(np.float64))
    return misfit, gvp, gvs


def postprocess(g):
    return smooth3d_light(np.asarray(g, np.float32), 2.0, 2.0, 2.0).astype(np.float64)


# ---------------- finite-difference gradient check ----------------
def verify_gradient():
    global nt, shot_xy, wlt
    saved = (nt, shot_xy, wlt)
    try:
        nt, shot_xy = 220, [(sz + 1, nx // 2)]
        wlt = make_wavelet(nt)
        obs_small = forward(vp_true, vs_true)
        _, gvp, gvs = compute_gradient(vp_init, vs_init, obs_small)
        pts = [(14, 12, 18), (20, 16, 24), (24, 20, 27)]
        evp, evs = 25.0, 25.0
        fdv, av, fds, as_ = [], [], [], []
        for (i, j, k) in pts:
            vpp = vp_init.copy(); vpp[i, j, k] += evp
            vpm = vp_init.copy(); vpm[i, j, k] -= evp
            fdv.append((misfit_only(vpp, vs_init, obs_small)
                        - misfit_only(vpm, vs_init, obs_small)) / (2 * evp))
            av.append(gvp[i, j, k])
            vsp = vs_init.copy(); vsp[i, j, k] += evs
            vsm = vs_init.copy(); vsm[i, j, k] -= evs
            fds.append((misfit_only(vp_init, vsp, obs_small)
                        - misfit_only(vp_init, vsm, obs_small)) / (2 * evs))
            as_.append(gvs[i, j, k])
        def cos(a, b):
            a = np.asarray(a, np.float64); b = np.asarray(b, np.float64)
            return float(np.dot(a, b) / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-30))
        cv, cs = cos(fdv, av), cos(fds, as_)
        print('[grad-check] cosine(Vp) = %.4f' % cv, flush=True)
        print('[grad-check] cosine(Vs) = %.4f' % cs, flush=True)
        return cv, cs
    finally:
        nt, shot_xy, wlt = saved


# ---------------- inversion ----------------
def main(argv=None):
    global OUT, NITER, vp_true, vs_true, vp_init, vs_init, wlt
    import argparse
    ap = argparse.ArgumentParser(
        description='3D elastic (Vp/Vs) full waveform inversion (GeoDevKit backend)')
    ap.add_argument('--outdir', default=str(OUT))
    ap.add_argument('--niter', type=int, default=NITER)
    ap.add_argument('--no-gradcheck', action='store_true')
    args = ap.parse_args(argv)
    OUT = Path(args.outdir)
    OUT.mkdir(parents=True, exist_ok=True)
    NITER = max(1, args.niter)
    print('== 3D ELASTIC FWI demo (Vp/Vs, 3-component) ==', flush=True)
    print('  outdir = %s' % OUT, flush=True)
    print('  niter  = %d' % NITER, flush=True)
    print('  grid   = %d x %d x %d, shots = %d'
          % (nz, ny, nx, len(shot_xy)), flush=True)
    print('Generating observed 3-component data from TRUE model ...', flush=True)
    obs = forward(vp_true, vs_true)
    amax = float(np.max(np.abs(obs)))
    print('  observed maxabs = %.4f' % amax, flush=True)

    m0 = misfit_only(vp_init, vs_init, obs)
    print('  initial misfit = %.6e' % m0, flush=True)
    rmse0_vp = float(np.sqrt(np.mean((vp_init.astype(np.float64) - vp_true) ** 2)))
    rmse0_vs = float(np.sqrt(np.mean((vs_init.astype(np.float64) - vs_true) ** 2)))
    print('  Vp RMSE initial = %.2f; Vs RMSE initial = %.2f m/s'
          % (rmse0_vp, rmse0_vs), flush=True)
    cv = cs = 0.0
    if not args.no_gradcheck:
        cv, cs = verify_gradient()

    vp, vs = vp_init.copy(), vs_init.copy()
    misfit, gvp, gvs = compute_gradient(vp, vs, obs)
    mvals = [misfit]
    snaps_vp, snaps_vs = [vp.copy()], [vs.copy()]
    step_vp = step_vs = None
    for it in range(NITER):
        gpv, gsv = postprocess(gvp), postprocess(gvs)
        nvp = np.sqrt(np.sum(gpv * gpv)) + 1e-30
        nvs = np.sqrt(np.sum(gsv * gsv)) + 1e-30
        dpv, dsv = gpv / nvp, gsv / nvs
        if step_vp is None:
            step_vp, step_vs = 35.0, 20.0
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
                tvp *= 0.5; tvs *= 0.5
            if accepted:
                break
        if not accepted:
            print('  iter %2d: line search failed, stop.' % (it + 1), flush=True)
            break
        vp, vs = vpt, vst
        step_vp, step_vs = tvp * 1.3, tvs * 1.3
        misfit, gvp, gvs = compute_gradient(vp, vs, obs)
        mvals.append(misfit)
        snaps_vp.append(vp.copy()); snaps_vs.append(vs.copy())
        print('  iter %2d/%d: misfit=%.6e (drop=%.1f%%, sgn=%+.0f)'
              % (it + 1, NITER, misfit, 100 * (1 - misfit / m0), sgn), flush=True)

    rmsef_vp = float(np.sqrt(np.mean((vp.astype(np.float64) - vp_true) ** 2)))
    rmsef_vs = float(np.sqrt(np.mean((vs.astype(np.float64) - vs_true) ** 2)))
    iy = ny // 2
    extent = [0, nx * dx, nz * dz, 0]

    # --- Vp comparison (inline depth slice) ---
    fig, axes = plt.subplots(1, 3, figsize=(15, 4.5))
    for ax, mdl, ttl in zip(axes, [vp_true[:, iy, :], vp_init[:, iy, :], vp[:, iy, :]],
                            ['True Vp', 'Initial Vp', 'FWI final Vp']):
        im = ax.imshow(mdl, extent=extent, vmin=1500, vmax=3000, cmap='jet', aspect='auto')
        ax.set_title(ttl); ax.set_xlabel('x (m)'); ax.set_ylabel('z (m)')
    fig.subplots_adjust(right=0.88, wspace=0.25)
    fig.colorbar(im, cax=fig.add_axes([0.90, 0.12, 0.018, 0.76])).set_label('Vp (m/s)')
    fig.suptitle('3D Elastic FWI - Vp inline depth slice', fontsize=13)
    fig.savefig(OUT / 'fwi_velocity_comparison.png', dpi=120); plt.close(fig)

    # --- Vp/Vs dual-parameter panel ---
    fig, axes = plt.subplots(2, 3, figsize=(15, 8))
    for ax, mdl, ttl, vm in zip(
            axes.flat,
            [vp_true[:, iy, :], vp_init[:, iy, :], vp[:, iy, :],
             vs_true[:, iy, :], vs_init[:, iy, :], vs[:, iy, :]],
            ['True Vp', 'Initial Vp', 'Final Vp',
             'True Vs', 'Initial Vs', 'Final Vs'],
            [1500, 1500, 1500, 700, 700, 700]):
        im = ax.imshow(mdl, extent=extent, vmin=vm, vmax=vm + 1500, cmap='jet', aspect='auto')
        ax.set_title(ttl, fontsize=11); ax.set_xlabel('x (m)'); ax.set_ylabel('z (m)')
    fig.subplots_adjust(right=0.88, wspace=0.28, hspace=0.32)
    fig.colorbar(im, cax=fig.add_axes([0.90, 0.12, 0.018, 0.76])).set_label('Velocity (m/s)')
    fig.suptitle('3D Elastic FWI - Vp / Vs inversion', fontsize=14)
    fig.savefig(OUT / 'fwi_vp_vs_comparison.png', dpi=120); plt.close(fig)

    # --- orthogonal slices of final Vp ---
    fig, axes = plt.subplots(1, 3, figsize=(15, 4.5))
    ix = nx // 2
    im = axes[0].imshow(vp[:, iy, :], extent=extent, vmin=1500, vmax=3000, cmap='jet', aspect='auto')
    axes[0].set_title('inline y=%d' % iy); axes[0].set_xlabel('x (m)'); axes[0].set_ylabel('z (m)')
    ex2 = [0, ny * dy, nz * dz, 0]
    axes[1].imshow(vp[:, :, ix], extent=ex2, vmin=1500, vmax=3000, cmap='jet', aspect='auto')
    axes[1].set_title('xline x=%d' % ix); axes[1].set_xlabel('y (m)'); axes[1].set_ylabel('z (m)')
    ex3 = [0, nx * dx, ny * dy, 0]
    axes[2].imshow(vp[sz, :, :].T, extent=ex3, vmin=1500, vmax=3000, cmap='jet', aspect='auto')
    axes[2].set_title('depth z=%d' % sz); axes[2].set_xlabel('x (m)'); axes[2].set_ylabel('y (m)')
    fig.subplots_adjust(right=0.88, wspace=0.25)
    fig.colorbar(im, cax=fig.add_axes([0.90, 0.12, 0.018, 0.76])).set_label('Vp (m/s)')
    fig.suptitle('3D Elastic FWI - orthogonal slices of final Vp', fontsize=13)
    fig.savefig(OUT / 'fwi_3d_slices.png', dpi=120); plt.close(fig)

    # --- misfit curve ---
    fig, ax = plt.subplots(figsize=(8, 5))
    ax.semilogy(range(len(mvals)), mvals, 'o-', color='#2f62bb', lw=2)
    ax.set_xlabel('Iteration'); ax.set_ylabel('Misfit (log)')
    ax.set_title('3D Elastic FWI Misfit Convergence'); ax.grid(True, alpha=0.3, which='both')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_misfit.png', dpi=120); plt.close(fig)

    # --- shot gather / residual (vertical component) ---
    syn0 = forward(vp_init, vs_init)
    fig, ax = plt.subplots(figsize=(9, 4))
    ax.imshow(obs[0][:, :, 2].T, extent=[0, ng * dx, nt * dt, 0], cmap='gray', aspect='auto',
              vmin=-amax * 0.3, vmax=amax * 0.3)
    ax.set_title('Observed shot (3D elastic, Uz)')
    ax.set_xlabel('Offset (m)'); ax.set_ylabel('Time (s)')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_shot_gather.png', dpi=120); plt.close(fig)
    res0 = (syn0[0][:, :, 2] - obs[0][:, :, 2]).T
    fig, ax = plt.subplots(figsize=(9, 4))
    ax.imshow(res0, extent=[0, ng * dx, nt * dt, 0], cmap='gray', aspect='auto',
              vmin=-amax * 0.3, vmax=amax * 0.3)
    ax.set_title('Initial residual (3D elastic, Uz)')
    ax.set_xlabel('Offset (m)'); ax.set_ylabel('Time (s)')
    fig.tight_layout(); fig.savefig(OUT / 'fwi_shot_residual.png', dpi=120); plt.close(fig)

    np.savetxt(OUT / 'fwi_misfit.txt', mvals, fmt='%.6e')
    with open(OUT / 'fwi_summary.txt', 'w', encoding='utf-8') as fh:
        fh.write('backend = Python / numpy adjoint-state (3D ELASTIC)\n')
        fh.write('data source = synthetic 3D two-layer + anomaly\n')
        fh.write('wave type = elastic, two parameters Vp/Vs, 3-component records\n')
        fh.write('iterations accepted = %d\n' % (len(mvals) - 1))
        fh.write('initial misfit = %.6e\n' % m0)
        fh.write('final misfit   = %.6e\n' % mvals[-1])
        fh.write('misfit reduction = %.2f%%\n' % (100 * (1 - mvals[-1] / m0)))
        fh.write('Vp RMSE = %.3f -> %.3f m/s\n' % (rmse0_vp, rmsef_vp))
        fh.write('Vs RMSE = %.3f -> %.3f m/s\n' % (rmse0_vs, rmsef_vs))
        fh.write('gradcheck cosine Vp = %.4f; Vs = %.4f\n' % (cv, cs))
        fh.write('grid = %d x %d x %d, dx=dy=dz=%.1f m, nt=%d\n'
                 % (nz, ny, nx, dx, nt))
    with open(OUT / 'fwi_meta.txt', 'w', encoding='utf-8') as fh:
        fh.write('nx=%d\nnz=%d\ndx=%.6f\ndz=%.6f\n' % (nx, nz, dx, dz))
        fh.write('vmin=%.1f\nvmax=%.1f\n' % (float(np.min(vp)), float(np.max(vp))))
        fh.write('layout=trace_major_z_fastest\nwave=elastic3d\n')
    np.ascontiguousarray(vp[:, iy, :].T.astype(np.float32)).tofile(OUT / 'fwi_final_vp.f32')
    np.ascontiguousarray(vs[:, iy, :].T.astype(np.float32)).tofile(OUT / 'fwi_final_vs.f32')
    print('DONE (3D elastic). Figures saved to', OUT, flush=True)


if __name__ == '__main__':
    main()
