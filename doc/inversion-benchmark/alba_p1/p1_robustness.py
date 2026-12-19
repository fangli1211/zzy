#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""抗过拟合验证: 层位对齐提升是否稳健
1) 频率稳健性: 25/30/35Hz 三个子波下, 对齐提升是否都在
2) 空间分块: 把工区分成4块, 每块单独看提升方向是否一致
3) 用 ndiff(最严格,不受低频影响) 看对齐是否真的改善高频形态
"""
import json,sys
import numpy as np
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/')
sys.path.insert(0,r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import full3d_alba_inversion as f3
import full3d_spatial_inv as sp
from reinv_new_wavelet import build_operator

BASE=f3.BASE; RES=f3.RES_DIR; OUT=r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
NS=f3.NS; DT=f3.DT; CS=f3.CMP_START; NC=f3.NCMP
tgrid=f3.T0+np.arange(NS)*DT

near=f3.read_segy(BASE+'seismic_near.sgy',NS); far=f3.read_segy(BASE+'seismic_far.sgy',NS)
jzp=f3.read_segy(RES+'inverted_impedance.sgy',152); jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
jrho=f3.read_segy(RES+'inverted_density.sgy',152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
nbr,dh,_,_=sp.build_adjacency(jzp['x'],jzp['y'])
d=np.vstack([near['data'][idx,:].T,far['data'][idx,:].T]).astype(np.float32)
jpo=jzp['data'][:,:NC].astype(np.float32); jso=jzs['data'][:,:NC].astype(np.float32); jro=jrho['data'][:,:NC].astype(np.float32)
lp,ls,lr=f3.build_low_model(tgrid)
hz=np.load(OUT+'horizons.npz')
top=hz['BaseOlig_m100'][idx]; bot=hz['Bluemarker_p100'][idx]
TAU=np.linspace(0,1,80)
# 预计算 aligned (与mm无关的部分: 时间映射权重), 但aligned依赖mm值, 需每次算

def get_aligned(mm):
    aligned=np.zeros_like(mm)
    for p in range(3):
        tc=np.zeros((len(idx),len(TAU)))
        for i in range(len(idx)):
            tt=top[i]+TAU*(bot[i]-top[i]); tc[i]=np.interp(tt,tgrid,mm[p][:,i])
        avg=tc.mean(axis=0)
        for i in range(len(idx)):
            tau_i=np.clip((tgrid-top[i])/(bot[i]-top[i]+1e-9),0,1)
            aligned[p][:,i]=np.interp(tau_i,TAU,avg)
    return aligned

def qc(mm,mask_slice=None):
    zp=np.exp((lp[:,None]+mm[0])[CS:,:]).T.astype(np.float32)
    m=f3.compare(zp,jpo if jpo.shape[0]==zp.shape[0] else jpo, jpo, jpo, jpo, jpo)
    # 简化: 只算 Zp 与 Jason 的三种corr, 支持空间子集
    if mask_slice is None:
        aa=zp[:,:NC]; bb=jpo
    else:
        aa=zp[mask_slice][:,:NC]; bb=jpo[mask_slice]
    valid=(bb>0)&(aa>0)
    la=np.where(valid,np.log(np.clip(aa,1e3,None)),0)
    lb=np.where(valid,np.log(np.clip(bb,1e3,None)),0)
    def C(a,b,m):
        a=a[m]-a[m].mean(); b=b[m]-b[m].mean()
        d=np.linalg.norm(a)*np.linalg.norm(b)
        return float(a@b/d) if d>0 else np.nan
    corr=C(la,lb,valid)
    # 空间高通(时间片减道间均值) + 时间高通
    sa=np.where(valid,la, np.nan); sb=np.where(valid,lb,np.nan)
    ma=np.nanmean(sa,axis=0); mb=np.nanmean(sb,axis=0)
    sa=sa-ma; sb=sb-mb
    sa=np.where(valid,sa,0); sb=np.where(valid,sb,0)
    hp=C(f3.smooth_2d(sa,3.0,DT)-sa, f3.smooth_2d(sb,3.0,DT)-sb, valid)*-1  # hp = orig - low = -(low-orig)
    # ndiff
    da=np.diff(la,axis=0); db=np.diff(lb,axis=0); md=valid[1:]&valid[:-1]
    nd=C(da,db,md)
    return corr,hp,nd

print('=== 1) 频率稳健性 ===',flush=True)
res_freq={}
for freq in [25.0,30.0,35.0]:
    A,GsT,cn,_,_,_=build_operator(freq,-1.0,0)
    mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)
    al=get_aligned(mm)
    mnew=0.5*mm+0.5*al
    c0,h0,n0=qc(mm); c1,h1,n1=qc(mnew)
    res_freq[str(int(freq))]=dict(base_c=c0,aligned_c=c1,d_c=c1-c0,base_nd=n0,aligned_nd=n1)
    print(f'{freq:.0f}Hz: corr {c0:+.4f}->{c1:+.4f} (Δ{c1-c0:+.4f})  ndiff {n0:+.4f}->{n1:+.4f}',flush=True)

print('\n=== 2) 空间分块(35Hz) ===',flush=True)
A,GsT,cn,_,_,_=build_operator(35.0,-1.0,0)
mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)
al=get_aligned(mm); mnew=0.5*mm+0.5*al
res_block={}
x=jzp['x']; y=jzp['y']
xmed=np.median(x); ymed=np.median(y)
blocks={'Q1_xly_l':x<xmed,'Q2_xhy_l':x>=xmed,'Q3_xly_h':(x<xmed)&(y>=ymed),'Q4_xhy_h':(x>=xmed)&(y>=ymed)}
# 简单2x2: 用 x,y 中位数切
qx=x>=xmed; qy=y>=ymed
blocks={'Q1':(~qx)&(~qy),'Q2':(qx)&(~qy),'Q3':(~qx)&(qy),'Q4':(qx)&(qy)}
for name,mask in blocks.items():
    if mask.sum()<100: continue
    c0,_,n0=qc(mm,mask); c1,_,n1=qc(mnew,mask)
    res_block[name]=dict(base=c0,aligned=c1,d=c1-c0,nd_d=n1-n0,n=mask.sum())
    print(f'{name} n={mask.sum():5d}: corr {c0:+.4f}->{c1:+.4f} (Δ{c1-c0:+.4f})  ndiff Δ{n1-n0:+.4f}',flush=True)

json.dump(dict(freq=res_freq,block=res_block),open(OUT+'p1_robustness.json','w'),indent=2)
