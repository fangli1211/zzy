"""
P9 稳健性重扫：质疑 P9 初测的阴性结论。
初测子波 peak@3（41点主瓣位置异常），且用的是反演标定子波（可能循环论证）。
本脚本穷举：
- 子波极性 ±
- 反射系数符号 ±（AI 正/负极性）
- 子波来源：ODT标定子波(41点) vs Jason官方子波(29点,wavelet.dat)
- 时移 ±250ms
看真值 AI 正演能否显著超过随机对照。若多种配置下真值都≈随机 => 结论稳固。
"""
import numpy as np, h5py, re
from pathlib import Path

R = Path(r'E:\AI\workbuddy\2026-12-16-10-31-36\inversion_compare\opendtect_bli_rerun')
WH = Path(r'E:\OpendTectData\NorthSea_Jason\WellInfo')
WV_J = Path(r'E:\BaiduNetdiskDownload\Jason 数据实例 数据包\数据包\Project\101_training_data\North_Sea\FOR_IMPORT\WAVELET\wavelet.dat')
NI,NC,NZ=220,370,189; DT=4.0
ZT=2200.0+np.arange(NZ)*DT
WELLS={'B':(71,140),'C':(91,307),'F':(87,116),'N':(88,116),'R':(87,116)}

# 子波1：ODT标定
rt=(R/'inv_result.txt').read_text()
w_odt=np.array([float(x) for x in re.search(r'tie_wavelet=([^\n]+)',rt).group(1).split(',')])
w_odt=w_odt/np.max(np.abs(w_odt))
# 子波2：Jason官方
v=[]
for l in WV_J.read_text().splitlines():
    if l.startswith('"*') or not l.strip(): continue
    try: v.append(float(l.strip().strip('"')))
    except: pass
w_jason=np.array(v[3:]); w_jason=w_jason/np.max(np.abs(w_jason))

syn=np.fromfile(str(R/'inv_synthetic.f32'),dtype='<f4').reshape(NI,NC,NZ).astype(float)
res=np.fromfile(str(R/'inv_residual.f32'),dtype='<f4').reshape(NI,NC,NZ).astype(float)

def reflect(a):
    l=np.log(np.maximum(a,1e-9)); r=np.zeros_like(l); r[1:]=0.5*(l[1:]-l[:-1]); return r
def conv(r,w):
    m=len(w); pad=m//2; rr=np.pad(r,(pad,pad)); s=np.zeros(len(r))
    for j in range(m): s+=w[j]*rr[j:j+len(r)]
    return s
def bp(x,lo=4,hi=40):
    n=len(x); f=np.fft.rfftfreq(n,DT/1000.); X=np.fft.rfft(x); X[(f<lo)|(f>hi)]=0
    return np.fft.irfft(X,n=n)
def bestc(pred,obs,maxs=250):
    shifts=np.arange(-maxs,maxs+1,4); out=[]
    for sh in shifts:
        p=int(round(sh/DT))
        a=pred[:len(pred)-p] if p>0 else (pred if p==0 else pred[-p:])
        b=obs[p:] if p>0 else (obs if p==0 else obs[:len(obs)+p])
        if len(a)<50: continue
        c=np.corrcoef(a,b)[0,1]; out.append((abs(c),c,sh))
    if not out: return 0,0
    _,c,sh=max(out); return c,sh

# 预载真值
truth={}
for w,(il,cr) in WELLS.items():
    with h5py.File(str(WH/(w+'.h5')),'r') as f:
        md=np.asarray(f['Logs/3/MDs']); ai=np.asarray(f['Logs/3/Values'])
        tmd=np.asarray(f['Time-Depth Models/0/MDs']); twt=np.asarray(f['Time-Depth Models/0/TWTs'])*1000
    ai_twt=np.interp(md,tmd,twt)
    ai_z=np.interp(ZT,ai_twt,ai)
    good=(ZT>=ai_twt.min())&(ZT<=ai_twt.max())
    if good.sum()<60: continue
    seis=syn[il-1,cr-1]+res[il-1,cr-1]
    truth[w]=(reflect(ai_z),bp(seis),good)

configs=[('ODT+',w_odt,1),('ODT-',-w_odt,1),('ODT+ refl-',w_odt,-1),('ODT- refl-',-w_odt,-1),
         ('Jason+',w_jason,1),('Jason-',-w_jason,1),('Jason+ refl-',w_jason,-1),('Jason- refl-',-w_jason,-1)]

print('='*100)
print('配置               真值|c|均值  随机|c|均值  差    真值>随机井数  最佳井(真值)')
print('='*100)
for name,w,sgn in configs:
    ct=[];crr=[];win=0;bestd=-9;bestw=''
    for wname,(rtrue,seis_bp,m) in truth.items():
        st=bp(conv(rtrue*sgn,w))[m]
        c,sh=bestc(st,seis_bp[m])
        # 随机
        rng=np.random.default_rng(7)
        S=np.fft.rfft(rtrue[m]); ph=rng.uniform(0,2*np.pi,len(S)); rr=np.fft.irfft(np.abs(S)*np.exp(1j*ph),n=m.sum())
        sr=bp(conv(rr,w)); cr,_=bestc(sr,seis_bp[m])
        ct.append(abs(c)); crr.append(abs(cr))
        d=abs(c)-abs(cr)
        if d>0.05: win+=1
        if d>bestd: bestd=d; bestw=wname
    print('%-16s  %.3f       %.3f       %+.3f   %d/%d          %s'%(name,np.mean(ct),np.mean(crr),np.mean(ct)-np.mean(crr),win,len(ct),bestw))
