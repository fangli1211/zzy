# -*- coding: utf-8 -*-
"""
Derive PNG figures and an importable f32 velocity cube from sffwi2d outputs.

sffwi2d writes its cubes as "text header + inline float32" to stdout; SCons
captures that into vupdates.rsf / objs.rsf.  This script reads the tail of
those files (the actual payload), then produces the same deliverables as the
Python/numpy backend so both backends are usable from the same wizard:

    fwi_final_vp.f32                 [nx][nz], depth varies fastest (CBVS)
    fwi_meta.txt                     nx/nz/dx/dz/vmin/vmax/layout
    fwi_velocity_comparison.png      true / initial / inverted velocity
    fwi_misfit.png                   normalized objective vs iteration

Usage:
    python fix_mad_outputs.py --workdir <madworkdir> --outdir <resultdir> \
           --niter N
"""
import argparse
import re
from pathlib import Path

import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt


def rsf_header(path):
    """Collect key=value pairs from the leading text block of an RSF file."""
    kv = {}
    with open(path, 'rb') as fh:
        for raw in fh:
            line = raw.decode('ascii', 'ignore').strip()
            if line.startswith('#'):
                continue
            if not line:
                if kv:
                    break
                continue
            found = re.findall(r'([A-Za-z_]\w*)\s*=\s*("[^"]*"|\S+)', line)
            if not found:
                break
            for key, val in found:
                kv[key] = val.strip().strip('"')
    return kv


def inline_tail(path, nfloat):
    """Last nfloat float32 values of a header+inline RSF file."""
    with open(path, 'rb') as fh:
        raw = fh.read()
    need = nfloat * 4
    if len(raw) < need:
        raise SystemExit('%s: %d bytes, need at least %d'
                         % (path, len(raw), need))
    return np.frombuffer(raw[-need:], dtype='<f4').astype(np.float32).copy()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--workdir', required=True)
    ap.add_argument('--outdir', required=True)
    ap.add_argument('--niter', type=int, required=True)
    args = ap.parse_args()

    wd, od = Path(args.workdir), Path(args.outdir)
    od.mkdir(parents=True, exist_ok=True)

    hdr = rsf_header(wd / 'init.rsf')
    nz = int(float(hdr.get('n1', 80)))
    nx = int(float(hdr.get('n2', 100)))
    dz = float(hdr.get('d1', 10.0))
    dx = float(hdr.get('d2', 10.0))
    npair = nx * nz

    true = np.fromfile(wd / 'true.rsf@', dtype='<f4')[:npair].reshape(nz, nx)
    init = np.fromfile(wd / 'init.rsf@', dtype='<f4')[:npair].reshape(nz, nx)
    final = inline_tail(wd / 'vupdates.rsf', npair).reshape(nz, nx)
    objs = inline_tail(wd / 'objs.rsf', max(1, args.niter))

    # CBVS writer expects [nx][nz] with depth varying fastest.
    np.ascontiguousarray(final.T.astype(np.float32)).tofile(
        od / 'fwi_final_vp.f32')
    with open(od / 'fwi_meta.txt', 'w', encoding='utf-8') as fh:
        fh.write('nx=%d\nnz=%d\ndx=%.6f\ndz=%.6f\n' % (nx, nz, dx, dz))
        fh.write('vmin=%.1f\nvmax=%.1f\n'
                 % (float(final.min()), float(final.max())))
        fh.write('layout=trace_major_z_fastest\n')

    vmin = min(float(true.min()), float(init.min()), float(final.min()))
    vmax = max(float(true.max()), float(init.max()), float(final.max()))
    extent = [0, nx * dx, nz * dz, 0]
    fig, axes = plt.subplots(1, 3, figsize=(15, 4.8), sharex=True, sharey=True)
    for ax, model, title in zip(
            axes, (true, init, final),
            ('True model', 'Initial model', 'sffwi2d final (iter %d)' % args.niter)):
        im = ax.imshow(model, extent=extent, vmin=vmin, vmax=vmax,
                       cmap='jet', aspect='auto')
        ax.set_title(title, fontsize=11)
        ax.set_xlabel('Lateral (m)')
    axes[0].set_ylabel('Depth (m)')
    cbar = fig.colorbar(im, ax=axes, fraction=0.02, pad=0.02)
    cbar.set_label('Velocity (m/s)')
    fig.suptitle('2D Acoustic FWI - Madagascar sffwi2d', fontsize=14)
    fig.subplots_adjust(top=0.84, right=0.90, bottom=0.16)
    fig.savefig(od / 'fwi_velocity_comparison.png', dpi=120)
    plt.close(fig)

    fig, ax = plt.subplots(figsize=(7.2, 4.6))
    ax.plot(np.arange(1, len(objs) + 1), objs, 'o-', color='#c0392b', lw=2)
    ax.set_xlabel('Iteration')
    ax.set_ylabel('Normalized objective (obj/obj1)')
    ax.set_title('Madagascar sffwi2d convergence')
    ax.grid(True, alpha=0.3)
    fig.tight_layout()
    fig.savefig(od / 'fwi_misfit.png', dpi=120)
    plt.close(fig)

    reduction = (100.0 * (1.0 - float(objs[-1]) / float(objs[0]))
                 if float(objs[0]) > 0 else 0.0)
    print('mad_outputs ready: grid=%dx%d niter=%d obj %.4f -> %.4f '
          '(%.2f%%), vmin=%.1f vmax=%.1f'
          % (nx, nz, len(objs), float(objs[0]), float(objs[-1]),
             reduction, float(final.min()), float(final.max())), flush=True)


if __name__ == '__main__':
    main()
