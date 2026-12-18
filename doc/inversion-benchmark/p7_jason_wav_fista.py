# -*- coding: utf-8 -*-
"""
P7 决定性测试（干净子波版）：用 Jason 官方子波做 FISTA 稀疏脉冲，
从真实地震道补回 BLI 丢失的高频，看能否提升盲井相关。

背景：P5 证明 BLI 高频94%是噪声，低通到8Hz后≈纯低频趋势(盲井0.75)。
      P7a 先决判据证明真实反射系数稀疏(Gini0.5,top10能量60-82%)，L1原理成立。
      P7b 发现 ODT 标定子波末端-64坏点(tie_corr仅0.283)，不可用；改用官方子波。

方法：
  低频背景 = P5低通AI (井控趋势，正确)
  高频 = FISTA 从真实道反演的稀疏反射系数积分
  AI = lfai * exp(cum)，cum = 2*cumsum(r-rmean)
  扫 noise_factor，与井真值零时移相关。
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

# Jason 官方子波
v=[]
for l in WV.read_text().splitlines():
    if l.startswith('"*') or not l.strip(): continue
    try: v.append(float(l.strip().strip('"')))
    except: pass
wav=np.array(v[3:])
wav=wav/np.max(np.abs(wav))   # 归一到峰值1

base4=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
base5=ROOT/'inversion_compare/amberjack_W1_P5lp8b_W5'
syn=np.fromfile(str(base4/'inv_synthetic.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
res=np.fromfile(str(base4/'inv_residual.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
d_full=syn+res
ai_p4=np.fromfile(str(base4/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
ai_p5=np.fromfile(str(base5/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)

def make_op(nr):
    N=4096; wfull=np.zeros(N)
    # 子波居中放置（0延迟附近），官方子波起点-80ms即-40采样@2ms
    s=nr//2-40
    for i in range(len(wav)): wfull[(s+i)%N]+=wav[i]
    Wf=np.fft.rfft(wfull)
    return N,Wf,float(np.max(np.abs(Wf)**2))

def fista(d,nf,niter):
    nr=len(d); N,Wf,norm2=make_op(nr)
    def fwd(r): return np.fft.irfft(np.fft.rfft(r,n=N)*Wf,n=N)[:nr]
    def adj(vv):
        z=np.zeros(N); z[:nr]=vv
        return np.fft.irfft(np.fft.rfft(z,n=N)*np.conj(Wf),n=N)[:nr]
    b=adj(d); tau=nf*np.max(np.abs(b)); step=1.0/norm2
    x=np.zeros(nr);y=np.zeros(nr);prev=np.zeros(nr);t=1.0
    for it in range(niter):
        grad=adj(fwd(y)-d)
        z=y-step*grad
        x=np.sign(z)*np.maximum(np.abs(z)-step*tau,0)
        tn=0.5*(1+np.sqrt(1+4*t*t));beta=(t-1)/tn
        y=x+beta*(x-prev);prev=x;t=tn
    return x

def corr(a,b):
    ok=np.isfinite(a)&np.isfinite(b)
    return np.corrcoef(a[ok],b[ok])[0,1] if ok.sum()>20 else np.nan

NFS=[0.002,0.005,0.01,0.02,0.05]
print('='*94)
print('P7 干净子波 FISTA：背景=P5低频趋势，Jason官方子波反演稀疏反射系数')
print('口径：与井真值AI零时移相关。P4/BLI, P5趋势, P7=FISTA(扫nf)')
print('='*94)
print('井  角色    P4    P5趋势  '+'  '.join('F%.3f'%nf for nf in NFS))
res_rows={}
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_true=np.interp(zt_ms[m],tf,a_true)
    lfai=np.maximum(ai_p5[i,c,m].copy(),1e5)
    d=d_full[i,c,m]
    c4=corr(ai_p4[i,c,m],ai_true); c5=corr(lfai,ai_true)
    row=[]
    for nf in NFS:
        r=fista(d,nf,200)
        cum=np.clip(2*np.cumsum(r-r.mean()),-0.8,0.8)
        ai_f=lfai*np.exp(cum)
        row.append(corr(ai_f,ai_true))
    res_rows[num]=(c4,c5,row)
    role='注入' if num=='1' else ('盲检' if num=='5' else 'LF内')
    print(' W%s %-4s  %.3f  %.3f   '%(num,role,c4,c5)+'  '.join('%.3f'%x for x in row))

print()
print('盲井W5: P4=%.3f P5=%.3f  '%(res_rows['5'][0],res_rows['5'][1])+
      ' '.join('F%.3f=%.3f'%(nf,v) for nf,v in zip(NFS,res_rows['5'][2])))
for j,nf in enumerate(NFS):
    avg=np.mean([res_rows[n][2][j] for n in ['1','2','3','4']])
    print('  nf=%.3f W1-W4均值 %.3f'%(nf,avg))
