#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""决定性验证: Jason 成果体低频是否跟随层位起伏?
方法: 对每道在层位窗口内取 logZp, 分别按 (a)绝对时间 (b)层位归一化τ 参数化,
      比较道间曲线一致性。τ 域更一致 => 层位是正确的构造框架 => P1 值得做。
"""
import struct, sys
import numpy as np
sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import full3d_alba_inversion as f3

BASE = r'E:/AI/workbuddy/2026-12-16-10-31-36/m0_alba_mods/'
RES  = BASE + 'jason_results/'
OUT  = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
NS=151; DT=0.004; CS=f3.CMP_START; NC=f3.NCMP

hz=np.load(OUT+'horizons.npz')
near=f3.read_segy(BASE+'seismic_near.sgy', NS)
jzp=f3.read_segy(RES+'inverted_impedance.sgy', 152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
# 每道的层位时间 (按 jzp 道序)
top=hz['BaseOlig_m100'][idx]      # T_top
bot=hz['Bluemarker_p100'][idx]    # T_base
print("jzp traces:",len(idx)," layer top range %.3f~%.3f bot %.3f~%.3f"%
      (top.min(),top.max(),bot.min(),bot.max()))

# Jason logZp 低频 (3Hz) 在 1.6~2.2s tgrid
tgrid=f3.T0+np.arange(NS)*DT
jz_low=f3.smooth_2d(np.log(np.clip(jzp['data'][:,:NS],1e3,None)), 3.0, DT)  # (ntr,NS)

# 参数化到 τ∈[0,1] (层位窗口内). τ=(t-top)/(bot-top)
TAU=np.linspace(0,1,60)
ntr=len(idx)
tau_curves=np.full((ntr,len(TAU)),np.nan)
for i in range(ntr):
    tt=top[i]+TAU*(bot[i]-top[i])
    tau_curves[i]=np.interp(tt,tgrid,jz_low[i])

# 对照: 绝对时间参数化, 在同样的平均层位窗口
t_abs=np.linspace(np.mean(top),np.mean(bot),60)
abs_curves=np.vstack([np.interp(t_abs,tgrid,jz_low[i]) for i in range(ntr)])

# 道间一致性: 每条曲线减去自身均值后, 全体曲线的"形状方差"
# 思路: 若层位对齐正确, 各道在 τ 域的形状应更相似 -> PCA 第一主成分解释率更高
def pca1_explain(M):
    Mc=M-np.nanmean(M,axis=1,keepdims=True)
    Mc=np.nan_to_num(Mc)
    # 协方差 (samples x samples) 太大, 用 SVD on centered traces
    U,S,Vt=np.linalg.svd(Mc,full_matrices=False)
    return S[0]**2/np.sum(S**2), S[:5]

e_abs,s_abs=pca1_explain(abs_curves)
e_tau,s_tau=pca1_explain(tau_curves)
print("\n=== 道间曲线一致性 (PCA PC1解释率, 越高=越一致) ===")
print(f"绝对时间参数化: PC1={e_abs*100:.1f}%")
print(f"层位τ参数化:    PC1={e_tau*100:.1f}%")
print(f"  -> {'层位对齐显著更一致 ✓ 构造框架正确' if e_tau>e_abs else '层位对齐未改善'} (Δ={(e_tau-e_abs)*100:+.1f}%)")

# 另一种更直观: 每道曲线与"全体平均曲线"的相关
def mean_corr(M):
    Mc=M-np.nanmean(M,axis=1,keepdims=True)
    avg=np.nanmean(Mc,axis=0)
    cs=[]
    for i in range(len(M)):
        a=np.nan_to_num(Mc[i]); b=avg
        da=np.linalg.norm(a); db=np.linalg.norm(b)
        if da>0 and db>0: cs.append(a@b/(da*db))
    return np.mean(cs)
ca=mean_corr(abs_curves); ct=mean_corr(tau_curves)
print(f"\n与平均曲线相关: 绝对时间 {ca:.3f}  层位τ {ct:.3f}  (Δ={ct-ca:+.3f})")

# 关键: 层位起伏是否真的对应阻抗构造? 检查 top/bot 与 Jason 阻抗值的相关
# 在固定层位 τ=0.5 处, Jason 阻抗值 vs 该道层位时间
mid_val=np.array([np.interp(0.5*(top[i]+bot[i]),tgrid,jz_low[i]) for i in range(ntr)])
print(f"\n层位中点时间 vs Jason logZp(中点) 相关: {np.corrcoef(0.5*(top+bot),mid_val)[0,1]:+.3f}")

import json
json.dump(dict(pc1_abs=float(e_abs),pc1_tau=float(e_tau),
               meancorr_abs=float(ca),meancorr_tau=float(ct),
               layer_top_span=float(np.ptp(top)),layer_bot_span=float(np.ptp(bot))),
          open(OUT+'p1_validate.json','w'),indent=2)
