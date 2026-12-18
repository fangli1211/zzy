# -*- coding: utf-8 -*-
"""
P7 物理天花板验证：地震道的高频与井真值的高频到底匹不匹配？

如果 corr(地震道高频, 井真值反射系数) 本身就低，
那么任何反演算法（BLI/FISTA/Wiener）都无法从地震恢复出与井吻合的高频——
瓶颈是数据物理（子波/时深/噪声），不是算法。

方法：
 - 井真值 AI -> 反射系数 r_true（带限4-40Hz）
 - 井旁地震道 d -> 带限4-40Hz
 - 二者相关（带时移搜索，给子波相位余量）
 - 同时算：用Jason官方子波把 r_true 正演成合成道，再与 d 比（这是真正的天花板）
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
dt_s=DT

def truth(num,idx,n,tg):
    p=WLLDIR/('OCS-G_05825_%s.wll'%num)
    fl=np.frombuffer(p.read_bytes(),dtype='>f4',count=p.stat().st_size//4)
    return fl[tg:tg+n].astype(np.float64), fl[idx:idx+n].astype(np.float64)*FT2M

def reflect(ai):
    l=np.log(ai); r=np.zeros_like(l); r[1:-1]=0.25*(l[2:]-l[:-2]); return r

def bandpass(x,lo,hi,dt):
    n=len(x); f=np.fft.rfftfreq(n,dt); X=np.fft.rfft(x)
    m=(f>=lo)&(f<=hi); Y=np.zeros_like(X); Y[m]=X[m]
    return np.fft.irfft(Y,n=n)

def best_corr(a,b,shifts):
    out=[]
    for sh in shifts:
        if sh>0: aa,bb=a[sh:],b[:len(b)-sh]
        elif sh<0: aa,bb=a[:len(a)+sh],b[-sh:]
        else: aa,bb=a,b
        if len(aa)<20: continue
        ok=np.isfinite(aa)&np.isfinite(bb)
        if ok.sum()<20: continue
        out.append((np.corrcoef(aa[ok],bb[ok])[0,1],sh))
    return max(out) if out else (np.nan,0)

# Jason 官方子波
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

shifts=np.arange(-120,121,2)
print('='*92)
print('P7 物理天花板：地震道带限(4-40Hz) vs 井真值反射系数带限 —— 给±120ms时移余量')
print('='*92)
print('井   corr(地震带限, 真值r带限)  @shift    corr(真值r正演合成, 地震带限)  @shift')
ceil=[]
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_true=np.interp(zt_ms[m],tf,a_true)
    r_true=reflect(ai_true)
    d=d_full[i,c,m]
    # 带限
    rb=bandpass(r_true,4,40,dt_s); db=bandpass(d,4,40,dt_s)
    c1=best_corr(db,rb,shifts)   # 地震 vs 真值反射系数
    # 真值反射系数正演合成（官方子波），再带限
    nr=len(r_true); N=4096
    wfull=np.zeros(N); s=nr//2-40
    for k in range(len(wav)): wfull[(s+k)%N]+=wav[k]
    Wf=np.fft.rfft(wfull)
    syn_true=np.fft.irfft(np.fft.rfft(r_true,n=N)*Wf,n=N)[:nr]
    synb=bandpass(syn_true,4,40,dt_s)
    c2=best_corr(synb,db,shifts)
    ceil.append((c1[0],c2[0]))
    print(' W%s      %+.3f @%+.0fms          %+.3f @%+.0fms'%(
        num,c1[0],c1[1],c2[0],c2[1]))

print()
print('均值：地震带限 vs 真值r带限 = %.3f ；真值r正演合成 vs 地震 = %.3f'%(
    np.mean([x[0] for x in ceil]),np.mean([x[1] for x in ceil])))
print('解读：若这两个值都低(<0.4)，说明地震高频与井真值高频物理上不匹配，')
print('      任何反演算法都无法从地震恢复井级高频——瓶颈=数据物理，非算法。')
