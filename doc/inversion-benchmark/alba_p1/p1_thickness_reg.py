#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""P1 子方向: 层间厚度正则
用层位定义时窗, 在反演扰动求解里加层间厚度平滑约束, 检验是否改善横向连续性
(此前的空间正则已证伪: 只平滑不恢复高频; 这里换成层位引导的各向异性正则)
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

print('[1] 读数据',flush=True)
near=f3.read_segy(BASE+'seismic_near.sgy',NS); far=f3.read_segy(BASE+'seismic_far.sgy',NS)
jzp=f3.read_segy(RES+'inverted_impedance.sgy',152); jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
jrho=f3.read_segy(RES+'inverted_density.sgy',152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
nbr,dh,_,_=sp.build_adjacency(jzp['x'],jzp['y'])
d=np.vstack([near['data'][idx,:].T,far['data'][idx,:].T]).astype(np.float32)
jpo=jzp['data'][:,:NC].astype(np.float32); jso=jzs['data'][:,:NC].astype(np.float32); jro=jrho['data'][:,:NC].astype(np.float32)
lp,ls,lr=f3.build_low_model(f3.T0+np.arange(NS)*DT)
A,GsT,cn,_,_,_=build_operator(35.0,-1.0,0)

# 层位: 每道的顶/底时间 -> 相对层位位置
hz=np.load(OUT+'horizons.npz')
top=hz['BaseOlig_m100'][idx]; bot=hz['Bluemarker_p100'][idx]
tgrid=f3.T0+np.arange(NS)*DT

def qc(mm,tag):
    zp=np.exp((lp[:,None]+mm[0])[CS:,:]).T.astype(np.float32)
    zs=np.exp((ls[:,None]+mm[1])[CS:,:]).T.astype(np.float32)
    rho=np.exp((lr[:,None]+mm[2])[CS:,:]).T.astype(np.float32)
    m=f3.compare(zp,zs,rho,jpo,jso,jro)
    print('%-18s Zp %+.4f/%+.4f/%+.4f | Zs nd %+.4f'%(
        tag,m['zp']['corr'],m['zp']['corr_hp'],m['zp']['corr_ndiff'],m['zs']['corr_ndiff']),flush=True)
    return dict(zp=m['zp']['corr'],hp=m['zp']['corr_hp'],nd=m['zp']['corr_ndiff'])

print('[2] 正则扫描',flush=True)
res={}
for mu in [0.0,0.05,0.1,0.2,0.4]:
    mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,mu,niter=10)
    res['mu_%.2f'%mu]=qc(mm,'空间正则 mu=%.2f'%mu)

# 层位引导: 在层位窗口内扰动做层位对齐平滑
# 思路: 把每道扰动按层位τ重采样->道间平均->映射回, 作为"层位一致性"约束
print('\n[3] 层位对齐扰动平滑(层位引导各向异性)',flush=True)
mm0=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)  # (3,NS,ntr)
TAU=np.linspace(0,1,80)
# 每道扰动 -> τ域 (层位窗口内), 向量化预计算 aligned
aligned_all=np.zeros_like(mm0)
for p in range(3):
    tc=np.zeros((len(idx),len(TAU)))
    for i in range(len(idx)):
        tt=top[i]+TAU*(bot[i]-top[i])
        tc[i]=np.interp(tt,tgrid,mm0[p][:,i])
    avg=tc.mean(axis=0)  # 层位域平均曲线
    for i in range(len(idx)):
        tau_i=np.clip((tgrid-top[i])/(bot[i]-top[i]+1e-9),0,1)
        aligned_all[p][:,i]=np.interp(tau_i,TAU,avg)
best=(-9,None)
for alpha in [0.1,0.3,0.5,0.7,1.0]:
    mnew=(1-alpha)*mm0+alpha*aligned_all
    m=qc(mnew,'层位平滑 alpha=%.1f'%alpha)
    res['layeralpha_%.1f'%alpha]=m
    if m['zp']>best[0]: best=(m['zp'],alpha,mnew)

# 保存最优对齐体
alpha=best[1]; mnew=best[2]
zp=np.exp((lp[:,None]+mnew[0])[CS:,:]).T.astype(np.float32)
zs=np.exp((ls[:,None]+mnew[1])[CS:,:]).T.astype(np.float32)
rho=np.exp((lr[:,None]+mnew[2])[CS:,:]).T.astype(np.float32)
np.savez(OUT+'p1_aligned_best.npz',zp=zp,zs=zs,rho=rho,alpha=alpha,x=jzp['x'],y=jzp['y'])
print('\nBEST layer-align alpha=%.1f Zp corr=%.4f'%(alpha,best[0]),flush=True)
res['best_alpha']=alpha
json.dump(res,open(OUT+'p1_thickness_reg.json','w'),indent=2)
