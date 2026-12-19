#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""补一张量级对比柱状图 + Vp/Vs 差异剖面图。"""
import json, numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

OUT = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare'
ROOT = OUT + '/ui_compare'
m = json.load(open(OUT + '/ui_compare_metrics.json', encoding='utf-8'))

# 量级对比柱状图（A vs B，双对数）
props = ['zp','zs','rho','vpvs']
a = [m['props'][p]['a_mean'] for p in props]
b = [m['props'][p]['b_mean'] for p in props]
x = np.arange(len(props)); w = 0.35
fig, ax = plt.subplots(figsize=(9,4.6))
ax.bar(x-w/2, a, w, label='A 层位对齐关', color='#d62728')
ax.bar(x+w/2, b, w, label='B 层位对齐开', color='#1f77b4')
ax.set_yscale('log')
ax.set_xticks(x); ax.set_xticklabels([p.upper() for p in props])
ax.set_ylabel('有效样点均值（对数轴）')
ax.set_title('同一数据 UI 两版结果量级对比（关 vs 开）')
ax.legend()
for i,(ai,bi) in enumerate(zip(a,b)):
    ax.text(i-w/2, ai, '%.3g'%ai, ha='center', va='bottom', fontsize=8)
    ax.text(i+w/2, bi, '%.3g'%bi, ha='center', va='bottom', fontsize=8)
fig.tight_layout(); fig.savefig(OUT+'/ui_compare_magnitude.png', dpi=110); plt.close(fig)
print('saved ui_compare_magnitude.png')

# Vp/Vs 差异剖面
def load(tag, prop, ntr, nz):
    p = ROOT+'/'+tag+'/dump/'+prop+'.bin'
    return np.fromfile(p, dtype='<f4').reshape(nz,ntr)
ntr=m['grid']['ntr']; nz=m['grid']['nz']
va=load('A_off','vpvs',ntr,nz); vb=load('B_on','vpvs',ntr,nz)
fig, axes=plt.subplots(1,3,figsize=(16,6),sharey=True)
lim0=(np.percentile(va[np.isfinite(va)&(va>0)],5), np.percentile(va[np.isfinite(va)&(va>0)],95))
axes[0].imshow(va,aspect='auto',cmap='viridis',vmin=lim0[0],vmax=lim0[1]); axes[0].set_title('A off (Vp/Vs)  均值=%.1f'%m['props']['vpvs']['a_mean'])
axes[1].imshow(vb,aspect='auto',cmap='viridis',vmin=lim0[0],vmax=lim0[1]); axes[1].set_title('B on (Vp/Vs)  均值=%.1f'%m['props']['vpvs']['b_mean'])
d=vb-va; lim=np.percentile(np.abs(d[np.isfinite(d)]),95)
axes[2].imshow(d,aspect='auto',cmap='RdBu_r',vmin=-lim,vmax=lim); axes[2].set_title('B - A (diff)')
for ax in axes: ax.set_xlabel('trace'); ax.set_ylabel('sample')
fig.colorbar(axes[0].images[0],ax=axes[0],fraction=0.046)
fig.colorbar(axes[2].images[0],ax=axes[2],fraction=0.046)
fig.tight_layout(); fig.savefig(OUT+'/ui_compare_vpvs.png',dpi=110); plt.close(fig)
print('saved ui_compare_vpvs.png')
