"""
P9：NorthSea 物理天花板测试 —— 判定 Amberjack 坏子波是否是隐藏瓶颈
方法严格对标 P7/P8（在 Amberjack 上得 0.33 且随机对照无法区分）：
1. 井旁地震道 = inv_synthetic + inv_residual (f32)
2. 真值 AI：从 WellInfo/*.h5 读 Logs/3(AI) 深度域 + Time-Depth Model 转 TWT
3. 子波：inv_result.txt 的 tie_wavelet（41点，标定提取，质量正常）
4. 真值 AI -> 反射系数 -> 卷积子波 -> 合成道 vs 地震道，扫时移 ±250ms
5. 随机对照：打乱反射系数相位（保留振幅谱），扫同样时移，看能否刷出同等相关
判据：真值显著 > 随机 => 真实井震匹配，好数据能补差距（推翻P8）；
      真值≈随机 => 假象，P8终判普遍成立。
"""
import numpy as np, h5py, re
from pathlib import Path

R = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36\inversion_compare\opendtect_bli_rerun')
WH = Path(r'E:\OpendTectData\NorthSea_Jason\WellInfo')
NI, NC, NZ = 220, 370, 189
DT = 4.0  # ms
ZT = 2200.0 + np.arange(NZ)*DT  # 2.2 - 2.952 s

# 井位 (反解自 survey transform) -> (inl, crl) 1-based -> 0-based
WELLS = {'B':(71,140),'C':(91,307),'F':(87,116),'N':(88,116),'R':(87,116),'S':(87,116)}

# 子波：标定提取 41点
rt = (R/'inv_result.txt').read_text()
wav = np.array([float(x) for x in re.search(r'tie_wavelet=([^\n]+)',rt).group(1).split(',')])
wav = wav/np.max(np.abs(wav))
print('wavelet n=%d peak@%d min=%.3f max=%.3f'%(len(wav),np.argmax(np.abs(wav)),wav.min(),wav.max()))

ai3 = np.fromfile(str(R/'inv_ai.f32'),dtype='<f4').reshape(NI,NC,NZ).astype(float)
syn = np.fromfile(str(R/'inv_synthetic.f32'),dtype='<f4').reshape(NI,NC,NZ).astype(float)
res = np.fromfile(str(R/'inv_residual.f32'),dtype='<f4').reshape(NI,NC,NZ).astype(float)

def reflect(a):
    """AI -> 反射系数（time域，input已在时间栅格）"""
    l=np.log(np.maximum(a,1e-9))
    r=np.zeros_like(l)
    r[1:]=0.5*(l[1:]-l[:-1])
    return r

def conv_wav(r):
    """反射系数 -> 合成道，子波零相位居中"""
    n=len(r); m=len(wav); s=np.zeros(n)
    # wav 已归一，居中卷积
    for k in range(m):
        idx=np.arange(k,m)+ (0)  # placeholder
    # 直接：syn[i] = sum_j r[j]*wav[i-j+pad]
    pad=m//2
    rr=np.pad(r,(pad,pad))
    for j in range(m):
        s += wav[j]*rr[j:j+n]
    return s

def bandpass(x, lo, hi, dt_ms=DT):
    """numpy 带通 4-40Hz"""
    n=len(x); f=np.fft.rfftfreq(n, dt_ms/1000.0)
    X=np.fft.rfft(x)
    X[(f<lo)|(f>hi)]=0
    return np.fft.irfft(X,n=n)

def best_corr(pred, obs, maxshift_ms=250, step_ms=4):
    """pred 对 obs 扫时移，返回(abs corr最大)的带符号corr和shift"""
    shifts=np.arange(-maxshift_ms,maxshift_ms+1,step_ms)
    out=[]
    for sh in shifts:
        p=int(round(sh/DT))
        if p>=0:
            a=pred[:len(pred)-p] if p>0 else pred
            b=obs[p:]
        else:
            a=pred[-p:]
            b=obs[:len(obs)+p]
        if len(a)<50: continue
        c=np.corrcoef(a,b)[0,1]
        out.append((abs(c),c,sh))
    if not out: return 0,0,0
    _,c,sh=max(out)
    return c,sh,max(out)[0]

print('\n'+'='*90)
print('井  真值AI->合成 vs 地震(带限)  随机相位对照   差   最优时移   随机最优时移')
print('='*90)
rows=[]
for w,(il,cr) in WELLS.items():
    i,c=il-1,cr-1
    seis=syn[i,c]+res[i,c]          # 地震道
    seis_bp=bandpass(seis,4,40)
    # 真值 AI 时间域：从 h5
    with h5py.File(str(WH/(w+'.h5')),'r') as f:
        md=np.asarray(f['Logs/3/MDs']); ai=np.asarray(f['Logs/3/Values'])
        tmd=np.asarray(f['Time-Depth Models/0/MDs']); twt=np.asarray(f['Time-Depth Models/0/TWTs'])*1000.0
    # 深度->TWT
    ai_twt=np.interp(md,tmd,twt)
    # 采样到 ZT 栅格
    ok=(ai_twt>=ZT[0])&(ai_twt<=ZT[-1])
    ai_z=np.full(NZ,np.nan)
    ai_z[:]=np.interp(ZT,ai_twt,ai)  # 外推部分用边界
    ai_z[~((ZT>=ai_twt.min())&(ZT<=ai_twt.max()))]=np.nan
    good=np.isfinite(ai_z)
    if good.sum()<60:
        print('%s 有效样点不足 %d'%(w,good.sum())); continue
    # 真值反射系数（只在有效段）
    r_true=reflect(np.where(good,ai_z,np.nanmedian(ai_z)))
    syn_true=conv_wav(r_true)
    syn_true_bp=bandpass(syn_true,4,40)
    # 只在有效段比较
    m=good
    c_true,sh_true,ac_true=best_corr(syn_true_bp[m],seis_bp[m])
    # 随机对照：打乱反射系数（保留振幅谱）
    rng=np.random.default_rng(42)
    # 用相位随机化保留频谱
    S=np.fft.rfft(r_true[m]); ph=rng.uniform(0,2*np.pi,len(S)); S_r=np.abs(S)*np.exp(1j*ph)
    r_rand=np.fft.irfft(S_r,n=m.sum())
    syn_rand=conv_wav(r_rand); syn_rand_bp=bandpass(syn_rand,4,40)
    c_rand,sh_rand,ac_rand=best_corr(syn_rand_bp,seis_bp[m])
    diff=ac_true-ac_rand
    rows.append((w,c_true,sh_true,c_rand,sh_rand,diff,m.sum()))
    print('%s   %+.3f           %+.3f        %+.3f     %+.0fms     %+.0fms   n=%d'%(
        w,c_true,c_rand,diff,sh_true,sh_rand,m.sum()))

print('\n'+'='*90)
ct=[r[1] for r in rows]; cr=[r[3] for r in rows]; df=[r[5] for r in rows]
print('均值: 真值|c|=%.3f  随机|c|=%.3f  差=%.3f'%(np.mean(np.abs(ct)),np.mean(np.abs(cr)),np.mean(df)))
print('真值>随机的井数: %d/%d'%(sum(1 for d in df if d>0.05),len(rows)))
