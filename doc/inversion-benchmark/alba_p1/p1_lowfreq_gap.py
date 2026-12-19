#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""分析自研低频 vs Jason低频差距, 找可独立重建的部分
重点: Zs 对 Jason 低频敏感(0.328->0.418), 检查 Zs/Zp 低频差在哪
"""
import sys
import numpy as np
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/')
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import full3d_alba_inversion as f3

BASE=f3.BASE; RES=f3.RES_DIR; OUT=r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
NS=f3.NS; DT=f3.DT; CS=f3.CMP_START; NC=f3.NCMP
tgrid=f3.T0+np.arange(NS)*DT

jzp=f3.read_segy(RES+'inverted_impedance.sgy',152)
jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(f3.read_segy(BASE+'seismic_near.sgy',NS)['x'],
                                                     f3.read_segy(BASE+'seismic_near.sgy',NS)['y']))}
# 直接用 jzp 道顺序

def lowcomp(dwin,valid,lo):
    lg=np.where(valid,np.log(np.clip(dwin,lo,None)),np.nan)
    cm=np.array([np.nanmedian(lg[:,t]) if np.any(valid[:,t]) else 15.0 for t in range(lg.shape[1])])
    for t in range(lg.shape[1]):
        m=np.isnan(lg[:,t])
        if m.any():lg[m,t]=cm[t]
    return f3.smooth_2d(lg,3.0,DT)

jp=jzp['data'][:,:NC]; js=jzs['data'][:,:NC]
valid=(jp>0)&(js>0)
LJp=lowcomp(jp,valid,1e3); LJs=lowcomp(js,valid,1e3)
lp,ls,_=f3.build_low_model(tgrid)
L0p=np.broadcast_to(lp[CS:],LJp.shape); L0s=np.broadcast_to(ls[CS:],LJs.shape)

print('=== 低频均值/形态 (valid内) ===')
for nm,LJ,L0 in [('Zp',LJp,L0p),('Zs',LJs,L0s)]:
    v=valid
    print(f'{nm}: Jason低频 mean={LJ[v].mean():.4f} std(逐道均值)={LJ.mean(axis=1).std():.4f} 横向span={np.ptp(LJ.mean(axis=1)):.4f}')
    print(f'     自研低频 mean={L0[v].mean():.4f} std(逐道均值)={L0.mean(axis=1).std():.4f} 横向span={np.ptp(L0.mean(axis=1)):.4f}')
    print(f'     Jason-自研 逐道均值差 mean={(LJ-L0).mean():.4f} std={(LJ-L0).mean(axis=1).std():.4f}')
    print(f'     corr(逐道均值, Jason)={np.corrcoef(LJ.mean(axis=1)[v[:,0]],L0.mean(axis=1)[v[:,0]])[0,1]:+.4f}')

# Vp/Vs = Zp/Zs 的低频
print('\n=== Vp/Vs 低频 (Zp-Zs 的 log 差) ===')
LJvv=LJp-LJs; L0vv=L0p-L0s
v=valid
print(f'Jason Vp/Vs低频 mean={np.exp(LJvv[v]).mean():.3f} std(逐道均值)={LJvv.mean(axis=1).std():.4f}')
print(f'自研 Vp/Vs低频 mean={np.exp(L0vv[v]).mean():.3f} std(逐道均值)={L0vv.mean(axis=1).std():.4f}')
print(f'corr(Jason VpVs低频, 自研)={np.corrcoef(LJvv.mean(axis=1)[v[:,0]],L0vv.mean(axis=1)[v[:,0]])[0,1]:+.4f}')

# 关键: Zs 低频的横向变化是否可由层位解释
hz=np.load(OUT+'horizons.npz')
near=f3.read_segy(BASE+'seismic_near.sgy',NS)
key2={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key2[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
for nm,harr in [('top',hz['BaseOlig_m100']),('bot',hz['Bluemarker_p100'])]:
    hv=harr[idx]
    print(f'\ncorr(层位{nm}时间, Jason Zs低频逐道均值) = {np.corrcoef(hv[v[:,0]],LJs.mean(axis=1)[v[:,0]])[0,1]:+.4f}')
    print(f'corr(层位{nm}时间, Jason Zp低频逐道均值) = {np.corrcoef(hv[v[:,0]],LJp.mean(axis=1)[v[:,0]])[0,1]:+.4f}')
