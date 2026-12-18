# -*- coding: utf-8 -*-
"""
P5 瓶颈诊断：天花板测试。
问题：带限段(4-40Hz)相关只有0.24-0.48，是数据问题还是算法问题？

方法：
1) 重建井旁地震道 d = synthetic + residual (P4反演输出)。
2) 用每口井的真实时间域 AI 算反射系数 r，Jason官方子波卷积得合成道 s_truth。
3) corr(s_truth, d) = 数据天花板。若连真实AI都对不上地震，数据/时深是瓶颈。
4) corr(s_inv, d) 其中 s_inv 由反演体AI算反射系数+同一子波 = 算法实际表现。
5) 若天花板高、算法低 -> 算法问题(P7)；若天花板也低 -> 数据问题(P6)。

注意：所有都在 2ms 网格，井的 TWT 窗口内比较，带时移搜索。
"""
import numpy as np
from pathlib import Path
ROOT = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36')
WLLDIR = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
              r'\101_training_data\Amberjack_Block109\EXTRA\TimeAlignedWells')
WV = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project'
          r'\101_training_data\Amberjack_Block109\FOR_IMPORT\WAVELETS\ASCII\wavelet.dat')
NINL,NCRL,NZ=166,265,1001; IL0,CR0=2171,6005; T0,DT=0.5,0.002; FT2M=3.28084
WELLS={'1':(2244,6187,964157,8339,972498),'2':(2216,6156,1082037,8330,1090369),
       '3':(2261,6101,144139,6527,150668),'4':(2280,6190,132803,6241,139046),
       '5':(2266,6147,132242,6685,138929)}
zt_ms=(T0+np.arange(NZ)*DT)*1000.0

# Jason 官方子波
def load_wavelet():
    vals=[]
    for l in WV.read_text().splitlines():
        if l.startswith('"*') or not l.strip(): continue
        try: vals.append(float(l.strip().strip('"')))
        except ValueError: continue
    v=np.array(vals)
    # first 3 values are metadata: start(-80ms), dt(2ms), n(81)
    return v[3:]
wav_jason=load_wavelet()
# 反演从井旁提取的子波（更匹配本区地震）
import re
rt=(ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5/inv_result.txt').read_text()
m=re.search(r'tie_wavelet=([^\n]+)',rt)
wav_odt=np.array([float(x) for x in m.group(1).split(',')])
wav=wav_odt   # 默认用反演提取子波
print('Jason wavelet n=%d [%.1f..%.1f]; ODT tie wavelet n=%d [%.1f..%.1f]'%
      (len(wav_jason),wav_jason.min(),wav_jason.max(),len(wav_odt),wav_odt.min(),wav_odt.max()))

# 反演输出
base=ROOT/'inversion_compare/amberjack_W1_P4leaveout_W5'
syn=np.fromfile(str(base/'inv_synthetic.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
res=np.fromfile(str(base/'inv_residual.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
ai_inv=np.fromfile(str(base/'inv_ai.f32'),dtype='<f4').reshape((NINL,NCRL,NZ)).astype(np.float64)
d=syn+res   # 重建地震道

def truth(num,idx,n,tg):
    p=WLLDIR/('OCS-G_05825_%s.wll'%num); fl=np.frombuffer(p.read_bytes(),dtype='>f4',count=p.stat().st_size//4)
    a=fl[idx:idx+n].astype(np.float64)*FT2M; tf=fl[tg:tg+n].astype(np.float64)
    return tf, a   # 原始 0.15234ms 网格的真值，供插值到 zt

def reflect(ai):
    l=np.log(ai); r=np.zeros_like(l); r[1:-1]=0.25*(l[2:]-l[:-2]); return r

def conv_wav(r):
    s=np.convolve(r,wav,mode='same'); return s

def best_corr(a,b,shifts):
    best=None
    for sh in shifts:
        if sh>0: aa=a[sh:]; bb=b[:len(b)-sh]
        elif sh<0: aa=a[:len(a)+sh]; bb=b[-sh:]
        else: aa=a; bb=b
        ok=np.isfinite(aa)&np.isfinite(bb)
        if ok.sum()<30: continue
        c=np.corrcoef(aa[ok],bb[ok])[0,1]
        if best is None or c>best[0]: best=(c,sh)
    return best

shifts=np.arange(-100,101,2)
print('\n井   角色   corr(真实AI合成,地震)=天花板   corr(反演AI合成,地震)   corr(反演报告syn,地震)')
for num in ['1','2','3','4','5']:
    il,cr,idx,n,tg=WELLS[num]; i,c=il-IL0,cr-CR0
    tf, a_true = truth(num,idx,n,tg)
    # 井窗口：用该井真实 TWT 范围
    m=(zt_ms>=tf[0])&(zt_ms<=tf[-1]); zt=zt_ms[m]
    seis=d[i,c,m]
    # 真实AI 插值到 zt -> 反射系数 -> 合成
    ai_true_z=np.interp(zt,tf,a_true)
    st=conv_wav(reflect(ai_true_z))
    r_ceil=best_corr(st,seis,shifts)
    # 反演AI -> 反射系数 -> 合成
    si=conv_wav(reflect(ai_inv[i,c,:]))
    r_inv=best_corr(si[m],seis,shifts)
    # 反演报告的合成 vs 地震（应≈inv_trace_corr）
    r_rep=best_corr(syn[i,c,m],seis,shifts)
    role='注入' if num=='1' else ('盲检' if num=='5' else 'LF内')
    print(' W%s %-4s  天花板 %.3f @%+.0fms         反演AI %.3f @%+.0fms        报告syn %.3f @%+.0fms'%
          (num,role,r_ceil[0],r_ceil[1],r_inv[0],r_inv[1],r_rep[0],r_rep[1]))
