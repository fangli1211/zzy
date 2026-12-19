#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Oracle 分解(修复零值bug): Jason体32%零值先屏蔽再log低通"""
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

print('[1] 读数据',flush=True)
near=f3.read_segy(BASE+'seismic_near.sgy',NS); far=f3.read_segy(BASE+'seismic_far.sgy',NS)
jzp=f3.read_segy(RES+'inverted_impedance.sgy',152)
jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
jrho=f3.read_segy(RES+'inverted_density.sgy',152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
nbr,dh,_,_=sp.build_adjacency(jzp['x'],jzp['y'])
d=np.vstack([near['data'][idx,:].T,far['data'][idx,:].T]).astype(np.float32)
jpo=jzp['data'][:,:NC].astype(np.float32); jso=jzs['data'][:,:NC].astype(np.float32); jro=jrho['data'][:,:NC].astype(np.float32)
valid=(jpo>0)&(jso>0)&(jro>0)
print('    valid pct %.1f%%'%(valid.mean()*100),flush=True)

def log_decomp(dwin, valid, lo):
    """dwin(ntr,NC): 屏蔽无效, log低通3Hz, 返回低频(ntr,NC)"""
    lg=np.where(valid, np.log(np.clip(dwin,lo,None)), np.nan)
    colmed=np.array([np.nanmedian(lg[:,t]) if np.any(valid[:,t]) else 15.0 for t in range(lg.shape[1])])
    for t in range(lg.shape[1]):
        m=np.isnan(lg[:,t])
        if m.any(): lg[m,t]=colmed[t]
    return f3.smooth_2d(lg,3.0,DT)

LJ_p=log_decomp(jpo,valid,1e3)
LJ_s=log_decomp(jso,valid,1e3)
LJ_r=log_decomp(jro,valid,1e-6)
lpj=np.log(np.clip(jpo,1e3,None)); lsj=np.log(np.clip(jso,1e3,None)); lrj=np.log(np.clip(jro,1e-6,None))
PJ_p=lpj-LJ_p; PJ_s=lsj-LJ_s; PJ_r=lrj-LJ_r

lp,ls,lr=f3.build_low_model(tgrid)
L0_p=np.broadcast_to(lp[CS:],(len(idx),NC)).copy(); L0_s=np.broadcast_to(ls[CS:],(len(idx),NC)).copy(); L0_r=np.broadcast_to(lr[CS:],(len(idx),NC)).copy()
r=np.load(OUT+'p1_horizon_result.npz'); LC=r['lowC']

print('[2] 求自研扰动',flush=True)
A,GsT,cn,_,_,_=build_operator(35.0,-1.0,0)
mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)
P0_p=mm[0][CS:,:].T; P0_s=mm[1][CS:,:].T; P0_r=mm[2][CS:,:].T

def qc(Lp,Ls,Lr,Pp,Ps,Pr,tag):
    zp=np.exp(np.clip(Lp+Pp,-20,20)).astype(np.float32)
    zs=np.exp(np.clip(Ls+Ps,-20,20)).astype(np.float32)
    rho=np.exp(np.clip(Lr+Pr,-20,20)).astype(np.float32)
    m=f3.compare(zp,zs,rho,jpo,jso,jro)
    print('%-9s Zp corr %+.4f hp %+.4f nd %+.4f | Zs corr %+.4f'%(
        tag,m['zp']['corr'],m['zp']['corr_hp'],m['zp']['corr_ndiff'],m['zs']['corr']),flush=True)
    return dict(corr=float(m['zp']['corr']),hp=float(m['zp']['corr_hp']),
                nd=float(m['zp']['corr_ndiff']),zs_corr=float(m['zs']['corr']))

print('[3] Oracle 分解(修复)',flush=True)
res={}
res['L0P0']=qc(L0_p,L0_s,L0_r,P0_p,P0_s,P0_r,'L0+P0')
res['LJP0']=qc(LJ_p,LJ_s,LJ_r,P0_p,P0_s,P0_r,'LJ+P0')
res['L0PJ']=qc(L0_p,L0_s,L0_r,PJ_p,PJ_s,PJ_r,'L0+PJ')
res['LCP0']=qc(LC[:,:,0],LC[:,:,1],LC[:,:,2],P0_p,P0_s,P0_r,'LC+P0')
res['LCPJ']=qc(LC[:,:,0],LC[:,:,1],LC[:,:,2],PJ_p,PJ_s,PJ_r,'LC+PJ')
res['LJPJ']=qc(LJ_p,LJ_s,LJ_r,PJ_p,PJ_s,PJ_r,'LJ+PJ')

print('\n[4] 分量健康度',flush=True)
print('LJ_p mean %.3f std %.4f (目标~15.4/~0.1)'%(np.mean(LJ_p),np.std(LJ_p)))
print('PJ_p mean %.4f std %.4f (目标~0/~0.3)'%(np.mean(PJ_p[valid]),np.std(PJ_p[valid])))
json.dump(res,open(OUT+'p1_oracle_fixed.json','w'),indent=2)
