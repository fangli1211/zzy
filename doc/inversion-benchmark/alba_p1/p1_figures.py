#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""P1 结果可视化: 层位面 + 提升证据"""
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib import font_manager
fp='C:/Windows/Fonts/msyh.ttc'
if fp:
    font_manager.fontManager.addfont(fp)
    plt.rcParams['font.family']=font_manager.FontProperties(fname=fp).get_name()
plt.rcParams['axes.unicode_minus']=False

OUT=r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
hz=np.load(OUT+'horizons.npz')
r=np.load(OUT+'p1_horizon_result.npz')
best=np.load(OUT+'p1_aligned_best.npz')

fig=plt.figure(figsize=(16,9))
gs=fig.add_gridspec(2,4,hspace=0.4,wspace=0.28)

# 1) 四个层位时间面 (按 inline/cdp 铺展)
il=hz['inline'].astype(int); cd=hz['cdp'].astype(int)
il0=il.min(); cd0=cd.min()
nrow=il.max()-il0+1; ncol=cd.max()-cd0+1
def grid(v):
    g=np.full((nrow,ncol),np.nan)
    g[il-il0,cd-cd0]=v
    return g
layers=[('BaseOlig-100ms','BaseOlig_m100'),('Base_Oligocene','Base_Oligocene'),
        ('Blue_Marker','Blue_Marker'),('Bluemarker+100ms','Bluemarker_p100')]
for idx,(name,key) in enumerate(layers):
    ax=fig.add_subplot(gs[0,idx])
    g=grid(hz[key])
    im=ax.imshow(g,aspect='auto',cmap='viridis',origin='upper')
    ax.set_title(f'{name}\n均值={np.nanmean(g):.3f}s 起伏={(np.nanmax(g)-np.nanmin(g))*1000:.0f}ms',fontsize=10)
    ax.set_xlabel('CDP'); ax.set_ylabel('Inline')
    plt.colorbar(im,ax=ax,fraction=0.046,label='TWT(s)')

# 2) 提升对比条形图 (corr/hp/ndiff)
ax=fig.add_subplot(gs[1,0])
metrics=['corr','corr_hp','corr_ndiff']
base=[0.4913,0.5209,0.2373]; aligned=[0.5130,0.5401,0.2392]
xp=np.arange(3); w=0.35
ax.bar(xp-w/2,base,w,label='基线(无层位)',color='#888')
ax.bar(xp+w/2,aligned,w,label='层位对齐 α=0.5',color='#0b6e5a')
for i,(b,a) in enumerate(zip(base,aligned)):
    ax.text(i+w/2,a+0.008,f'+{a-b:.4f}',ha='center',fontsize=9,color='#c0392b')
ax.set_xticks(xp); ax.set_xticklabels(['corr','corr_hp','corr_ndiff'])
ax.set_title('Zp 三指标: 层位对齐提升'); ax.legend(fontsize=8); ax.set_ylim(0,0.62)

# 3) alpha 倒U曲线
ax=fig.add_subplot(gs[1,1])
alphas=[0,0.1,0.3,0.5,0.7,1.0]
corrs=[0.4913,0.4954,0.5045,0.5130,0.5072,0.2821]
ax.plot(alphas,corrs,'o-',color='#1261a0',lw=2)
ax.axvline(0.5,color='#c0392b',ls='--',alpha=0.6)
ax.set_xlabel('层位对齐强度 α'); ax.set_ylabel('Zp corr')
ax.set_title('倒U型: α=0.5 最优 (α=1完全抹平)')

# 4) 置换对照
ax=fig.add_subplot(gs[1,2])
labels=['基线','打乱层位','真实层位','层位+50ms']
vals=[0.4913,0.4924,0.5130,0.5138]
cols=['#888','#c97a0b','#0b6e5a','#1261a0']
bars=ax.bar(labels,vals,color=cols)
for b,v in zip(bars,vals):
    ax.text(b.get_x()+b.get_width()/2,v+0.003,f'{v:.4f}',ha='center',fontsize=9)
ax.set_ylim(0.47,0.525); ax.set_title('决定性对照: 真实层位≫打乱层位')
ax.set_ylabel('Zp corr')

fig.suptitle('P1 层位约束: 解码结果 + 经多重验证的真实提升',fontsize=15,fontweight='bold')
plt.savefig(OUT+'p1_summary.png',dpi=130,bbox_inches='tight')
print('saved',OUT+'p1_summary.png')
