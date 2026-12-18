# -*- coding: utf-8 -*-
"""
P4 留一法盲检：W5 被排除在低频模型外，用它自己的时间域 AI 真值盲测反演体。
对比 P2(bug版) 与 P4(修复版) 的 W5 盲检相关/RMSE。
"""
import numpy as np
from pathlib import Path
ROOT = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
NINL,NCRL,NZ=166,265,1001; IL0,CR0=2171,6005; T0,DT=0.5,0.002; FT2M=3.28084
WELLS={'1':(2244,6187,964157,8339,972498),'2':(2216,6156,1082037,8330,1090369),
       '3':(2261,6101,144139,6527,150668),'4':(2280,6190,132803,6241,139046),
       '5':(2266,6147,132242,6685,138929)}
zt_ms=(T0+np.arange(NZ)*DT)*1000.0

def truth(num,idx,n,tg):
    fl=np.frombuffer((WLLDIR/('OCS-G_05825_%s.wll'%num)).read_bytes(),dtype='>f4',count=(WLLDIR/('OCS-G_05825_%s.wll'%num)).stat().st_size//4)
    ai=fl[idx:idx+n].astype(np.float64)*FT2M; tf=fl[tg:tg+n].astype(np.float64)
    twt=np.arange(tf[0],tf[-1],2.0); return twt,np.interp(twt,tf,ai)

def corr_rmse(pred,twt,ai,shifts):
    best=None
    for sh in shifts:
        pv=np.interp(twt+sh,zt_ms,pred); ok=np.isfinite(pv)&np.isfinite(ai)&(ai>0)
        if ok.sum()<30: continue
        c=np.corrcoef(ai[ok],pv[ok])[0,1]; rm=np.sqrt(np.mean((pv[ok]-ai[ok])**2))/ai[ok].mean()*100
        if best is None or c>best[0]: best=(c,rm,sh)
    return best

vols={'P2_bug':ROOT/'inversion_compare/amberjack_W1_P2timeai/inv_ai.f32',
      'P4_fix':ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5/inv_ai.f32'}
V={k:np.fromfile(str(p),dtype='<f4').reshape((NINL,NCRL,NZ)) for k,p in vols.items()}
sh0=[0]; shS=np.arange(-250,250.1,2)
print('井  版本     零时移corr/rmse     最佳corr/rmse@shift')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; twt,ai=truth(num,idx,n,tg)
    for tag,vol in V.items():
        pred=vol[il-IL0,cr-CR0,:].astype(np.float64)
        r0=corr_rmse(pred,twt,ai,sh0); rb=corr_rmse(pred,twt,ai,shS)
        role='注入' if num=='1' else ('盲检' if num=='5' else 'LF内')
        print(' W%s %-7s %s  %.3f/%.1f%%  ->  %.3f/%.1f%% @%+.0fms' %
              (num,tag,role,r0[0],r0[1],rb[0],rb[1],rb[2]))
