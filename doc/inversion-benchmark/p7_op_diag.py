# -*- coding: utf-8 -*-
"""
P7 算子一致性诊断：离线 FISTA 的子波算子是否与反演内部一致？
检查：
 1) 用 reflect(ai_p4) 经我的算子正演，能否复现反演的 syn 文件？
 2) FISTA 从 d 反演的 r，其 forward(r) 能否拟合 d？（验证 FISTA 本身收敛）
 3) FISTA 结果加时移搜索，与井真值相关能否提升？（排除时深残余）
 4) 子波极性 +/- 的影响
"""
import numpy as np
from pathlib import Path
import re

ROOT=Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR=Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
            r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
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

base4=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
base5=ROOT/'inversion_compare/amberjack_W1_P5lp8b_W5'
syn=np.fromfile(str(base4/'inv_synthetic.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
res=np.fromfile(str(base4/'inv_residual.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
d_full=syn+res
ai_p4=np.fromfile(str(base4/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
ai_p5=np.fromfile(str(base5/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)

rt=(base4/'inv_result.txt').read_text()
m=re.search(r'tie_wavelet=([^\n]+)',rt)
wav_raw=np.array([float(x) for x in m.group(1).split(',')])
wshift=int(re.search(r'wavelet_shift=(-?\d+)',rt).group(1)) if re.search(r'wavelet_shift=(-?\d+)',rt) else 0

def make_op(nr,wav):
    N=2048; wfull=np.zeros(N); c=nr//2; s=c-len(wav)//2+wshift
    for i in range(len(wav)): wfull[(s+i)%N]+=wav[i]
    Wf=np.fft.rfft(wfull)
    return N,Wf,float(np.max(np.abs(Wf)**2))

def fwd(r,Wf,nr):
    return np.fft.irfft(np.fft.rfft(r,n=2048)*Wf,n=2048)[:nr]

def corr(a,b):
    ok=np.isfinite(a)&np.isfinite(b)
    return np.corrcoef(a[ok],b[ok])[0,1] if ok.sum()>20 else np.nan

def best_shift_corr(a,b,shifts=np.arange(-40,41,2)):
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

def fista(d,wav,nf,niter):
    nr=len(d); N,Wf,norm2=make_op(nr,wav)
    def adj(v):
        vv=np.zeros(N); vv[:nr]=v
        return np.fft.irfft(np.fft.rfft(vv,n=N)*np.conj(Wf),n=N)[:nr]
    b=adj(d); tau=nf*np.max(np.abs(b)); step=1.0/norm2
    x=np.zeros(nr);y=np.zeros(nr);prev=np.zeros(nr);t=1.0
    for it in range(niter):
        grad=adj(fwd(y,Wf,nr)-d)
        z=y-step*grad
        x=np.sign(z)*np.maximum(np.abs(z)-step*tau,0)
        tn=0.5*(1+np.sqrt(1+4*t*t));beta=(t-1)/tn
        y=x+beta*(x-prev);prev=x;t=tn
    return x,Wf

print('='*88)
print('诊断1：离线算子正演 reflect(ai_p4) vs 反演报告 syn（验证算子/子波一致性）')
print('='*88)
wav_norm=wav_raw/np.sum(np.abs(wav_raw))
print('井   corr(正演reflect(P4),syn)  corr(syn,d)  corr(reflect(P4),d)')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    r_p4=reflect(ai_p4[i,c,m]); nr=len(r_p4)
    _,Wf,_=make_op(nr,wav_norm)
    s_model=fwd(r_p4,Wf,nr)
    print(' W%s      %+.3f              %+.3f         %+.3f'%(
        num,corr(s_model,syn[i,c,m]),corr(syn[i,c,m],d_full[i,c,m]),corr(s_model,d_full[i,c,m])))

print()
print('='*88)
print('诊断2：FISTA 从 d 反演的 r，其 forward(r) 能否拟合 d？（FISTA 收敛验证）')
print('='*88)
print('井   corr(fwd(r_fista),d)  即反演合成道与实际地震的拟合度')
for num in ['1','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    d=d_full[i,c,m]
    rhat,Wf=fista(d,wav_norm,0.02,150)
    print(' W%s      %+.3f'%(num,corr(fwd(rhat,Wf,len(d)),d)))

print()
print('='*88)
print('诊断3：FISTA(r)积分成AI后，加时移搜索 与井真值相关（排除残余时深差）')
print('='*88)
print('井   role   零时移   最优时移(±40ms)   P5趋势零时移')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_true=np.interp(zt_ms[m],tf,a_true)
    lfai=np.maximum(ai_p5[i,c,m].copy(),1e5)
    d=d_full[i,c,m]
    rhat,Wf=fista(d,wav_norm,0.02,150)
    cum=np.clip(2*np.cumsum(rhat-rhat.mean()),-0.8,0.8)
    ai_f=lfai*np.exp(cum)
    c0=corr(ai_f,ai_true); bs=best_shift_corr(ai_f,ai_true)
    c5=corr(lfai,ai_true)
    role='注入' if num=='1' else ('盲检' if num=='5' else 'LF内')
    print(' W%s %-4s   %+.3f      %+.3f @%+.0fms        %+.3f'%(num,role,c0,bs[0],bs[1],c5))
