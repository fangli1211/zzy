# -*- coding: utf-8 -*-
"""
P5 低通扫描：把反演体 AI 做不同截止频率低通，看与真值相关的变化。
若低通后相关明显上升 -> 反演高频有害(过冲),应增强压制 -> 算法侧可调。
若低通不改善 -> 相位/时深问题,非幅值问题。
"""
import numpy as np
from pathlib import Path
ROOT=Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR=Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
            r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
NINL,NCRL,NZ=166,265,1001; IL0,CR0=2171,6005; T0,DT=0.5,0.002; FT2M=3.28084
WELLS={'1':(2244,6187,964157,8339,972498),'2':(2216,6156,1082037,8330,1090369),
       '3':(2261,6101,144139,6527,150668),'4':(2280,6190,132803,6241,139046),
       '5':(2266,6147,132242,6685,138929)}
zt_ms=(T0+np.arange(NZ)*DT)*1000.0
ai_inv=np.fromfile(str(ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5/inv_ai.f32'),
                   dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)

def truth(num,idx,n,tg):
    p=WLLDIR/('OCS-G_05825_%s.wll'%num); fl=np.frombuffer(p.read_bytes(),dtype='>f4',count=p.stat().st_size//4)
    a=fl[idx:idx+n].astype(np.float64)*FT2M; tf=fl[tg:tg+n].astype(np.float64)
    return tf,a

def lowpass(x,cut):
    n=len(x); f=np.fft.rfftfreq(n,DT); X=np.fft.rfft(x); Y=np.zeros_like(X); Y[f<=cut]=X[f<=cut]
    return np.fft.irfft(Y,n)

cuts=[4,6,8,10,12,16,20,30,50,100]
print('井   真值窗口corr(零时移) | 低通后相关(截止Hz): '+' '.join('%d'%c for c in cuts))
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1]); zt=zt_ms[m]
    truth_z=np.interp(zt,tf,a)
    pred=ai_inv[i,c,:]
    row=[]
    for cut in cuts:
        pf=lowpass(pred,cut); pv=np.interp(zt,zt_ms,pf)
        row.append(np.corrcoef(truth_z,pv)[0,1])
    base=row[-1]  # 100Hz≈原始
    print(' W%s  %.3f  '%(num,base)+' '.join('%5.3f'%v for v in row))
print('\n注：低通作用在整条反演道(1001点)后再截取井窗口，避免边界效应')
