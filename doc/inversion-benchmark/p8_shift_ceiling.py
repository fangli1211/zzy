# -*- coding: utf-8 -*-
"""
P8 核心检验：逐井时深标定能否抬高井震高频天花板？
Jason 的 TimeAlignedWells 本质就是逐井把井时间轴对齐地震。
P7/P8 都发现真值合成需 ~150-240ms 道时移才能匹配地震 → 时深残余。
本脚本固定物理正确极性，把道时移扩大到 ±400ms，看天花板能到多少。

若时移放大后天花板显著抬高 → 逐井时深重建是正确下一公里（可做）
若仍低 → 连时深都救不了，Gap 是采集/子波本身（不可做）
"""
import numpy as np
from pathlib import Path

ROOT=Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR=Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
            r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
WV=Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
        r'\101_training_data\Amberjack_Block109\FOR_IMPORT\WAVELETS\ASCII\wavelet.dat')
NINL,NCRL,NZ=166,265,1001; IL0,CR0=2171,6005; T0,DT=0.5,0.002; FT2M=3.28084
WELLS={'1':(2244,6187,964157,8339,972498),'2':(2216,6156,1082037,8330,1090369),
       '3':(2261,6101,144139,6527,150668),'4':(2280,6190,132803,6241,139046),
       '5':(2266,6147,132242,6685,138929)}
zt_ms=(T0+np.arange(NZ)*DT)*1000.0

def truth(num,idx,n,tg):
    p=WLLDIR/('OCS-G_05825_%s.wll'%num)
    fl=np.frombuffer(p.read_bytes(),dtype='>f4',count=p.stat().st_size//4)
    return fl[tg:tg+n].astype(np.float64), fl[idx:idx+n].astype(np.float64)*FT2M

def reflect(ai):
    l=np.log(ai); r=np.zeros_like(l); r[1:-1]=0.25*(l[2:]-l[:-2]); return r

def bandpass(x,lo,hi,dt):
    n=len(x); f=np.fft.rfftfreq(n,dt); X=np.fft.rfft(x)
    Y=np.zeros_like(X); m=(f>=lo)&(f<=hi); Y[m]=X[m]
    return np.fft.irfft(Y,n=n)

def corr(a,b):
    ok=np.isfinite(a)&np.isfinite(b)
    if ok.sum()<20: return np.nan
    return np.corrcoef(a[ok],b[ok])[0,1]

def best_pos_corr(a,b,maxshift,step=2):
    """扫 b 相对 a 时移，返回最大正相关(|sh|内)"""
    best=(-2,0)
    for sh in range(-maxshift,maxshift+1,step):
        if sh>0: aa,bb=a[sh:],b[:len(b)-sh]
        elif sh<0: aa,bb=a[:len(a)+sh],b[-sh:]
        else: aa,bb=a,b
        if len(aa)<30: continue
        c=corr(aa,bb)
        if np.isfinite(c) and c>best[0]: best=(c,sh)
    return best

# 官方子波
v=[]
for l in WV.read_text().splitlines():
    if l.startswith('"*') or not l.strip(): continue
    try: v.append(float(l.strip().strip('"')))
    except: pass
wav=np.array(v[3:]); wav=wav/np.max(np.abs(wav))

base4=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
syn=np.fromfile(str(base4/'inv_synthetic.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
res=np.fromfile(str(base4/'inv_residual.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
d_full=syn+res

print('='*96)
print('P8 核心检验：逐井时深标定能否抬高井震高频天花板？')
print('真值AI反射系数(官方子波正演,带限4-40Hz) vs 井旁地震道带限，扫道时移')
print('='*96)
print('井    ±120ms       ±250ms       ±400ms      最优时移(±400)   结论')
res={}
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_true=np.interp(zt_ms[m],tf,a_true)
    r=reflect(ai_true)
    nr=len(r); N=4096
    wfull=np.zeros(N); s=nr//2
    for k in range(len(wav)): wfull[(s+k)%N]+=wav[k]
    Wf=np.fft.rfft(wfull)
    syn_true=np.fft.irfft(np.fft.rfft(r,n=N)*Wf,n=N)[:nr]
    sb=bandpass(syn_true,4,40,DT); db=bandpass(d_full[i,c,m],4,40,DT)
    c120,_=best_pos_corr(sb,db,120)
    c250,_=best_pos_corr(sb,db,250)
    c400,sh400=best_pos_corr(sb,db,400)
    res[num]=(c120,c250,c400,sh400)
    tag='时深救得回' if c400>0.55 else ('部分改善' if c400>0.4 else '时深也救不了')
    print(' W%s   %+.3f       %+.3f       %+.3f      %+3dms (%+.0fms)   %s'%(
        num,c120,c250,c400,sh400,sh400*DT*1000,tag))

print()
print('盲井W2-W5均值: ±120ms=%.3f  ±250ms=%.3f  ±400ms=%.3f'%(
    np.mean([res[n][0] for n in ['2','3','4','5']]),
    np.mean([res[n][1] for n in ['2','3','4','5']]),
    np.mean([res[n][2] for n in ['2','3','4','5']])))
