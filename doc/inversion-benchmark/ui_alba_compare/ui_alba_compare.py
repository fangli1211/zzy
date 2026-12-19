#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""UI 真跑 Alba 的结果体 vs Jason 成果体——严格 QC 对比。
   道对齐：UI 导出的道序 t 即 near SEG-Y 道序号；Jason idx 指向 near 道序号。
   时窗对齐：UI k=3..150 (1.612..2.2s) 对应 Jason j=0..147。
"""
import os, sys, json
import numpy as np

sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare')
import full3d_alba_inversion as f3

BASE = r'E:/AI/workbuddy/2026-12-16-10-31-36/m0_alba_mods/'
RES  = BASE + 'jason_results/'
UI   = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/ui_alba/dump'
OUT  = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare'
NC   = f3.NCMP      # 148
CS   = f3.CMP_START # 3


def corr(a, b, hp=False, ndiff=False):
    m = np.isfinite(a)&np.isfinite(b)&(a>0)&(b>0)
    if m.sum()<50: return float('nan')
    x,y = np.log(a[m]), np.log(b[m])
    if ndiff:
        x = x[1:]-x[:-1] if x.ndim==1 else np.diff(x,axis=0).ravel()
        y = y[1:]-y[:-1] if y.ndim==1 else np.diff(y,axis=0).ravel()
    if hp:
        # 去空间均值 + 去时间均值（高通近似）
        A=np.full_like(a,np.nan); A[m]=x
        B=np.full_like(b,np.nan); B[m]=y
        x = np.log(a)-np.nanmean(np.where(m,np.log(a),np.nan),axis=0)
        y = np.log(b)-np.nanmean(np.where(m,np.log(b),np.nan),axis=0)
        xx=x[m]-np.nanmean(np.where(m,x,np.nan),axis=1)[:,None]*0  # 简化
        return float(np.corrcoef(x[m],y[m])[0,1])
    return float(np.corrcoef(x,y)[0,1])


def strict_compare(selfv, jasv):
    """沿用 full3d 的 compare 口径，确保与基线可比。"""
    return f3.compare(selfv['Zp'], selfv['Zs'], selfv['Rho'],
                      jasv['Zp'], jasv['Zs'], jasv['Rho'],
                      selfv.get('off'), jasv.get('off'))


def main():
    # UI 结果
    meta = {}
    for line in open(UI+'/meta.txt',encoding='utf-8',errors='replace').read().split('---REPORT---')[0].splitlines():
        if '=' in line:
            k,v=line.split('=',1); meta[k]=v.strip()
    ntr = int(meta['ntr']); nz=int(meta['nz'])
    print('UI meta: ntr=%d nz=%d align=%s done=%s' %
          (ntr,nz,meta.get('horizon_align'),meta.get('ntr_done')))

    def load(name):
        a=np.fromfile(UI+'/'+name+'.bin',dtype='<f4')
        return a.reshape(ntr,nz)   # [道][样点]

    uzp,uzs,urho = load('zp'),load('zs'),load('rho')

    # Jason 成果体 + 道映射
    jzp=f3.read_segy(RES+'inverted_impedance.sgy',152)
    jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
    jrho=f3.read_segy(RES+'inverted_density.sgy',152)
    near=f3.read_segy(BASE+'seismic_near.sgy',f3.NS)
    key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
    idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
    # 只保留落在 UI 道范围内的 Jason 道
    keep = idx < ntr
    idxk = idx[keep]
    jzp_d = jzp['data'][keep,:NC]
    jzs_d = jzs['data'][keep,:NC]
    jrho_d= jrho['data'][keep,:NC]
    # UI 对应道，时窗 k=CS..CS+NC=3..151
    uzp_d = uzp[idxk, CS:CS+NC]
    uzs_d = uzs[idxk, CS:CS+NC]
    urho_d= urho[idxk, CS:CS+NC]
    print('matched traces:',len(idxk),'/',len(idx))

    # 严格 QC（用 full3d.compare，先 masks 由函数内部处理）
    selfv=dict(Zp=uzp_d,Zs=uzs_d,Rho=urho_d)
    jasv=dict(Zp=jzp_d,Zs=jzs_d,Rho=jrho_d)
    m = f3.compare(uzp_d,uzs_d,urho_d, jzp_d,jzs_d,jrho_d)

    report=dict(
        source='OpendTect UI 现场反演（SEG-Y 直读 Alba near/far）',
        compare_to='Jason Workbench 10.0.2 RockTrace CSSI 真实导出成果体',
        ntr_ui=ntr, ntr_jason=len(idx), ntr_matched=len(idxk),
        window='%d-%dms (%d samples)'%(round((f3.T0+CS*f3.DT)*1000),
                                       round((f3.T0+(CS+NC)*f3.DT)*1000),NC),
        horizon_align=meta.get('horizon_align'),
        metrics={k:m[k] for k in ('zp','zs','rho')},
    )
    json.dump(report, open(OUT+'/ui_alba_compare_metrics.json','w'),
              indent=2, ensure_ascii=False)

    print('\n'+'='*92)
    print('%-6s %10s %10s %10s %12s %12s %10s' %
          ('参数','corr','corr_hp','corr_ndiff','UI均值','Jason均值','UI/Jason'))
    print('-'*92)
    for k in ['zp','zs','rho']:
        a=m[k]
        print('%-6s %+10.4f %+10.4f %+10.4f %12.4g %12.4g %10.3f' %
              (k.upper(),a['corr'],a['corr_hp'],a['corr_ndiff'],
               a['mean_self'],a['mean_jason'],a['median_ratio']))
    print('='*92)
    print('saved ui_alba_compare_metrics.json')

    # 剖面图
    try:
        import matplotlib; matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        from matplotlib import font_manager
        fp=r'C:/Windows/Fonts/msyh.ttc'
        if os.path.exists(fp): font_manager.fontManager.addfont(fp)
        zh=font_manager.FontProperties(fname=fp)
        plt.rcParams['font.family']=zh.get_name(); plt.rcParams['axes.unicode_minus']=False
        it=NC//2
        fig,axes=plt.subplots(3,3,figsize=(16,12),dpi=120)
        for r,key in enumerate(['Zp','Zs','Rho']):
            a=selfv[key]; b=jasv[key]
            ok=np.isfinite(a[:,it])&np.isfinite(b[:,it])&(a[:,it]>0)&(b[:,it]>0)
            la,lb=np.log(a[ok,it]),np.log(b[ok,it])
            vmin,vmax=np.percentile(np.concatenate([la,lb]),[2,98])
            diff=la-lb; lim=np.percentile(np.abs(diff),98)
            xx=np.arange(len(a))[ok]
            axes[r,0].scatter(xx,la,c=la,s=1.2,cmap='turbo',vmin=vmin,vmax=vmax)
            axes[r,1].scatter(xx,lb,c=lb,s=1.2,cmap='turbo',vmin=vmin,vmax=vmax)
            axes[r,2].scatter(xx,diff,c=diff,s=1.2,cmap='seismic',vmin=-lim,vmax=lim)
            axes[r,0].set_ylabel(key,fontsize=12,fontweight='bold')
            axes[r,0].set_title('UI 现场反演 %s'%key)
            axes[r,1].set_title('Jason Workbench %s'%key)
            mm=m[key.lower()]
            axes[r,2].set_title('log(UI/Jason) ndiff=%+.3f'%mm['corr_ndiff'])
        fig.suptitle('Alba_ava：OpendTect UI 真跑 vs Jason（同一时间切片）',fontsize=15,fontweight='bold')
        plt.tight_layout(); fig.savefig(OUT+'/ui_alba_compare_slices.png',bbox_inches='tight')
        plt.close(fig); print('saved ui_alba_compare_slices.png')
    except Exception as e:
        print('plot skipped',e)

if __name__=='__main__':
    main()
