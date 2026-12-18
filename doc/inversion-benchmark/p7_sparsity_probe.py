# -*- coding: utf-8 -*-
"""
P7 先决判据：真实井反射系数到底稀不稀疏？
若真实反射系数能量分散(不稀疏)，L1 稀疏脉冲原理上不该优于 BLI，
就不必花18分钟跑全三维 FISTA。

 dois：
  A) 5口井真实 AI -> 反射系数 r_true，算稀疏度指标
     (Gini、峰度、能量集中度、有效非零数)
  B) 对比反演体 AI 的反射系数稀疏度
  C) 理想条件 FISTA 往返测试：真值正演合成道 -> FISTA 反演 -> 恢复 r，
     看 L1 能否在干净条件下恢复真实稀疏反射系数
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

def gini(x):
    a=np.sort(np.abs(x)); n=len(a); s=a.sum()
    if s<=0: return 0.0
    return float(np.sum((2*np.arange(1,n+1)-n-1)*a)/(n*s))

def kurt(x):
    x=np.asarray(x); s=x.std()
    if s<=0: return 0.0
    return float(np.mean(((x-x.mean())/s)**4))

def sparsity_metrics(r):
    a=np.abs(r); tot=(a**2).sum()
    if tot<=0: return dict(gini=0,kurt=0,top10=0,nz=0)
    order=np.argsort(a)[::-1]
    top10=(a[order[:max(1,len(a)//10)]]**2).sum()/tot
    nz=int((a>0.1*a.max()).sum())
    return dict(gini=gini(r),kurt=kurt(r),top10=top10,nz=nz)

# 反演体
base=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
ai_inv=np.fromfile(str(base/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)

print('='*78)
print('A) 真实井反射系数稀疏度（Gini越接近1越稀疏；峰度越高越稀疏）')
print('='*78)
print('井   有效窗   Gini   峰度   top10能量%  >10%峰值点数  反射系数std')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    zt=zt_ms[m]
    ai_z=np.interp(zt,tf,a_true)
    r=reflect(ai_z)
    sm=sparsity_metrics(r)
    print(' W%s  %4dms  %.3f  %6.1f     %5.1f%%        %4d        %.5f'%(
        num,int(zt[-1]-zt[0]),sm['gini'],sm['kurt'],sm['top10']*100,sm['nz'],r.std()))

print()
print('='*78)
print('B) 反演体 AI 反射系数稀疏度（P4修复版）')
print('='*78)
print('井   Gini   峰度   top10能量%  >10%峰值点数  反射系数std')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]
    tf,a_true=truth(num,idx,n,tg)
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1])
    ai_z=ai_inv[il-IL0,cr-CR0,m]
    r=reflect(ai_z)
    sm=sparsity_metrics(r)
    print(' W%s  %.3f  %6.1f     %5.1f%%        %4d        %.5f'%(
        num,sm['gini'],sm['kurt'],sm['top10']*100,sm['nz'],r.std()))

# ---------- C) 理想条件 FISTA 往返测试 ----------
# 用反演提取子波
rt=(base/'inv_result.txt').read_text()
m=re.search(r'tie_wavelet=([^\n]+)',rt)
wav=np.array([float(x) for x in m.group(1).split(',')])
wav=wav/np.sum(np.abs(wav))  # 归一化，避免合成道量级过大
wshift=int(re.search(r'wavelet_shift=(-?\d+)',rt).group(1)) if re.search(r'wavelet_shift=(-?\d+)',rt) else 0
def make_op(nr):
    """在长度 nr 的窗口上构建卷积算子（子波居中，循环卷积）"""
    N=2048
    wfull=np.zeros(N)
    c=nr//2
    s=c-len(wav)//2+wshift
    for i in range(len(wav)):
        wfull[(s+i)%N]+=wav[i]
    Wf=np.fft.rfft(wfull)
    return N,Wf,float(np.max(np.abs(Wf)**2))

def fista(d,nf,niter):
    nr=len(d)
    N,Wf,norm2=make_op(nr)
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

print()
print('='*78)
print('C) 理想条件 FISTA 往返：真值AI正演合成 -> FISTA反演 -> 恢复反射系数')
print('   扫 noise_factor，看能否恢复真实稀疏 r（排除子波/噪声，纯算法天花板）')
print('='*78)
num='1'  # W1 注入井
il,cr,idx,n,tg=WELLS[num]
tf,a_true=truth(num,idx,n,tg)
m=(zt_ms>=tf[0])&(zt_ms<=tf[-1]); zt=zt_ms[m]
ai_z=np.interp(zt,tf,a_true)
r_true=reflect(ai_z)
# 真值反射系数正演合成（理想：无噪声地震，同一算子）
nr=len(r_true)
N0,Wf0,_=make_op(nr)
d_ideal=np.fft.irfft(np.fft.rfft(r_true,n=N0)*Wf0,n=N0)[:nr]
print('W1 真值 r: std=%.5f Gini=%.3f  理想合成道 std=%.5f'%(r_true.std(),gini(r_true),d_ideal.std()))
print('noise_factor  恢复r相关  恢复r std  Gini   非零数')
for nf in [0.005,0.01,0.02,0.04,0.06,0.1,0.2,0.4]:
    rhat=fista(d_ideal,nf,200)
    c=np.corrcoef(r_true,rhat)[0,1]
    sm=sparsity_metrics(rhat)
    print('   %.3f       %+.3f      %.5f    %.3f   %4d'%(nf,c,rhat.std(),sm['gini'],sm['nz']))
