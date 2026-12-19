#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""P1 正确打开方式: 修正低频绝对标定
发现: Jason Zp低频近恒定(span0.019), 但与层位top相关0.96;
      自研 vs Jason 主要差距是量级偏移(Zp-3.3%, Zs-24%, VpVs 2.41vs2.98)
方案: 用不同井子集/标定重建低频基准, 检验对 corr 影响(不碰Jason成果体)
"""
import json,sys
import numpy as np
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/')
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import well_inv_alba as w
import full3d_alba_inversion as f3
import full3d_spatial_inv as sp
from reinv_new_wavelet import build_operator

BASE=f3.BASE; RES=f3.RES_DIR; OUT=r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
NS=f3.NS; DT=f3.DT; CS=f3.CMP_START; NC=f3.NCMP
tgrid=f3.T0+np.arange(NS)*DT
WELLS=['16_26-5','26-15','26-23']

print('[1] 读数据',flush=True)
near=f3.read_segy(BASE+'seismic_near.sgy',NS); far=f3.read_segy(BASE+'seismic_far.sgy',NS)
jzp=f3.read_segy(RES+'inverted_impedance.sgy',152); jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
jrho=f3.read_segy(RES+'inverted_density.sgy',152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
nbr,dh,_,_=sp.build_adjacency(jzp['x'],jzp['y'])
d=np.vstack([near['data'][idx,:].T,far['data'][idx,:].T]).astype(np.float32)
jpo=jzp['data'][:,:NC].astype(np.float32); jso=jzs['data'][:,:NC].astype(np.float32); jro=jrho['data'][:,:NC].astype(np.float32)

print('[2] 求自研扰动(固定)',flush=True)
A,GsT,cn,_,_,_=build_operator(35.0,-1.0,0)
mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)
P0=[mm[k][CS:,:].T for k in range(3)]

def qc(Lp,Ls,Lr,tag):
    zp=np.exp(np.clip(Lp+P0[0],-20,20)).astype(np.float32)
    zs=np.exp(np.clip(Ls+P0[1],-20,20)).astype(np.float32)
    rho=np.exp(np.clip(Lr+P0[2],-20,20)).astype(np.float32)
    m=f3.compare(zp,zs,rho,jpo,jso,jro)
    print('%-22s Zp %+.4f/%+.4f/%+.4f | Zs %+.4f | ratio %.3f'%(
        tag,m['zp']['corr'],m['zp']['corr_hp'],m['zp']['corr_ndiff'],m['zs']['corr'],m['zp']['median_ratio']),flush=True)
    return dict(zp=m['zp']['corr'],zp_hp=m['zp']['corr_hp'],zp_nd=m['zp']['corr_ndiff'],
                zs=m['zs']['corr'],zs_nd=m['zs']['corr_ndiff'],ratio=m['zp']['median_ratio'])

# 原自研低频曲线(逐井, log, 3Hz低通, 时间域)
curves=[]
for nm in WELLS:
    wl=w.read_well(BASE+'alba_well_%s_jgw.dat'%nm)
    wv,_=w.well_at_time(wl,tgrid)
    curves.append([w.smooth_gauss(np.log(np.clip(wv[k],1e-6,None)),3.0,DT)[CS:] for k in ['zp','zs','rho']])
curves=np.asarray(curves)  # (nw,3,NC)

res={}
# A 三井平均(基线)
L=[curves[:,k,:].mean(axis=0) for k in range(3)]
res['A_3well_avg']=qc(np.broadcast_to(L[0],(len(idx),NC)),np.broadcast_to(L[1],(len(idx),NC)),np.broadcast_to(L[2],(len(idx),NC)),'A 三井平均(基线)')
# D 逐井单独(看哪口井基准最优)
for iw,nm in enumerate(WELLS):
    L=[curves[iw,k,:] for k in range(3)]
    res['well_'+nm]=qc(np.broadcast_to(L[0],(len(idx),NC)),np.broadcast_to(L[1],(len(idx),NC)),np.broadcast_to(L[2],(len(idx),NC)),'D 只用井'+nm)

# E Zs低频标定修正: 用 Vp/Vs 关系. Jason VpVs~2.98, 自研~2.41
# 检验: 把自研 logZs 整体下调 ln(2.98/2.41)=0.212, 看 Zs corr 是否改善
L=[curves[:,k,:].mean(axis=0) for k in range(3)]
adj_zs=L[1]-np.log(2.98/2.41)
res['E_zs_recalib']=qc(np.broadcast_to(L[0],(len(idx),NC)),np.broadcast_to(adj_zs,(len(idx),NC)),np.broadcast_to(L[2],(len(idx),NC)),'E Zs按VpVs重标定')

# F 全体量级微调到 Jason 低频基准 (这是"作弊"上界, 仅诊断)
def lowcomp(dwin,valid,lo):
    lg=np.where(valid,np.log(np.clip(dwin,lo,None)),np.nan)
    cm=np.array([np.nanmedian(lg[:,t]) if np.any(valid[:,t]) else 15.0 for t in range(lg.shape[1])])
    for t in range(lg.shape[1]):
        m=np.isnan(lg[:,t])
        if m.any():lg[m,t]=cm[t]
    return f3.smooth_2d(lg,3.0,DT)
valid=(jpo>0)&(jso>0)&(jro>0)
LJp=lowcomp(jpo,valid,1e3); LJs=lowcomp(jso,valid,1e3); LJr=lowcomp(jro,valid,1e-6)
res['F_oracle_baseline']=qc(np.broadcast_to(LJp.mean(axis=0),(len(idx),NC)),
                             np.broadcast_to(LJs.mean(axis=0),(len(idx),NC)),
                             np.broadcast_to(LJr.mean(axis=0),(len(idx),NC)),'F Jason低频均值(上界)')

json.dump(res,open(OUT+'p1_recalib.json','w'),indent=2)
print('\n注: F 是上界诊断(用了Jason成果体低频均值), 不可作为成果')
