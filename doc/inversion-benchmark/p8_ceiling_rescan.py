# -*- coding: utf-8 -*-
"""
P8 稳健性检验：P7 物理天花板 0.33 是否被低估？
P7 用单一子波放置(s=nr//2-40)、未扫极性/反射系数符号，可能低估。
本脚本严格重扫：
  - 子波极性 +/-（地震数据极性约定未知）
  - 反射系数符号 +/-（AI 增/减对应反射极性）
  - 子波时移 -80..+80 采样（覆盖 ±160ms）
  - 与地震道整体时移 -120..+120ms
求"真值AI正演合成 vs 地震带限"的最优天花板。
若仍 <0.4，P7 结论成立；若 >0.6，P7 被推翻，井震高频其实匹配。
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

def corr(a,b):
    ok=np.isfinite(a)&np.isfinite(b)
    if ok.sum()<20: return np.nan
    return np.corrcoef(a[ok],b[ok])[0,1]

def shift_corr_best(a,b,maxshift=120,step=2):
    """扫描 b 相对 a 的整体时移，返回最优(|corr|,shift)"""
    best=(0,0)
    for sh in range(-maxshift,maxshift+1,step):
        if sh>0: aa,bb=a[sh:],b[:len(b)-sh]
        elif sh<0: aa,bb=a[:len(a)+sh],b[-sh:]
        else: aa,bb=a,b
        if len(aa)<20: continue
        c=corr(aa,bb)
        if np.isfinite(c) and abs(c)>abs(best[0]): best=(c,sh)
    return best

print('='*90)
print('P8 稳健性检验：严格重扫井震高频天花板（极性×子波时移×反射符号×道时移）')
print('='*90)
print('井   最优corr  子波极性  子波shift  反射符号  道shift   (P7原值)')
p7={'1':0.241,'2':0.240,'3':0.443,'4':0.362,'5':0.349}
results={}
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_true=np.interp(zt_ms[m],tf,a_true)
    r=reflect(ai_true)
    nr=len(r); N=4096
    db=bandpass(d_full[i,c,m],4,40,DT)
    rb=bandpass(r,4,40,DT)
    best=(0,None)
    for wp in [1,-1]:        # 子波极性
        for rs in [1,-1]:    # 反射系数符号
            for wshift in range(-40,41,4):  # 子波时移（采样@2ms）
                wfull=np.zeros(N)
                s=nr//2+wshift
                ww=wp*wav
                for k in range(len(ww)): wfull[(s+k)%N]+=ww[k]
                Wf=np.fft.rfft(wfull)
                syn_true=np.fft.irfft(np.fft.rfft(rs*r,n=N)*Wf,n=N)[:nr]
                sb=bandpass(syn_true,4,40,DT)
                c,sh=shift_corr_best(sb,db,120,4)
                if abs(c)>abs(best[0]):
                    best=(c,dict(wp=wp,rs=rs,wshift=wshift,dshift=sh))
    results[num]=best
    bd=best[1]
    print(' W%s   %+.3f     %+d        %+3d采样     %+d        %+3dms    (%.3f)'%(
        num,best[0],bd['wp'],bd['wshift'],bd['rs'],bd['dshift']*2,p7[num]))

print()
vals=[results[n][0] for n in ['1','2','3','4','5']]
print('严格重扫天花板均值 = %.3f  （P7原值均值 0.327）'%np.mean(vals))
print('盲井W2-W5均值 = %.3f'%np.mean([results[n][0] for n in ['2','3','4','5']]))
