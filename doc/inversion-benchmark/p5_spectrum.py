# -*- coding: utf-8 -*-
"""
P5 频谱诊断：真实AI、反演AI、地震道三者的振幅谱对比。
回答：带限相关低，是某频段能量缺失，还是相位错配？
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
base=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
syn=np.fromfile(str(base/'inv_synthetic.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
res=np.fromfile(str(base/'inv_residual.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
ai_inv=np.fromfile(str(base/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
d=syn+res

def truth(num,idx,n,tg):
    p=WLLDIR/('OCS-G_05825_%s.wll'%num); fl=np.frombuffer(p.read_bytes(),dtype='>f4',count=p.stat().st_size//4)
    a=fl[idx:idx+n].astype(np.float64)*FT2M; tf=fl[tg:tg+n].astype(np.float64)
    return tf,a

def refl_spectrum(ai_z):
    l=np.log(ai_z); r=np.zeros_like(l); r[1:-1]=0.25*(l[2:]-l[:-2])
    R=np.abs(np.fft.rfft(r)); f=np.fft.rfftfreq(len(r),DT)
    return f,R

# 用一段公共窗口 1100-2100ms，统一长度
sel=(zt_ms>=1100)&(zt_ms<=2100)
print('窗口 %.0f-%.0fms, %d 样点'%(zt_ms[sel][0],zt_ms[sel][-1],sel.sum()))
bands=[(0,2,'<2Hz'),(2,4,'2-4'),(4,8,'4-8'),(8,16,'8-16'),(16,30,'16-30'),(30,50,'30-50')]
print('反射系数振幅谱能量(log10)，按频段:')
print('井   来源       '+'  '.join('%8s'%b[2] for b in bands))
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a=truth(num,idx,n,tg)
    ai_true_z=np.interp(zt_ms[sel],tf,a)
    ai_inv_z=ai_inv[i,c,sel]
    for src,a_z in [('真值',ai_true_z),('反演',ai_inv_z)]:
        f,R=refl_spectrum(a_z)
        vals=[]
        for lo,hi,_ in bands:
            mm=(f>=lo)&(f<hi)
            vals.append(np.log10(R[mm].mean()+1e-12))
        print(' W%s %-6s   '%(num,src)+'  '.join('%8.2f'%v for v in vals))

# 地震道振幅谱
print('\n地震道振幅谱(log10):')
print('井    '+'  '.join('%8s'%b[2] for b in bands))
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tr=d[i,c,sel]
    S=np.abs(np.fft.rfft(tr)); f=np.fft.rfftfreq(len(tr),DT)
    vals=[np.log10(S[(f>=lo)&(f<hi)].mean()+1e-12) for lo,hi,_ in bands]
    print(' W%s   '%num+'  '.join('%8.2f'%v for v in vals))
