# -*- coding: utf-8 -*-
"""算子标定对照(快速版): 用 Jason 成果体真值正演, 扫描子波找与观测最佳相关。
只取 200 道 + 缩小扫描, 验证正演算子与子波标定的天花板。
"""
import sys, json
import numpy as np
OUT = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/'
sys.path.insert(0, OUT)
import full3d_alba_inversion as f3
wia = f3.wia; BASE=f3.BASE; RES=f3.RES_DIR
NS=f3.NS; DT=f3.DT; CS=f3.CMP_START; NC=f3.NCMP

def corr(a,b):
    a=a.ravel(); b=b.ravel()
    a=a-a.mean(); b=b-b.mean()
    d=np.linalg.norm(a)*np.linalg.norm(b)
    return float(a@b/d) if d>0 else np.nan

near=f3.read_segy(BASE+'seismic_near.sgy',NS)
far=f3.read_segy(BASE+'seismic_far.sgy',NS)
jzp=f3.read_segy(RES+'inverted_impedance.sgy',152)
jzs=f3.read_segy(RES+'inverted_s_impedance.sgy',152)
jrho=f3.read_segy(RES+'inverted_density.sgy',152)
key={(int(x),int(y)):i for i,(x,y) in enumerate(zip(near['x'],near['y']))}
idx=np.array([key[(int(x),int(y))] for x,y in zip(jzp['x'],jzp['y'])])
idx=idx[::max(1,len(idx)//200)]  # ~200 道
ntr=len(idx)

def prep(v):
    v=v[:,:NC].astype(np.float64)
    v=np.concatenate([np.repeat(v[:,:1],CS,axis=1),v],axis=1)
    return v.T[:,idx]
zp,zs,rho=prep(jzp['data']),prep(jzs['data']),prep(jrho['data'])
good=(zp>0)&(zs>0)&(rho>0)
lp=np.log(np.clip(zp,1e-6,None)); ls=np.log(np.clip(zs,1e-6,None)); lr=np.log(np.clip(rho,1e-6,None))
for a,src in [(lp,zp),(ls,zs),(lr,rho)]:
    a[~good]=np.median(a[good])
D=wia.diff_matrix(NS)
rp=D@lp; rs=D@ls; rd=D@lr
dnear=near['data'][idx,:].T.astype(np.float64)
dfar=far['data'][idx,:].T.astype(np.float64)
vp=np.median(np.exp(lp-lr),axis=1); vs=np.median(np.exp(ls-lr),axis=1); rm=np.median(rho,axis=1)

res={}
for name,angle,dtrue in [('NEAR',f3.NEAR_ANGLE,dnear),('FAR',f3.FAR_ANGLE,dfar)]:
    coeff=wia.aki_coeff(angle,vp,vs,rm)
    best=(-2,None)
    for freq in [8,12,16,20,24,30,36]:
        wav=wia.ricker(freq,DT)
        for pol in [1,-1]:
            w=pol*wav
            refl=coeff[0][:,None]*0.5*rp+coeff[1][:,None]*0.5*rs+coeff[2][:,None]*0.5*rd
            syn0=wia.conv_matrix(w,NS)@refl
            for sh in range(-16,17,4):
                syn=np.roll(syn0,sh,axis=0)[CS:,:]
                m=good[CS:,:]
                c=corr(syn[m],dtrue[CS:,:][m])
                if np.isfinite(c) and c>best[0]: best=(c,(freq,pol,sh))
    res[name]=dict(corr=round(best[0],4),params=best[1])
    print('%s: best corr %.4f  (freq,pol,shift)=%s'%(name,best[0],best[1]),flush=True)

json.dump(res,open(OUT+'forward_check_fast.json','w'),indent=2)
print('saved forward_check_fast.json')
