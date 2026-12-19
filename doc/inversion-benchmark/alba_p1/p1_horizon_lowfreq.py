#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""P1 核心实验: 层位拉齐构造低频模型 vs 恒定 / IDW 空间插值

三种低频模型, 同一算子/子波/扰动求解, 只换低频, 严格 QC 公平对照:
  A) 恒定三井平均低频 (基线, 已知 Zp corr 0.4913)
  B) 三井 IDW 时间插值 (P0, 已知 0.5020)
  C) 层位拉齐构造低频 (P1): 井曲线按 τ 域平均, 再用每道层位时间映射回绝对时间

构造低频的关键: 层位面有 178~276ms 横向起伏, 沿层位铺展标准曲线 -> 低频随构造起伏
独立重建: 只用 .hor 层位时间 + 井曲线, 不用 Jason 成果体做任何输入
"""
import json, sys
import numpy as np
sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/')
sys.path.insert(0, r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/')
import well_inv_alba as w
import full3d_alba_inversion as f3
import full3d_spatial_inv as sp
from reinv_new_wavelet import build_operator

BASE=f3.BASE; RES=f3.RES_DIR; OUT=r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
NS=f3.NS; DT=f3.DT; CS=f3.CMP_START; NC=f3.NCMP
WELLS=['16_26-5','26-15','26-23']
TRACE={'16_26-5':14287,'26-15':26045,'26-23':6737}
tgrid=f3.T0+np.arange(NS)*DT

def build_horizon_lowmodel(hz, idx, nearxy):
    """层位拉齐构造低频模型.
    返回 lowC (ntr, NC, 3) log低频: 每道每样点每参数.
    步骤:
      1) 每井曲线 -> τ域 (τ=0 BaseOlig-100ms, τ=1 Bluemarker+100ms), 3参数
      2) τ域三井平均 -> 标准曲线 std(τ,3)
      3) 每道的层位时间 [top_i, bot_i] -> 把 std(τ) 映射回该道绝对时间
    """
    TAU=np.linspace(0,1,80)
    curves_p=[]  # (nw, len(TAU), 3)
    tfull=1.3+np.arange(301)*DT
    for nm in WELLS:
        wl=w.read_well(BASE+'alba_well_%s_jgw.dat'%nm)
        wv,_=w.well_at_time(wl, tfull)
        j=TRACE[nm]
        t1=float(hz['BaseOlig_m100'][j]); t2=float(hz['Bluemarker_p100'][j])
        tjm=t1+TAU*(t2-t1)
        cs=[]
        for key,hzcut in [('zp',3.0),('zs',3.0),('rho',3.0)]:
            lp=w.smooth_gauss(np.log(np.clip(wv[key],1e-6,None)), hzcut, DT)
            cs.append(np.interp(tjm, tfull, lp))
        curves_p.append(np.stack(cs,axis=1))  # (len(TAU),3)
    curves_p=np.asarray(curves_p)  # (nw,len(TAU),3)
    std_tau=curves_p.mean(axis=0)  # (len(TAU),3) 标准层位曲线

    # 每道层位时间
    top=hz['BaseOlig_m100'][idx]; bot=hz['Bluemarker_p100'][idx]
    ntr=len(idx)
    lowC=np.empty((ntr,NC,3),dtype=np.float32)
    win=tgrid[CS:]  # NC 个样点
    for p in range(3):
        # 对每道: τ_i(t)=(t-top_i)/(bot_i-top_i), 在[0,1]内插值 std_tau[:,p]
        for i in range(ntr):
            tau_i=(win-top[i])/(bot[i]-top[i]+1e-9)
            tau_i=np.clip(tau_i,0,1)
            lowC[i,:,p]=np.interp(tau_i, TAU, std_tau[:,p])
    return lowC, std_tau, (top,bot)

def main():
    print('[1] 读数据 ...',flush=True)
    near=f3.read_segy(BASE+'seismic_near.sgy',NS)
    far=f3.read_segy(BASE+'seismic_far.sgy',NS)
    jzp=f3.read_segy(RES+'inverted_impedance.sgy',152)
    jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
    jrho=f3.read_segy(RES+'inverted_density.sgy',152)
    key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
    idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
    nbr,dh,_,_=sp.build_adjacency(jzp['x'],jzp['y'])
    d=np.vstack([near['data'][idx,:].T,far['data'][idx,:].T]).astype(np.float32)
    jp=jzp['data'][:,:NC]; js=jzs['data'][:,:NC]; jr=jrho['data'][:,:NC]

    print('[2] 三种低频模型 ...',flush=True)
    # A 恒定
    lowp,lows,lowr=f3.build_low_model(tgrid)
    lowA=np.stack([lowp[CS:],lows[CS:],lowr[CS:]],axis=1)  # (NC,3) 恒定
    # B IDW
    hz=np.load(OUT+'horizons.npz')
    import p0_lowfreq_test as p0
    curves, xy=p0.well_lowcurves()
    lowB=p0.idw_lowmodel(curves,xy,jzp['x'],jzp['y'])  # (ntr,NC,3)
    # C 层位拉齐
    lowC,std_tau,layer=build_horizon_lowmodel(hz,idx,near)
    print('    A恒定 logZp时间跨度 %.4f'%np.ptp(lowA[:,0]))
    print('    B-IDW 道均logZp横向跨度 %.4f'%np.ptp(lowB[:,:,0].mean(axis=1)))
    print('    C-层位 道均logZp横向跨度 %.4f  (层位top跨度 %.3fs)'%(np.ptp(lowC[:,:,0].mean(axis=1)),np.ptp(layer[0])))

    print('[3] 求扰动 (35Hz反相, mu=0, 同算子) ...',flush=True)
    A,GsT,cn,lp,ls,lr=build_operator(35.0,-1.0,0)
    mm=sp.solve_spatial(A,GsT,d,cn,nbr,dh,0.0,niter=10)  # (3,NS,ntr)
    pert=mm[:,CS:,:].transpose(2,1,0)  # (ntr,NC,3)

    print('[4] 三种低频 + 同扰动 -> QC ...',flush=True)
    metrics={}
    bodies={}
    for tag,low in [('A_const',lowA),('B_idw',lowB),('C_horizon',lowC)]:
        la=np.asarray(low)
        if la.ndim==2: la=la[None,:,:]  # 恒定 -> 广播 (1,NC,3)
        lpv=np.exp(la[:,:,0]+pert[:,:,0]).astype(np.float32)  # (ntr,NC)
        lsv=np.exp(la[:,:,1]+pert[:,:,1]).astype(np.float32)
        lrv=np.exp(la[:,:,2]+pert[:,:,2]).astype(np.float32)
        m=f3.compare(lpv,lsv,lrv,jp,js,jr)
        metrics[tag]=m
        bodies[tag]=(lpv,lsv,lrv)
        print('  %-10s Zp corr %+.4f hp %+.4f nd %+.4f | Zs nd %+.4f | ratio %.3f'%(
            tag,m['zp']['corr'],m['zp']['corr_hp'],m['zp']['corr_ndiff'],
            m['zs']['corr_ndiff'],m['zp']['median_ratio']),flush=True)

    np.savez(OUT+'p1_horizon_result.npz',
             x=jzp['x'],y=jzp['y'],
             zpC=bodies['C_horizon'][0],zsC=bodies['C_horizon'][1],rhoC=bodies['C_horizon'][2],
             lowC=lowC, lowA=lowA, lowB=lowB, std_tau=std_tau)
    json.dump(dict(metrics=metrics,
                   spans=dict(A=float(np.ptp(lowA[:,0])),
                              B=float(np.ptp(lowB[:,:,0].mean(axis=1))),
                              C=float(np.ptp(lowC[:,:,0].mean(axis=1)))),
                   layer_top_span=float(np.ptp(layer[0]))),
              open(OUT+'p1_horizon_metrics.json','w'),indent=2)

    print('\n'+'='*84)
    print('%-10s %-6s %10s %10s %10s %10s'%('模型','参数','corr','corr_hp','corr_ndiff','中值比'))
    print('-'*84)
    for k in ['zp','zs','rho']:
        for tag in ['A_const','B_idw','C_horizon']:
            m=metrics[tag][k]
            print('%-10s %-6s %+10.4f %+10.4f %+10.4f %10.3f'%(
                tag,k.upper(),m['corr'],m['corr_hp'],m['corr_ndiff'],m['median_ratio']))
        dnd=metrics['C_horizon'][k]['corr']-metrics['A_const'][k]['corr']
        print('  -> C vs A 的 corr 提升: %+.4f'%dnd)
    print('='*84)

if __name__=='__main__':
    main()
