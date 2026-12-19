#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""严格对比 UI 上同一数据"层位对齐关/开"两版结果体。
   输出：数值差异统计 + 差异剖面图 + 判定表。
"""
import os, sys, json
import numpy as np

ROOT = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/ui_compare'
OUT  = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare'


def read_meta(p):
    d = {}
    txt = open(p, encoding='utf-8', errors='replace').read()
    for line in txt.split('---REPORT---')[0].splitlines():
        if '=' in line:
            k, v = line.split('=', 1)
            d[k.strip()] = v.strip()
    d['report'] = txt.split('---REPORT---',1)[1].strip() if '---REPORT---' in txt else ''
    return d


def load_vol(dumpdir, name, ntr, nz):
    p = os.path.join(dumpdir, name + '.bin')
    a = np.fromfile(p, dtype='<f4')
    return a.reshape(nz, ntr)   # C++ 存储 [ntr*nz]，索引 t*nz+k -> 转置为 [nz,ntr]


def finite_stats(a):
    m = np.isfinite(a) & (a > 0)
    return dict(mean=float(np.mean(a[m])) if m.any() else 0.0,
                std=float(np.std(a[m])) if m.any() else 0.0,
                pct=float(m.mean()))


def corr_same_mask(a, b):
    m = np.isfinite(a) & np.isfinite(b) & (a > 0) & (b > 0)
    if m.sum() < 10:
        return float('nan')
    return float(np.corrcoef(a[m], b[m])[0, 1])


def main():
    A = ROOT + '/A_off'; B = ROOT + '/B_on'
    ma = read_meta(A + '/dump/meta.txt')
    mb = read_meta(B + '/dump/meta.txt')
    nz = int(ma['nz']); ntr = int(ma['ntr'])
    print('grid: nz=%d ntr=%d dt=%s' % (nz, ntr, ma['dt']))
    print('A off: align=%s ntr_done=%s resid_drop=%s%% elapsed=%ss'
          % (ma['horizon_align'], ma['ntr_done'], ma['resid_drop_pct'], ma['elapsed_s']))
    print('B on : align=%s alpha=%s horizon_ntr=%s ntr_done=%s resid_drop=%s%% elapsed=%ss'
          % (mb['horizon_align'], mb['horizon_alpha'], mb['horizon_ntr'],
             mb['ntr_done'], mb['resid_drop_pct'], mb['elapsed_s']))

    res = {'grid': dict(nz=nz, ntr=ntr, dt=ma['dt']),
           'A': {k: ma.get(k) for k in ('horizon_align','ntr_done','resid_drop_pct','elapsed_s')},
           'B': {k: mb.get(k) for k in ('horizon_align','horizon_alpha','horizon_ntr',
                                        'ntr_done','resid_drop_pct','elapsed_s')},
           'props': {}}

    for prop in ('zp', 'zs', 'rho', 'vpvs'):
        a = load_vol(A + '/dump', prop, ntr, nz)
        b = load_vol(B + '/dump', prop, ntr, nz)
        m = np.isfinite(a) & np.isfinite(b) & (a > 0) & (b > 0)
        diff = b - a
        md = diff[m]
        sa, sb = finite_stats(a), finite_stats(b)
        entry = dict(
            a_mean=sa['mean'], b_mean=sb['mean'],
            mean_shift=sb['mean'] - sa['mean'],
            mean_shift_pct=(sb['mean']-sa['mean'])/sa['mean']*100 if sa['mean'] else 0,
            corr=corr_same_mask(a, b),
            diff_mean=float(np.mean(md)) if md.size else 0.0,
            diff_absmean=float(np.mean(np.abs(md))) if md.size else 0.0,
            diff_std=float(np.std(md)) if md.size else 0.0,
            diff_max=float(np.max(np.abs(md))) if md.size else 0.0,
            changed_pct=float(np.mean(np.abs(md) > 1e-3*max(1,abs(sa['mean'])))) if md.size else 0.0,
            valid_pct=float(m.mean()),
        )
        res['props'][prop] = entry
        print('%-5s  A=%.4e  B=%.4e  shift=%+.3f%%  corr=%.5f  |diff|mean=%.4e  max=%.4e  changed=%.1f%%'
              % (prop, sa['mean'], sb['mean'], entry['mean_shift_pct'],
                 entry['corr'], entry['diff_absmean'], entry['diff_max'],
                 entry['changed_pct']*100))

    json.dump(res, open(OUT + '/ui_compare_metrics.json','w'), indent=2, ensure_ascii=False)
    print('saved ui_compare_metrics.json')

    # 差异剖面图（Zp/Zs 各一张：关 / 开 / 差）
    try:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        for prop in ('zp', 'zs'):
            a = load_vol(A + '/dump', prop, ntr, nz)
            b = load_vol(B + '/dump', prop, ntr, nz)
            diff = b - a
            fig, axes = plt.subplots(1, 3, figsize=(16, 6), sharey=True)
            vmin = np.nanpercentile(a[a>0], 5) if np.any(a>0) else 0
            vmax = np.nanpercentile(a[a>0], 95) if np.any(a>0) else 1
            im0 = axes[0].imshow(a, aspect='auto', cmap='viridis', vmin=vmin, vmax=vmax)
            axes[0].set_title('A off (%s)' % prop)
            im1 = axes[1].imshow(b, aspect='auto', cmap='viridis', vmin=vmin, vmax=vmax)
            axes[1].set_title('B on (%s, alpha=0.5)' % prop)
            lim = np.nanpercentile(np.abs(diff), 95) if np.any(np.isfinite(diff)) else 1
            im2 = axes[2].imshow(diff, aspect='auto', cmap='RdBu_r', vmin=-lim, vmax=lim)
            axes[2].set_title('B - A (diff)')
            for ax in axes:
                ax.set_xlabel('trace'); ax.set_ylabel('sample')
            fig.colorbar(im0, ax=axes[0], fraction=0.046)
            fig.colorbar(im1, ax=axes[1], fraction=0.046)
            fig.colorbar(im2, ax=axes[2], fraction=0.046)
            fig.tight_layout()
            fig.savefig(OUT + '/ui_compare_%s.png' % prop, dpi=110)
            plt.close(fig)
            print('saved ui_compare_%s.png' % prop)
    except Exception as e:
        print('plot skipped:', e)


if __name__ == '__main__':
    main()
