#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""决定性验证: 层位对齐提升是真信号还是伪影?
对照: 用 (a)真实层位 (b)打乱层位(沿道随机置换) (c) 平移层位 做同样对齐平滑
若真实层位明显优于打乱层位 => 提升来自层位构造信息(真信号)
若打乱层位也能提升 => 只是平滑伪影(与层位无关)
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
A,GsT,cn,_,_,_=build_operator(35.0,-1.0,0)
mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)
hz=np.load(OUT+'horizons.npz')

def align_and_qc(top,bot,alpha=0.5,tag=''):
    TAU=np.linspace(0,1,80)
    aligned=np.zeros_like(mm)
    for p in range(3):
        tc=np.zeros((len(idx),len(TAU)))
        for i in range(len(idx)):
            tt=top[i]+TAU*(bot[i]-top[i])
            tc[i]=np.interp(tt,tgrid,mm[p][:,i])
        avg=tc.mean(axis=0)
        for i in range(len(idx)):
            tau_i=np.clip((tgrid-top[i])/(bot[i]-top[i]+1e-9),0,1)
            aligned[p][:,i]=np.interp(tau_i,TAU,avg)
    mnew=(1-alpha)*mm+alpha*aligned
    zp=np.exp((lp[:,None]+mnew[0])[CS:,:]).T.astype(np.float32)
    zs=np.exp((ls[:,None]+mnew[1])[CS:,:]).T.astype(np.float32)
    rho=np.exp((lr[:,None]+mnew[2])[CS:,:]).T.astype(np.float32)
    m=f3.compare(zp,zs,rho,jpo,jso,jro)
    print('%-24s Zp corr %+.4f hp %+.4f nd %+.4f'%(
        tag,m['zp']['corr'],m['zp']['corr_hp'],m['zp']['corr_ndiff']),flush=True)
    return dict(zp=m['zp']['corr'],hp=m['zp']['corr_hp'],nd=m['zp']['corr_ndiff'])

print('=== 对照实验 (alpha=0.5) ===',flush=True)
res={}
top=hz['BaseOlig_m100'][idx]; bot=hz['Bluemarker_p100'][idx]
# 基线(无对齐)
zp0=np.exp((lp[:,None]+mm[0])[CS:,:]).T.astype(np.float32)
zs0=np.exp((ls[:,None]+mm[1])[CS:,:]).T.astype(np.float32)
rho0=np.exp((lr[:,None]+mm[2])[CS:,:]).T.astype(np.float32)
m0=f3.compare(zp0,zs0,rho0,jpo,jso,jro)
print('%-24s Zp corr %+.4f hp %+.4f nd %+.4f'%('基线(无对齐)',m0['zp']['corr'],m0['zp']['corr_hp'],m0['zp']['corr_ndiff']),flush=True)
res['baseline']=dict(zp=m0['zp']['corr'],hp=m0['zp']['corr_hp'],nd=m0['zp']['corr_ndiff'])

res['real']=align_and_qc(top,bot,0.5,'真实层位')
rng=np.random.default_rng(42)
# 打乱层位: 随机置换道的层位时间(破坏构造对应关系)
for k in range(3):
    perm=rng.permutation(len(idx))
    res['perm%d'%k]=align_and_qc(top[perm],bot[perm],0.5,'打乱层位#%d'%k)
# 平移层位: 整体加常数(保留形状, 破坏绝对时间对应)
res['shift']=align_and_qc(top+0.05,bot+0.05,0.5,'层位+50ms')

json.dump(res,open(OUT+'p1_perm_test.json','w'),indent=2)
print('\n判据: 真实层位提升明显>打乱层位 => 层位构造信息是真信号')
