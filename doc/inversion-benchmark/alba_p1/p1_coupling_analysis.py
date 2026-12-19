#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""解读 Oracle 悖论: 为何单独替换低频/扰动都暴跌?
检查: 低频分量差异、扰动分量差异、以及两者相关性结构
"""
import sys
import numpy as np
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/')
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import full3d_alba_inversion as f3
import full3d_spatial_inv as sp
from reinv_new_wavelet import build_operator

BASE=f3.BASE; RES=f3.RES_DIR; OUT=r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
NS=f3.NS; DT=f3.DT; CS=f3.CMP_START; NC=f3.NCMP
tgrid=f3.T0+np.arange(NS)*DT

jzp=f3.read_segy(RES+'inverted_impedance.sgy',152)
near=f3.read_segy(BASE+'seismic_near.sgy',NS)
far=f3.read_segy(BASE+'seismic_far.sgy',NS)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
nbr,dh,_,_=sp.build_adjacency(jzp['x'],jzp['y'])
d=np.vstack([near['data'][idx,:].T,far['data'][idx,:].T]).astype(np.float32)
jpo=jzp['data'][:,:NC].astype(np.float32)

# Jason log 分解
LJ=f3.smooth_2d(np.log(np.clip(jzp['data'][:,:NS],1e3,None)),3.0,DT)[:,:NC]
PJ=np.log(np.clip(jpo,1e3,None))-LJ
# 自研低频
lp,_,_=f3.build_low_model(tgrid)
L0=np.broadcast_to(lp[CS:],(len(idx),NC)).copy()
# 自研扰动
A,GsT,cn,_,_,_=build_operator(35.0,-1.0,0)
mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)
P0=mm[0][CS:,:].T

def stats(x,name):
    finite=np.isfinite(x)
    v=x[finite]
    print(f"{name}: mean={v.mean():+.4f} std={v.std():.4f} ptp={np.ptp(v):.3f} "
          f"rowstd(平均)={np.nanstd(x,axis=1).mean():.4f} colstd(平均)={np.nanstd(x,axis=0).mean():.4f}")

print('=== 分量统计 (log Zp) ===')
stats(L0,'自研低频 L0'); stats(LJ,'Jason低频 LJ')
stats(P0,'自研扰动 P0'); stats(PJ,'Jason扰动 PJ')

print('\n=== 低频分量之间 ===')
print(f"corr(L0, LJ) 逐元素 = {np.corrcoef(L0.ravel()[::37],LJ.ravel()[::37])[0,1]:+.4f}")
print(f"  每行(道)均值差 L0-LJ = {np.mean(L0-LJ):+.4f}, 逐道均值差std = {np.std((L0-LJ).mean(axis=1)):.4f}")
print(f"  逐样点(列)均值差std = {np.std((L0-LJ).mean(axis=0)):.4f}")

print('\n=== 扰动分量之间 ===')
print(f"corr(P0, PJ) 逐元素 = {np.corrcoef(P0.ravel()[::37],PJ.ravel()[::37])[0,1]:+.4f}")
print(f"  P0 std={P0.std():.4f} vs PJ std={PJ.std():.4f}  -> P0高频能量{'过大' if P0.std()>PJ.std() else '过小'}")

print('\n=== 为何 LJ+P0 暴跌: 检查 Jason 低频 LJ 已含大部分信号 ===')
# Jason 真值 = LJ + PJ. 自研扰动 P0 与真值残差(PJ)的关系
print(f"corr(P0, PJ) 去均值逐道 = ",end='')
a=P0-P0.mean(axis=1,keepdims=True); b=PJ-PJ.mean(axis=1,keepdims=True)
print(f"{np.corrcoef(a.ravel()[::37],b.ravel()[::37])[0,1]:+.4f}")
# 关键: LJ 相比 L0 已经包含了真实构造, P0 是在 L0 基础上学的扰动, 二者基准不同
print(f"\nLJ-L0 的逐道均值 std={np.std((LJ-L0).mean(axis=1)):.4f} (低频基准差)")
print(f"P0 逐道均值 std={np.std(P0.mean(axis=1)):.4f}")
print(f"PJ 逐道均值 std={np.std(PJ.mean(axis=1)):.4f}")
