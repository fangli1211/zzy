#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""P1 诊断: 井位处层位时间 vs 井曲线时间覆盖, 层位拉齐前后井间差异"""
import sys
import numpy as np
sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/')
sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import well_inv_alba as w
import full3d_alba_inversion as f3

BASE = r'E:/AI/workbuddy/2026-12-16-10-31-36/m0_alba_mods/'
OUT  = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
WELLS = ['16_26-5','26-15','26-23']
TRACE = {'16_26-5':14287,'26-15':26045,'26-23':6737}

hz = np.load(OUT+'horizons.npz')
layers = ['BaseOlig_m100','Base_Oligocene','Blue_Marker','Bluemarker_p100']

print("=== 井位处层位时间 (s) ===")
for nm in WELLS:
    j = TRACE[nm]
    vals = [float(hz[L][j]) for L in layers]
    print(f"{nm:9s} trace={j:6d}: " + "  ".join(f"{L}={v:.3f}" for L,v in zip(layers,vals)))

# 扩展时间网格上提取井低频曲线
tfull = 1.3 + np.arange(301)*0.004   # 1.3~2.5s
print("\n=== 井低频曲线 time域 (logZp, 3Hz低通) 在层位锚点的值 ===")
curves=[]
for nm in WELLS:
    wl=w.read_well(BASE+'alba_well_%s_jgw.dat'%nm)
    wv,_=w.well_at_time(wl, tfull)
    lp=w.smooth_gauss(np.log(wv['zp']), 3.0, 0.004)
    curves.append(lp)
    j=TRACE[nm]
    t1=float(hz['BaseOlig_m100'][j]); t2=float(hz['Bluemarker_p100'][j])
    v1=np.interp(t1,tfull,lp); v2=np.interp(t2,tfull,lp)
    print(f"{nm:9s}: logZp@Ttop({t1:.3f})={v1:.4f}  @Tbase({t2:.3f})={v2:.4f}  "
          f"井time覆盖={wl['time'].min():.2f}~{wl['time'].max():.2f}s")
curves=np.asarray(curves)

# 时间域井间差异
print("\n=== 井间差异: 时间域 vs 层位域 ===")
mask=(tfull>=1.6)&(tfull<=2.2)
td_std=np.std(curves[:,mask],axis=0).mean()
print(f"时间域 logZp 逐样点井间std(1.6-2.2s): {td_std:.4f}")

# 层位域: τ=(t-Ttop_j)/(Tbase_j-Ttop_j)
tau_grid=np.linspace(0,1,101)
tau_curves=[]
for k,nm in enumerate(WELLS):
    j=TRACE[nm]
    t1=float(hz['BaseOlig_m100'][j]); t2=float(hz['Bluemarker_p100'][j])
    tjm=t1+tau_grid*(t2-t1)
    tau_curves.append(np.interp(tjm,tfull,curves[k]))
tau_curves=np.asarray(tau_curves)
sd_std=np.std(tau_curves,axis=0).mean()
print(f"层位域 logZp 逐样点井间std(τ0-1):        {sd_std:.4f}")
print(f"  -> 层位拉齐后井间差异 {'增大' if sd_std>td_std else '减小'} {abs(sd_std-td_std)/td_std*100:.1f}%")
