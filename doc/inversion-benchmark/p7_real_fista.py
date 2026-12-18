# -*- coding: utf-8 -*-
"""
P7 决定性测试：真实地震道上做 FISTA 稀疏脉冲，补回 BLI 丢失的高频。

P5 结论：BLI 高频94%是噪声，低通后输出≈纯低频趋势。
本测试：用低频趋势作背景，从真实地震道用 FISTA 反演稀疏反射系数，
        积分补回高频，看能否同时保住低频吻合 + 提升高频细节。

对比三口径（零时移相关，与井真值）：
  P4 (BLI原始) / P5 (低通8Hz≈纯趋势) / P7 (FISTA补高频, 扫 noise_factor)
"""
import numpy as np
from pathlib import Path
import re

ROOT = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
NINL,NCRL,NZ=166,265,1001; IL0,CR0=2171,6005; T0,DT=0.5,0.002; FT2M=3.28084
WELLS={'1':(2244,6187,964157,8339,972498),'2':(2216,6156,1082037,8330,1090369),
       '3':(2261,6101,144139,6527,150668),'4':(2280,6190,132803,6241,139046),
       '5':(2266,6147,132242,6685,138929)}
zt_ms=(T0+np.arange(NZ)*DT)*1000.0

def truth(num,idx,n,tg):
    p=WLLDIR/('OCS-G_05825_%s.wll'%num)
    fl=np.frombuffer(p.read_bytes(),dtype='>f4',count=p.stat().st_size//4)
    a=fl[idx:idx+n].astype(np.float64)*FT2M
    tf=fl[tg:tg+n].astype(np.float64)
    return tf,a

def reflect(ai):
    l=np.log(ai); r=np.zeros_like(l); r[1:-1]=0.25*(l[2:]-l[:-2]); return r

# 数据
base4=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
base5=ROOT/'inversion_compare/amberjack_W1_P5lp8b_W5'
syn=np.fromfile(str(base4/'inv_synthetic.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
res=np.fromfile(str(base4/'inv_residual.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
d_full=syn+res
ai_p4=np.fromfile(str(base4/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
ai_p5=np.fromfile(str(base5/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)

# 子波（反演提取，归一化）
rt=(base4/'inv_result.txt').read_text()
m=re.search(r'tie_wavelet=([^\n]+)',rt)
wav=np.array([float(x) for x in m.group(1).split(',')])
wav=wav/np.sum(np.abs(wav))
wshift=int(re.search(r'wavelet_shift=(-?\d+)',rt).group(1)) if re.search(r'wavelet_shift=(-?\d+)',rt) else 0

def make_op(nr):
    N=2048; wfull=np.zeros(N); c=nr//2; s=c-len(wav)//2+wshift
    for i in range(len(wav)): wfull[(s+i)%N]+=wav[i]
    Wf=np.fft.rfft(wfull)
    return N,Wf,float(np.max(np.abs(Wf)**2))

def fista(d,nf,niter):
    nr=len(d); N,Wf,norm2=make_op(nr)
    def fwd(r): return np.fft.irfft(np.fft.rfft(r,n=N)*Wf,n=N)[:nr]
    def adj(v):
        vv=np.zeros(N); vv[:nr]=v
        return np.fft.irfft(np.fft.rfft(vv,n=N)*np.conj(Wf),n=N)[:nr]
    b=adj(d); tau=nf*np.max(np.abs(b)); step=1.0/norm2
    x=np.zeros(nr); y=np.zeros(nr); prev=np.zeros(nr); t=1.0
    for it in range(niter):
        grad=adj(fwd(y)-d)
        z=y-step*grad
        x=np.sign(z)*np.maximum(np.abs(z)-step*tau,0)
        tn=0.5*(1+np.sqrt(1+4*t*t)); beta=(t-1)/tn
        y=x+beta*(x-prev); prev=x; t=tn
    return x

def corr_aligned(a,b):
    """固定窗口零时移相关"""
    ok=np.isfinite(a)&np.isfinite(b)
    if ok.sum()<20: return np.nan
    return np.corrcoef(a[ok],b[ok])[0,1]

# 用 P5 低通输出作为低频背景 lfai（P5已证明它≈纯趋势且与真值0.85吻合）
NFS=[0.005,0.01,0.02,0.04,0.06]
print('='*90)
print('P7 真实地震道 FISTA：背景=P5低频趋势，反演稀疏反射系数补回高频')
print('口径：与井真值AI零时移相关。P4/BLI=原始, P5=低通趋势, P7=FISTA')
print('='*90)
print('井  角色    P4/BLI   P5趋势   ' + '  '.join('FISTA nf=%.3f'%nf for nf in NFS))
summary={nf:[] for nf in NFS}
c4_by_well={}; c5_by_well={}
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_true=np.interp(zt_ms[m],tf,a_true)
    # 背景低频（P5低通输出）
    lfai=ai_p5[i,c,m].copy()
    lfai=np.maximum(lfai,1e5)
    d=d_full[i,c,m]
    c4=corr_aligned(ai_p4[i,c,m],ai_true)
    c5=corr_aligned(lfai,ai_true)
    c4_by_well[num]=c4; c5_by_well[num]=c5
    row=[]
    for nf in NFS:
        r=fista(d,nf,150)
        # 积分成 AI：AI = lfai * exp(cum), cum=2*cumsum(r-rmean)，与C++一致
        rmean=r.mean()
        cum=2*np.cumsum(r-rmean)
        cum=np.clip(cum,-0.8,0.8)
        ai_f=lfai*np.exp(cum)
        cf=corr_aligned(ai_f,ai_true)
        row.append(cf); summary[nf].append(cf)
    role='注入' if num=='1' else ('盲检' if num=='5' else 'LF内')
    print(' W%s %-4s   %.3f    %.3f    '%(num,role,c4,c5) + '   '.join('%.3f'%x for x in row))

print()
print('汇总：W5盲检  P4=%.3f P5=%.3f  '+(', '.join('F%.3f=%.3f'%(nf,summary[nf][4]) for nf in NFS))%
      (c4_by_well['5'],c5_by_well['5']))
for nf in NFS:
    print('  nf=%.3f: W1-W4均值 %.3f'%(nf,np.mean([x for i,x in enumerate(summary[nf]) if i!=4])))
